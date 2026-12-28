# Behavior Execution Pipeline

## Overview

The behavior system uses a data-oriented pipeline:

1. **pre-batch** main-thread command-bus commit (faction, transitions, messages) so workers see this frame's assignments
2. `AIManager` gathers active EDM indices into `m_activeIndicesBuffer`
3. the environment snapshot, published weather, published season, shelter walkables (rebuilt only when `WorldManager::getWorldVersion()` changed), the harvestable snapshot (`refreshHarvestableSnapshot()`, rebuilt only when `WorldResourceManager::getHarvestableVersion()` changed), the published scarcity copies (scarce areas, settlement centers, stocked clusters), then the fear-contagion snapshot (`publishFearContagionSnapshot`), indexed by the EDM hot-data slot span
4. a single `getBatchStrategy` call against the full workload chooses batch count/size
5. each worker batch runs `processBatch` over a contiguous slice of the index buffer
6. inside `processBatch`, one fused loop runs emotional decay, then staggered fear-contagion pull (`Behaviors::applyFearContagion` when `edmIndex % 8 == frameCounter % 8`, `effectiveDt = deltaTime * 8`; neighbor fear comes from the snapshot, and the worker writes only its own fear) + survival need tick (`Behaviors::tickNeed` on the entity's own `NpcNeedData` entry, if present) + **autonomous selector** (`Behaviors::tickSelectorCooldown` every entity; staggered `Behaviors::selectBehaviorIfNeeded` when `edmIndex % 8 == frameCounter % 8`) + behavior dispatch + SIMD movement per entity — a `switch` on the per-entity `BehaviorConfigRef::type` calls the direct typed executor (`Behaviors::executeIdle`, `executeWander`, ...) with the variant's dense config and state pool entries
7. worker code emits command-bus changes and deferred events
8. after batches join, the main thread pushes fear onto anonymous Hibernated allied receivers (`Behaviors::pushFearContagionToHibernated`) using the same pre-increment `frameCounter`; only sources on the 8-way stagger produce, tracked actors and this step's sources are skipped, and receivers are not woken. Then knockback-expiry queues drain, deferred damage events enqueue, and remaining command-bus outputs commit (ranged attacks, then harvests via `commitQueuedHarvests()`, then behavior transitions)

## Autonomous selector (Slice 7)

`Behaviors::selectBehaviorIfNeeded(ctx)` is the **cross-behavior preemption** path. It first calls `Behaviors::refreshScarcityGoal(ctx)`. It scores Flee / Attack / Forage / Home in `[0,1]` from health, fear, stance/`hostileTowardPlayer`, `Behaviors::scoreNeedMotives` (civilian forage pressure plus a harvestable candidate, or hunt `1.0` when a hunter is hunt-ready and live prey is in scaled engage range, or when no live prey won and a fresh prey death is in unscaled 250 px), and `PersonalityTraits` (bravery lowers flee, aggression raises attack, loyalty raises home). Attack score is `max(combatAttackScore, huntRaw)`. There is **no crowd term** on selector scores (Crowd queries still run only inside Chase/Flee; `shouldFleeFromFear` / `shouldRetaliate` keep their existing crowd bonus when those caches are filled). Scarcity is not a scored type. Shelter is not a scored type. Combat, flee, and hunger still win. After those motives drop, Idle and Wander stay the home role and walk a live scarcity goal. After scarcity travel returns false, Idle and Wander may walk shelter. The home target is `Behaviors::scheduledHomeRole(ctx.edmIndex, ctx.envSnapshot.period)`. If `scarcityTravelOwns(ctx)`, the selector does not switch onto that schedule bias.

Hysteresis: leave home when `overrideScore >= homeScore + 0.15`, or when hunt owns the motive (`huntRaw >= 1.0`, no live Hostile engage, and flee score below hunt); return when `homeScore >= overrideScore + 0.15`. After a selector enqueue, `NPCMemoryData::selectorCooldown` is set to 2.0 s (ticked every frame, not only on stagger). Follow is a selector enter only for kin-follow eligible animals (`Behaviors::kinFollowEligible`); see [Kin follow](BehaviorModes.md#kin-follow). After scarcity refresh, an eligible pup currently on Follow still calls `bindKinFollow` while `selectorCooldown > 0`. Otherwise bind runs only when combat, flee, and hunger do not own the motive. Wander→Follow enter respects cooldown and arms 2.0 s. A handled kin-follow home return does not also `restoreHomeRole`. Humanoids never enter Follow through this rule. Existing in-behavior switches stay; same-frame conflicts resolve by command-bus **latest sequence wins**. A live Forage episode keeps its motive while pressure is still at the enter threshold (including when no candidate remains), and the selector does not home-restore that episode because loyalty outscores pressure. Scarcity, rejection, inventory abandon, and a successful harvest own the Forage exit. Home restore runs only after that motive has dropped. Combat hold (`liveCombatHold`): active Attack, and temporary Chase (or other away-from-home non-scored types), are not home-restored while `attackRaw >= 1` (live Hostile engage), while `huntRaw >= 1.0`, **or** while `isUnderRecentAttack(..., RETALIATION_KEEP_SECONDS)` (retaliation window after de-escalation; equals `COMBAT_TIMEOUT_SECONDS` = 5.0 s). Personality-scaled attack scores would otherwise lose to the home baseline on the next stagger.

**Home restore:** `AIManager::assignBehavior` snapshots the assigned config into `EntityStorage::homeConfigs` and writes assign-time `homeRole`. `Behaviors::restoreHomeRole(edmIndex)` enqueues `Behaviors::scheduledHomeConfig` for the published snapshot period. When that bias equals assign-time `homeRole`, the restore uses the home snapshot so presets survive. Otherwise it uses `getDefaultConfig` of the bias. For a kin-follow eligible pup, `restoreHomeRole` calls `Behaviors::bindKinFollow` and returns, so home restore does not put the pup on Follow without a leader. It is the **single Forage-exit owner** for scarcity, max failures, inventory-full abandon, successful harvest commit, and selector return; `NpcNeedData.returnBehavior` remains a diagnostics/fallback when `homeRole == None`.

**Civilian player engage:** for `CreatureCategory::NPC`, `tryEngageHostileInRange` skips the player branch so Idle/Wander/Forage civilians are not forced into Attack; the selector chooses Flee vs Attack from scores. Monsters/Animals keep the player engage branch. NPC↔NPC Hostile-row engage is unchanged.

**AoE friendly fire:** when Attack `aoeRadius > 0` and `avoidFriendlyFire`, the player is skipped unless `ctx.hostileTowardPlayer` (the player has no faction). Default `aoeRadius` remains `0` (AoE disabled).

## BehaviorContext

`BehaviorContext` provides lock-free access to the data a behavior needs for one update:

- transform and hot entity data
- EDM index
- cached player handle, position, and velocity
- pre-fetched `BehaviorData`, `PathData`, `NPCMemoryData`, and `CharacterData`
- cached world bounds
- cached game time
- cached `envSnapshot` (`detectionScale`, `moveSpeedScale`, `cautionScale`, and `TimePeriod period`; scales from time period and weather type)
- `publishedWeather`, `publishedSeason`, and `shelterWalkables`: live weather, live season, and published walkable shelter points, filled on the main thread after `publishCoarseFrameCaches()`. Default constructor args keep existing test constructors compiling (`publishedWeather` defaults to Clear, `publishedSeason` defaults to Spring, walkables default to empty)
- `knockback` and `needs`: required references to EDM's `SparseSidecar<KnockbackData>` and `SparseSidecar<NpcNeedData>`. Workers only mutate their own entity's entry via `get()`; entries are created on the main thread only
- `harvestables`: `HarvestableSnapshotView` over the active world's non-depleted harvestables (entries of position, handle, static index, grouped by 512 px grid cell with per-cell offsets), defaulting to empty
- `scarceAreas`, `settlementCenters`, and `scarcityClusters`: published scarcity relocation views, defaulting to empty. Direct-context tests that need relocation must publish first or fill these views

The goal is to avoid repeated singleton lookups and scattered map access during the hot loop. `AIManager::update()` fills `envSnapshot`, `publishedWeather`, `publishedSeason`, and `shelterWalkables` on the main thread; worker batches read those copies and must not call `GameTimeManager`, `WeatherController`, or `WorldManager`. The harvestable view points at `AIManager`'s snapshot, which is rebuilt only before batches and is read-only while they run; workers never query `WorldResourceManager`. The scarcity views and shelter walkables point at `AIManager`'s published copies; workers never call `HarvestRespawn` or `WorldManager`. The fear-contagion snapshot is published on the main thread before batches and is read-only while they run; workers write only their own live fear.

Active Idle and Wander call `Behaviors::tryActiveShelterTravel` after scarcity travel. That helper reads `ctx.publishedWeather` and `ctx.shelterWalkables`. The coarse visit fills the same context fields from `getPublishedWeather()` and `getPublishedShelterWalkables()`. After `tryCoarseScarcityTravel`, `tryCoarseShelterTravel` writes a settlement goal and the coarse step `integrateToward`s it. The coarse step still does not request a path. Coarse Forage context gets the same published weather, published season, and walkable fields. Shelter policy stays in RoleSchedule (`docs/ai/BehaviorModes.md`). After shelter, Active Idle/Wander/Guard and coarse Idle/Wander/Guard ask SeasonHerd, which reads `ctx.publishedSeason` or `getPublishedSeason()` (`docs/ai/SeasonHerd.md`).

## Dispatch and Initialization

- The hot path is `Behaviors::executeIdle / executeWander / ...`, called directly from `AIManager::processBatch`'s per-entity switch. Each typed executor receives the per-variant config and state from EDM's dense pools via `BehaviorConfigRef`.
- `Behaviors::init(edmIndex, configData)` initializes EDM-backed state when a behavior is assigned.

Behavior switching must preserve EDM state correctly; see the transition tests in `tests/BehaviorFunctionalityTest.cpp`.

## AICommandBus

`AICommandBus` queues:

- behavior messages
- behavior transitions
- faction changes
- melee fallback equipment swaps
- ranged attack projectile requests
- harvest requests (`enqueueHarvest` / `drainHarvests`) from Forage

This keeps worker-thread logic from mutating shared orchestration state directly.
Commands are drained and committed on the main thread in deterministic sequence
order. Commit code validates the target handle/index before applying structural
changes, so outdated worker output is discarded instead of mutating the wrong
entity.

Ranged attack requests are also command-bus work. Behaviors enqueue the attack
intent from the batch path; `AIManager` commits the projectile spawn on the main
thread. If the request cannot be committed, the attacker receives
`BehaviorMessage::RANGED_ATTACK_FAILED` and can re-evaluate equipment or
positioning on the next behavior pass.

Harvest requests follow the same pattern. `commitQueuedHarvests()` sorts by
(harvestable static index, harvester EDM index), rejects stale harvesters,
harvesters without an inventory, and harvesters beyond `FORAGE_STALL_REACH`,
and skips a non-positive `max(yieldMin, yieldMax)`. When
`EDM::canAddToInventory` rejects that quantity, `Behaviors::consumeForHarvest`
sheds Material on the main thread and leaves need unchanged. When the yield
then fits, `HarvestCommit::commit` runs with `NPC_HARVEST_RESERVE`. A yield
emits `"consumed"` for the shed, then `"harvested"`. A commit reject restores
the shed; a full restore emits nothing. A failed restore after reject emits
`"consumed"` only for units that stayed removed. When the yield still does
not fit, the forager abandons without depleting (240 s cap). A full rollback
of that shed emits nothing. A failed restore of that shed emits `"consumed"`
only for units that stayed removed.
Coarse forage enqueues on the worker; `BackgroundSimulationManager` then
calls `commitQueuedHarvests()`, which sheds Material on a capacity miss and
depletes through `HarvestCommit`. Workers do not consume or deplete. The reserve
stays 1; respawn does not change the candidate filter or the depletion check.
Same-frame duplicates on one node are rejected by the depleted check, so the
lowest harvester index wins; the losing forager retargets.

## Event Emission

Behavior code can produce deferred gameplay events by building `EventManager::DeferredEvent` values and flushing them in one batch. This is the preferred path for combat and alert propagation generated inside worker batches.

## Threading Rules

- main-thread code may queue behavior messages directly
- worker-thread code should defer messages and event batches
- data that must survive frames belongs in EDM, never in temporary locals
