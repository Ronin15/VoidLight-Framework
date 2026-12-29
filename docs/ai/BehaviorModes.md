# Behavior Modes

This page catalogs the behavior families and the configuration style. Modes are data in EDM-backed config structs, not separate heap-owned behavior instances.

## Behavior Families

- `Idle`
  - modes include stationary, subtle sway, occasional turn, light fidget
- `Wander`
  - broad roaming presets such as small, large, and event-area wandering
  - movement speed uses `envSnapshot.moveSpeedScale`; direction-change interval uses `cautionScale`
  - Adult herd home and wander bias live in `Behaviors::` (`include/ai/SeasonHerd.hpp`); see [Seasonal herds](#seasonal-herds)
- `Chase`
  - pursuit settings for line-of-sight, catch radius, and path refresh
  - target order: explicitTarget (alive-only), then lastAttacker (retaliation only while `isUnderRecentAttack(..., RETALIATION_KEEP_SECONDS)`), then lastTarget (kept only while `shouldKeepCombatTarget`), then `tryEngageHostileInRange`
  - `maxChaseRange` is multiplied by `envSnapshot.detectionScale` at the check; chase movement is not scaled
- `Patrol`
  - waypoint or route-driven guard movement
  - movement speed uses `moveSpeedScale`; waypoint dwell uses `cautionScale`
- `Guard`
  - alert, suspicious, and defensive area control
  - Alpha herd post uses the live seasonal home from SeasonHerd when that owner applies; `assignedPosition` stays the spawn post
  - player auto-detect reads the by-value `ctx.hostileTowardPlayer` (humanoid faction standing, or that Monster/Animal's creature score; the player has no faction and is never looked up in the stance row)
  - lastAttacker/lastTarget/memory threat classification goes through `Behaviors::isHostileTowardTarget`: the `AIManager` NPC-faction stance table (`Hostile`) for NPC targets, `ctx.hostileTowardPlayer` for the player; never `faction == 1`
  - help / alarm / all-clear scans use `scanAlliedInRadius` (Allied row, including same faction)
  - `cachedDetectionRange` is mode-only; player detection multiplies it by `envSnapshot.detectionScale` at the check. lastAttacker/lastTarget/memory are not scaled. Guard movement is not scaled.
- `Attack`
  - melee/ranged aggression settings plus target engagement rules
  - target order: explicitTarget (alive-only), then lastTarget (kept only while `shouldKeepCombatTarget` or `keepHuntTarget`), then lastAttacker (retaliation only while `isUnderRecentAttack(..., RETALIATION_KEEP_SECONDS)`), then `tryAcquireTarget`
  - `tryAcquireTarget` is bounded: `acquireRange = max(attackRange * TARGET_SCAN_RANGE_MULTIPLIER, HOSTILE_ENGAGE_RANGE) * envSnapshot.detectionScale`. The player is a candidate only while `ctx.hostileTowardPlayer` and within range; NPC candidates come from `AIManager::scanHostileInRadius` (Hostile cells of the entity's stance row). After that Hostile scan, a hunt-ready hunter asks `acquireHuntPrey`. There is no unlimited-range hostile-player fallback
  - acquisition picks the nearest candidate, player or NPC (nearest-first priority; a hostile player no longer outranks a nearer hostile NPC). Pursuit of an out-of-range target continues only through lastTarget / lastAttacker
  - AoE friendly-fire (`avoidFriendlyFire`): skip Allied faction members; skip the player unless `ctx.hostileTowardPlayer` (player has no faction). Default `aoeRadius` is `0` (AoE disabled)
  - movement uses `moveSpeedScale`; help-call radius is not scaled
- `Flee`
  - panic/retreat behavior with recovery thresholds
  - distress broadcast filters allies by Allied stance rather than `faction != myFaction`
  - movement uses `moveSpeedScale`; `safeDistance` and the 1.2× exit radius use `cautionScale`
- `Follow`
  - formation or distance-preserving follower behavior
  - kin-follow bind, keep, retarget, and Wander fallback live in `Behaviors::` (`include/ai/KinFollow.hpp`); see [Kin follow](#kin-follow)
  - Active execution still reads `NPCMemoryData::lastTarget` and paths toward the follow offset
- `Forage`
  - need-driven harvesting for civilian NPCs (see [Survival Need and Forage](#survival-need-and-forage))
  - phases: `Searching` → `Moving` → `Harvesting` → `AwaitingCommit`
  - preamble matches Patrol: messages, fear, recent-attack handling, then `tryEngageHostileInRange`; no forage-specific Chase/Flee scarcity reaction
  - movement uses `moveSpeedScale`
  - no preset and no `classes.json` `suggestedBehavior`; reached only through need or `assignBehavior(handle, "Forage")`

## Assignment Pattern

```cpp
VoidLight::BehaviorConfigData config{};
config.type = BehaviorType::Idle;
config.idle = VoidLight::IdleBehaviorConfig::createSubtleSway();

AIManager::Instance().assignBehavior(handle, config);
```

`assignBehavior(...)` moves the selected variant into EDM's dense config/state pools and stores a compact `BehaviorConfigRef` on the entity. Executors receive the typed config and typed state from those pools during `AIManager::processBatch()`.

Or use a registered behavior name:

```cpp
AIManager::Instance().assignBehavior(handle, "Guard");
```

## Survival Need and Forage

EDM stores `NpcNeedData` in a `SparseSidecar` (pressure, retry cooldown, leash home and radius, fail count, return behavior, runtime scarcity goal). Eligibility, seed, growth, threshold, forage vs hunt motive, prey test, pressure reset, and scarcity relocation live in the need module (`include/ai/CreatureNeed.hpp`, `Behaviors::`). `BehaviorExecutors.hpp` includes that header so existing callers keep the same names:

| Constant | Value | Meaning |
| --- | --- | --- |
| `NEED_PRESSURE_PER_SECOND` | `1/180` | pressure growth per second (clamped to 1) |
| `FORAGE_ENTER_THRESHOLD` | `0.7` | pressure at which Idle/Wander consider Forage |
| `FORAGE_RETRY_COOLDOWN` | `15 s` | base retry cooldown after a failed attempt |
| `FORAGE_MAX_BACKOFF_SHIFT` | `4` | backoff cap (`15 s << 4` = 240 s) |
| `FORAGE_STALL_REACH` | `1.5 × HARVEST_RANGE` | stalled-arrival tolerance and commit reach |
| `FORAGE_MAX_FAILED_ATTEMPTS` | `3` | rejected commits / far stalls per Forage episode before giving up |
| `NEED_ENTRY_STAGGER_SECONDS` | `30 s` | max growth a new entry is seeded with (per-entity, deterministic) |
| `MERCHANT_FORAGE_LEASH_RADIUS` | `384 px` | merchant forage leash around the entry's home (defined as `VILLAGE_RADIUS` 12 × `TILE_SIZE` 32 from `include/world/WorldData.hpp`) |
| `SCARCITY_ARRIVAL_RADIUS` | `48 px` | scarcity arrival hold (`HarvestCommit::HARVEST_RANGE`) |

- **Who has need:** `AIManager::syncNeedForRole` runs on the main thread at both `assignBehavior` overloads and calls `Behaviors::syncNeedForRole`. A humanoid NPC (`CreatureCategory::NPC`) assigned Idle or Wander **by base name with the default config** (including `classes.json` `suggestedBehavior`) gets an entry; `initForage` also ensures one through `Behaviors::ensureForageNeed`. Predator animals (`SpeciesInfo::predator`) get an entry on any role, including Alpha Guard and Pup Follow. Monsters get an entry only when `MonsterTypeInfo::hunts` is true; a missing JSON `hunts` key loads as false, so production goblins, skeletons, slimes, and dragons have no hunger. Non-predator animals get no entry. Civilian Guard/Patrol/Chase roles, named presets (`SmallWander`, `LargeWander`, `EventWander`), and explicit `BehaviorConfigData` configs still have no civilian forage entry. Hunter entries survive later role assigns. Civilian entries are removed when reassigned to any other non-Forage role. Forage exits through `Behaviors::restoreHomeRole` (scheduled home bias for the published period), not `getDefaultConfig`. AIDemo's base-`Wander` Villagers do forage (production workload); its preset hotkeys (4-6) disable need for the reassigned NPCs.
- **Hunt vs forage:** `Behaviors::scoreNeedMotives` returns civilian forage as `pressure` when pressure ≥ `FORAGE_ENTER_THRESHOLD`, forage cooldown is 0, and a harvestable candidate exists, including the mid-Forage keep. A hunter never scores Forage. Hunt is `1.0` when the hunter is hunt-ready (`pressure ≥ 0.7`; hunt ignores forage `retryCooldown`) and the nearest live prey is inside `HOSTILE_ENGAGE_RANGE * detectionScale`. When no live prey wins, hunt is also `1.0` if a fresh prey death is inside unscaled `HOSTILE_ENGAGE_RANGE` (250 px). Live prey still wins. The selector maps that hunt motive onto existing `Attack` at unscaled `1.0`, leaves home even when loyalty raises the home hysteresis bar, and holds Attack while hunt is live. Live Hostile combat and flee still win. Coarse hunt close uses the same motive order: `tryCoarseHuntClose` walks toward live prey, or toward a fresh prey death when no live prey won, only on the assign-time home role or Attack bind, and leaves Flee/Chase movement alone. A flee score that ties or beats hunt `1.0`, and live Hostile combat in scaled engage range, also skip the close. Civilians execute Forage; hunters execute Attack. There is no Hunt behavior type.
- **Prey:** a living `EntityKind::NPC` with `CreatureCategory::Animal` whose species row is present and `predator == false`. Humanoids, monsters, predator animals, and the player are not prey. Faction 15 is not the prey test. A prey death is a `DeathRecord` whose category is Animal, whose species row is present and `predator == false`, and whose `consumed` flag is 0. That test reads the record after the victim is dead.
- **Hunt drop:** the persistent Combat handler calls `Behaviors::dropNeedOnPreyHit` after the damage and index checks and before player-incident or same-faction returns. A hunter hit on prey sets that hunter's `pressure`, `failCount`, and `retryCooldown` to 0 through `Behaviors::satisfyNeed`. Harvest success uses the same reset. Flee does not drop hunger. A non-lethal Fight still counts. The death record does not drop hunger a second time.
- **Hunt consume:** `Behaviors::tryConsumeFreshPreyDeath` is the consume owner. The caller must be alive and `huntReady`. It picks the nearest unconsumed prey death inside unscaled `HOSTILE_ENGAGE_RANGE` (250 px); a smaller record index wins a distance tie. Then it calls `satisfyNeed` and `consumeDeathRecord`. If the killer already dropped on the hit, that killer is not `huntReady` and does not consume. A second hungry predator can finish the meal. No item is created. Active consume walks Active `huntReady` hunters on the main thread after AI batches join and the command bus commits ([AIManager](AIManager.md)). Coarse consume walks that visit's indices on the main thread after `processIndexList` joins ([BackgroundSimulationManager](../managers/BackgroundSimulationManager.md)). Workers may read death records during the coarse batch. They do not consume them.
- **Merchant leash:** `Behaviors::seedNeed(need, id, home, characterData)` runs for every new entry (`syncNeedForRole` and `initForage`). It stores the NPC's position at that moment as `home` and sets `leashRadius` to `MERCHANT_FORAGE_LEASH_RADIUS` for merchants (`CharacterData::isMerchant()`), 0 (unleashed) otherwise. It also zeros `scarcityGoal`, `scarcityGoalActive`, and `scarcityGoalHeld`. Target selection (entry pre-check and Searching) skips nodes farther than `leashRadius` from `home` only when `Behaviors::forageLeashApplies` is true. That is false while `need.home` lies in a published scarce area, so a relocated merchant can forage at the destination. The anchor is written only when the entry is created: `switchBehavior()` never calls `syncNeedForRole`, so Forage, Flee, and Chase round trips keep it. After Forage, `restoreHomeRole` returns them to the scheduled home bias for the published period. `initIdle` anchors a leashed merchant to `need.home` only when `Behaviors::merchantIdleAnchorsToHome` is true and `Behaviors::scheduleShelterOwns` is false for the published weather. `merchantIdleAnchorsToHome` is false after arrival while home stays scarce, so Idle stays on the current position. Shelter ownership also keeps the current position. `initWander` still biases a leashed merchant toward `need.home`.
- **Entry stagger:** a new entry is seeded with `NEED_PRESSURE_PER_SECOND × NEED_ENTRY_STAGGER_SECONDS × (entityId % 1024) / 1024`, so NPCs created on one frame (world population, AIDemo spawns) reach the threshold spread over 30 s. `initForage` also staggers the first search by `entityId % 200` ms.
- **Pressure restore:** `Behaviors::restoreNeedPressure(edmIndex, pressure)` is the load write (`src/ai/CreatureNeed.cpp:422-432`). Main thread. It is a no-op unless `hasNpcNeed`. It clamps to `[0, 1]` and writes `pressure` only. It does not create an entry, and it does not change home, leash, cooldown, failCount, or the scarcity goal fields. `setNpcNeedPressure` creates a missing entry (`src/managers/EntityDataManager.cpp:3689-3690`); restore does not use that API. Factory create at the saved position seeds merchant leash at that home; saved pressure then replaces the stagger seed. After load, the next scarcity refresh recomputes the goal from the live reserve.
- **Growth:** `Behaviors::tickNeed` runs in the fused AI batch loop for Active entities with an entry, and `BackgroundSimulationManager` calls the same function on the coarse step for every coarse-stepped NPC with an entry: the middle band at 10 Hz, and far tracked individuals at about 1 Hz. It only grows pressure and counts `retryCooldown` down; it never switches behavior. Anonymous hibernated NPCs stay at 0 Hz and are not ticked.
- **Entry:** `executeIdle` / `executeWander` call `Behaviors::shouldStartForage(ctx, currentType)` after their combat/fear preamble. Patrol is excluded so authored waypoints survive. When pressure ≥ threshold, no cooldown is active, and the harvestable snapshot has a **candidate** within `SCARCITY_RADIUS` of the NPC (inside the leash when `forageLeashApplies`), it records `returnBehavior` and enqueues `switchBehavior(Forage)`. Otherwise it applies backoff: `retryCooldown = FORAGE_RETRY_COOLDOWN << min(failCount, 4)`, `++failCount` (saturating). Empty areas therefore cause no Forage/Wander churn. After that forage check, `Behaviors::tryActiveScarcityTravel` may walk a live scarcity goal. After scarcity, Idle and Wander call `Behaviors::tryActiveShelterTravel`.
- **Candidate rule:** a snapshot node is a candidate only if at least `NPC_HARVEST_RESERVE` other snapshot nodes lie within `SCARCITY_RADIUS` of **that node**, the same count `HarvestCommit` enforces at commit. Isolated nodes (for example two nodes 530 px apart) are never targeted, so the entry pre-check and Searching cannot pick a node the commit must reject. `searchRadius` is `static_assert`-tied to `SCARCITY_RADIUS`.
- **Searching:** nearest candidate in `searchRadius` (default `SCARCITY_RADIUS` = 512 px) that is not `lastFailedTarget` and lies inside the leash when `forageLeashApplies`, throttled and staggered. If none qualifies, backoff is applied and the NPC restores home via `Behaviors::restoreHomeRole`.
- **Moving / arrival:** Patrol-style path request, cooldown, and stall handling. Arrival is `dist ≤ HarvestCommit::HARVEST_RANGE` (48 px, shared with the player) or stalled within `FORAGE_STALL_REACH`; a stall further out counts as a failed attempt.
- **Harvesting / commit:** after `harvestDuration` the worker enqueues `AICommandBus::enqueueHarvest`. `AIManager::commitQueuedHarvests()` commits on the main thread through `HarvestCommit::commit(..., NPC_HARVEST_RESERVE)`. When several foragers commit the same node in one frame, the lowest harvester EDM index wins (independent of worker enqueue order). On success the need resets (`pressure = 0`, `failCount = 0`, `retryCooldown = 0`) and the NPC restores home via `Behaviors::restoreHomeRole`. A rejected commit leaves the NPC in `AwaitingCommit`; the next pass counts a failed attempt.
- **Failure bound:** each rejected commit or far stall increments `ForageStateData::failedAttempts`. Below `FORAGE_MAX_FAILED_ATTEMPTS` the forager marks `lastFailedTarget` and searches again; on the third it applies backoff and restores home via `Behaviors::restoreHomeRole`. Repeated rejections (for example a harvester without an inventory) or alternating unreachable nodes therefore end the episode, and the retry cooldown keeps it out of Forage. A target that disappears from the snapshot (someone else took it) retargets without counting, since each disappearance consumes a node.
- **Area reserve:** NPC commits never leave fewer than `NPC_HARVEST_RESERVE` (1) available harvestables within 512 px. That floor stays 1. Respawn returns depleted nodes above it; NPCs still cannot take the seed node. The player passes 0 and may take the last node.
- **Full inventory:** before `HarvestCommit::commit`, `commitQueuedHarvests` takes `required = max(yieldMin, yieldMax)`. A non-positive `required` skips the commit. When `EDM::canAddToInventory` accepts `required`, the commit is unchanged. When it does not, `Behaviors::consumeForHarvest` sheds `ResourceCategory::Material` on the main thread until the yield fits, or rolls the shed back. Unknown handles report as Item and are not shed. The yield's own Material stack is reduced first by `min(held, required)`; other Material slots are then removed whole (smallest quantity, lowest slot index on a tie). Currency, equipment, consumables, ammunition, and quest items stay. Merchants use the same shed; gold is not spent or credited. A shed that sticks leaves need unchanged. `HarvestCommit` then runs. On a yield, `AIManager` dispatches `ResourceChangeEvent` reason `"consumed"` for each removal, adds the yield to the forager pack, dispatches `"harvested"`, and, when play restock recording is enabled, appends one EDM `RestockPending` of that landed yield. A failed `addToInventory` does not queue. Shed units are not queued. Far and near forage share that write. `RestockController` drains the queue on the next play update ([RestockController](../controllers/RestockController.md)). The commit then clears `pressure`, `failCount`, and `retryCooldown`, and calls `restoreHomeRole`. A commit reject restores the shed via `Behaviors::restoreHarvestShed`; a full restore emits nothing and leaves inventory and need unchanged. A failed restore after reject is logged and reports `"consumed"` only for units that stayed removed. A full rollback of a shed that still cannot fit restores every removal, leaves need unchanged, and `abandonForageInventoryFull` applies the 240 s cap without depleting the node. A failed restore of that shed is logged and keeps only the units that stayed removed; the harvest runs only when the yield then fits. When it still does not, abandon runs and the node stays. A coarse-step forager that finishes harvest enqueues on the worker; `BackgroundSimulationManager` then calls the same `commitQueuedHarvests()` at the end of its update, so a capacity miss on that commit uses this shed path. A far tracked Hibernated forager uses this same `commitQueuedHarvests` shed after `BackgroundSimulationManager` joins the coarse step. The player's `HarvestController` path is unchanged and does not queue restock. A pack full of harvested material retries on the ~126 s pressure ramp, not the 240 s cap.
- **Exit target:** `Behaviors::restoreHomeRole` (scheduled home bias + config for the published period). `returnBehavior` is written on Forage entry for diagnostics / fallback when `homeRole == None` only.

`BehaviorType::Forage = 8` shifted `Custom` to 9 and `COUNT` to 10. Any persisted raw `uint8_t` behavior values from before this change need remapping.

## Scarcity Relocation

`HarvestRespawn` keeps the one scarce-cell record. `AIManager` publishes copies of scarce areas, settlement pixel centers, and stocked snapshot clusters. Workers and the coarse step read those spans. They do not call `HarvestRespawn`, `WorldResourceManager`, or `WorldManager`. `Behaviors::` in `CreatureNeed` owns eligibility, destination, refresh and clear, leash suspend, arrival hold, and motive. The selector does not add a scarcity behavior type and does not `switchBehavior` for scarcity.

- **Who relocates:** a living civilian: `CreatureCategory::NPC`, not `creatureHunts`, with an `NpcNeedData` entry, whose `need.home` lies within `SCARCITY_RADIUS` of any published scarce-cell `center`. Anonymous wildlife have no civilian entry. Predators and `hunts` monsters stay on hunt. Guards and other roles without a civilian need entry stay put. The player is not pushed.
- **Goal storage:** `scarcityGoal`, `scarcityGoalActive`, and `scarcityGoalHeld` live on `NpcNeedData`. They are runtime only and are not saved. Save still stores `needPressure` only.
- **Destination:** nearest published candidate whose point is not in a scarce area. A settlement center is `(centerTile + 0.5) * TILE_SIZE`. A stocked cluster is a harvestable-snapshot cell with at least `SCARCITY_THRESHOLD` available nodes, represented by that cell's centroid, and that centroid is not scarce. Distance is from the civilian's current position. On an exact distance tie, a settlement beats a cluster; among settlements the smaller id wins; among clusters the smaller index wins. If no candidate exists, the goal stays inactive unless arrival already set the hold.
- **Refresh:** `Behaviors::refreshScarcityGoal` writes only the caller's own need entry. An empty published scarce list returns after recovery. `selectBehaviorIfNeeded` refreshes before scoring. Active Idle/Wander travel and the coarse travel helper refresh again.
- **Motive order:** combat and flee, then hunger, then scarcity travel, then the scheduled home bias, then the assigned home role. Hunger wins when the civilian is already in Forage, or when `scoreNeedMotives` forage or hunt is live. Combat and flee win on Flee, Chase, Attack, live Hostile engage, or recent attack. Refresh may still write a goal while Forage owns the motive; travel helpers refuse to walk it. While `scarcityTravelOwns` is true, the selector does not switch onto the schedule bias. Shelter is that schedule bias and stays under scarcity, including the arrival hold (`Behaviors::scarcityOwnsMotive`). Seasonal herd bias sits on animal Idle/Wander/Guard home and wander, under combat and hunger ([Seasonal herds](#seasonal-herds)).
- **Active walk:** after the Idle/Wander combat and `shouldStartForage` preamble, `tryActiveScarcityTravel` paths toward `scarcityGoal` with `requestPathToEDM`, waypoint follow, and a direct fallback. Shelter travel runs only after that scarcity walk returns false. Patrol is unchanged. Guard post, return-to-post, and roam use SeasonHerd live home when that owner applies ([Seasonal herds](#seasonal-herds)).
- **Arrival:** within `SCARCITY_ARRIVAL_RADIUS` of an active goal, refresh clears `scarcityGoalActive`, sets `scarcityGoalHeld`, and re-anchors Idle `originalPosition` to the current position. While the hold is live and home stays scarce, the civilian stays at the destination. A failed re-pick after arrival keeps the hold so a merchant does not walk back into a still-scarce home. Travel helpers require `scarcityGoalActive`, so a kept hold does not walk a stale goal.
- **Recovery:** when the scarce list is empty or home is no longer scarce, refresh clears the goal. If relocation was live (`scarcityGoalActive` or `scarcityGoalHeld`) and the civilian is on Idle or Wander, `restoreHomeRole` runs so a merchant re-anchors to post. At night that restore uses the scheduled bias.
- **Coarse walk:** after hunt close, `tryCoarseScarcityTravel` walks the goal in a straight line. Shelter travel runs only after that scarcity walk returns false. `coarseWanderUsesNeedHome` is false while home is scarce, including after arrival.

## Role schedules

`Behaviors::` in `include/ai/RoleSchedule.hpp` / `src/ai/RoleSchedule.cpp` owns the time-period home bias and the weather shelter column. EDM stores the authored table. The selector and `restoreHomeRole` ask that owner for the period bias. Idle and Wander call the shelter travel helpers. Guard has no schedule branch. There is no new behavior type. The selector does not switch onto shelter.

| Constant | Value | Meaning |
| --- | --- | --- |
| `SHELTER_ARRIVAL_RADIUS` | `48 px` | Active shelter arrival hold |

- **Authored table:** `ClassInfo` stores `hasSchedule`, `scheduleByPeriod[4]` (Morning, Day, Evening, Night), `hasWeatherColumn`, and `scheduleByWeather[8]` (Clear through Custom). The class JSON loader maps `"schedule"` period slots through Idle, Wander, Guard, Patrol, Follow, Chase, Attack, and Flee. An unknown period name leaves that slot `None`. A missing `"schedule"` object leaves `hasSchedule` false and `hasWeatherColumn` false. Any present weather key sets `hasWeatherColumn`. `"Shelter"` writes `ScheduleWeatherBias::Shelter`; any other weather value leaves that slot `None`. EDM does not pick a bias. Fallback `GeneralMerchant` is Idle in every period, with Stormy and Snowy `Shelter`. Fallback `Farmer` is Wander, Wander, Wander, Idle, with the same weather column.
- **Shipped tables:** every `classes.json` class with `"isMerchant": true` ships a table. Blacksmith, Armourer, Alchemist, Innkeeper, TavernKeeper, GeneralMerchant, and Jeweler stay Idle in every period. Farmer, Miner, and Woodcutter Wander in Morning, Day, and Evening, and Idle at Night. Those shipped tables author `"Stormy": "Shelter"` and `"Snowy": "Shelter"`. Clear, Cloudy, Rainy, Foggy, Windy, and Custom stay `None`. Guard, Villager, Warrior, Rogue, Mage, and Ranger ship no table. Night is `TimePeriod::Night` (hour in `[21, 5)`). Morning, Day, and Evening keep the work role.
- **Rebuild:** `AIManager::init` calls `Behaviors::rebuildRoleScheduleTables()` after default behaviors register. The rebuild walks the EDM class registry into a dense `subtypeId` table, including `hasWeatherColumn` and `byWeather`. After that rebuild the table is immutable until the next AI init. Workers read it. If EDM is not initialized, the rebuild clears the table and returns.
- **Effective home:** `Behaviors::scheduledHomeRole(edmIndex, period)` returns assign-time `homeRole` when the creature is not `CreatureCategory::NPC`, the `subtypeId` has no table, or `homeRole` no longer equals that class's `suggestedBehavior`. Otherwise it returns the period slot, or `suggested` when that slot is `None`. Period still picks Idle or Wander. A later `assignBehavior` that changes `homeRole` turns the table off. Factory create still auto-registers `suggestedBehavior` and does not apply the schedule.
- **Restore config:** `Behaviors::scheduledHomeConfig` returns `AIManager::getHomeConfig` when the bias equals assign-time `homeRole`, so presets survive. Otherwise it returns `getDefaultConfig(bias)`. `restoreHomeRole` enqueues that config for the published snapshot period. `homeRole == None` still falls back to `need.returnBehavior`, then Idle.
- **When the bias applies:** the period bias is the home target only when combat, flee, hunger, and scarcity travel are clear. `selectBehaviorIfNeeded` uses `scheduledHomeRole` for the home compare and the home-restore branch. After scoring, if `scarcityTravelOwns(ctx)`, the selector does not switch onto the schedule bias. A live Forage episode still holds. Hunger still wins: Idle and Wander enter Forage from the current type, so a night Farmer records Idle as `returnBehavior`.
- **Shelter eligibility:** `Behaviors::scheduleShelterOwns(edmIndex, weather)` takes the published weather. It is true only for `CreatureCategory::NPC` with a present table, `homeRole` still equal to `suggested`, a present weather column, `Shelter` for that weather, current type Idle or Wander, and combat/flee clear. Combat/flee is Flee, Chase, Attack, or a valid `lastAttacker` with `lastCombatTime < 2.0`. Hunger and scarcity stay with the CreatureNeed owners: `scheduleShelterOwns` calls `Behaviors::hungerOwnsMotive` and `Behaviors::scarcityOwnsMotive`. Live hunger is Forage or a live forage/hunt score, including a coarse Idle/Wander visit before the Forage transition commits. Scarcity still owns after arrival while `scarcityGoalHeld` is set and home stays scarce. A missing table or a missing weather column means no weather change. Guard and Villager stay unscheduled.
- **Active shelter:** after scarcity travel, `tryActiveShelterTravel` paths to the nearest published walkable neighbor of a `BUILDING` tile (`AIManager::getPublishedShelterWalkables()`). Distance is from the NPC. An exact distance tie keeps the smaller published index. The walk uses `requestPathToEDM`, waypoint follow, and a direct fallback. Arrival is `SHELTER_ARRIVAL_RADIUS` (48 px): velocity zeros and Idle `originalPosition` re-anchors to the current position. An empty walkable publish does not move the NPC. `initIdle` keeps the current position when shelter owns, so a merchant already Idle at `need.home` still walks to cover. When `tryActiveShelterTravel` returns false, `executeIdle` calls `releaseShelterAnchor`: if shelter no longer owns, the NPC is Idle, the class is a merchant, and `merchantIdleAnchorsToHome` is true, Idle `originalPosition` restores to `need.home`. Wander resumes its own movement.
- **Coarse shelter:** after `tryCoarseScarcityTravel` returns false, `tryCoarseShelterTravel` writes the nearest published settlement center. An exact distance tie keeps the smaller settlement id. `BackgroundSimulationManager` `integrateToward`s that goal and does not request a path. An empty settlement publish does not move the NPC. Coarse shelter does not use the walkable `BUILDING` list.
- **Night home:** Idle merchants stay Idle all day. Night Idle still anchors to `need.home` through `merchantIdleAnchorsToHome` when shelter does not own. Wander merchants switch to Idle at night; `initIdle` then anchors that leashed merchant to `need.home` unless shelter owns. Assign-time `homeRole` and `homeConfigs` stay the assign-time snapshot.
- **Active and coarse:** both call `selectBehaviorIfNeeded`. The coarse step already uses that selector, so Active and coarse share one table. Period comes from the published `EnvironmentSnapshot`. Active shelter reads `ctx.publishedWeather`. Coarse shelter and `releaseShelterAnchor` read `AIManager::getPublishedWeather()`. RoleSchedule does not call `GameTimeManager` or `WorldManager`.
- **Save:** the derived bias and the derived shelter destination are not saved. Actor restore recreates the class and `suggestedBehavior`. The next selector tick after publish applies the live period. The next Idle/Wander or coarse visit after publish applies live weather.

## Kin follow

`Behaviors::` in `include/ai/KinFollow.hpp` / `src/ai/KinFollow.cpp` owns kin-follow. EDM stores `homeRole`, role and species ids, Follow config/state, and runtime `NPCMemoryData::lastTarget`. Callers invoke that owner. They do not copy its eligibility, radius, or fallback. There is no new behavior type. The leader id is not saved.

| Constant | Value | Meaning |
| --- | --- | --- |
| `KIN_FOLLOW_BIND_RADIUS` | `512 px` | acquire / keep radius (16 tiles at `TILE_SIZE` 32) |

- **Eligibility:** all of these must hold: `CreatureCategory::Animal`, assign-time `homeRole == Follow`, and that animal role’s authored `suggestedBehavior` is `Follow`. Shipped Pup is that role (`res/data/animal_roles.json`). Humanoids (`CreatureCategory::NPC`) and monsters never bind, even if a later class or variant authors Follow. A later `assignBehavior` that changes `homeRole` turns kin-follow off.
- **Leaders:** a living `Animal` of the same `typeId`, whose animal-role name is `Adult` or `Alpha`. Pups are not leaders. On an exact distance tie, the smaller EDM index wins.
- **Keep vs scan:** keep the current `lastTarget` while it is living, same species, Adult or Alpha, and still within `KIN_FOLLOW_BIND_RADIUS`. Otherwise scan the nearest leader in that radius. No leader: clear `lastTarget` and `switchBehavior(Wander)`. `homeRole` stays Follow. Kin-follow never calls `assignBehavior` for that fallback. A dead pup leader still retargets because lethal combat still clears `FLAG_ALIVE` and queues destroy. Death records are not leaders.
- **Clock:** bind only while the pup is Active, Background, or Hibernated and tracked. Anonymous Hibernated stays 0 Hz and is not bound on that clock.
- **Role table:** `AIManager::init` calls `Behaviors::rebuildKinFollowRoleTables()` after `rebuildRoleScheduleTables()`. The rebuild walks the EDM animal-role registry into a dense `subtypeId` table (suggested-Follow bit, Adult/Alpha leader bit). After that rebuild the table is immutable until the next AI init. Workers read it. If EDM is not initialized, the rebuild clears the table and returns.
- **When bind runs:** both `AIManager::assignBehavior` overloads call `bindKinFollow(edmIndex, true)` after `m_entitiesMutex` is released. That spawn/restore path walks `walkLiveNpcInRadius` on the main thread before the next publish, so a reused slot cannot scan last frame’s published grid. `selectBehaviorIfNeeded`, `restoreHomeRole`, `executeFollow`, and the coarse Follow case call `bindKinFollow` with the default and walk `walkPublishedNpcInRadius` after publish. An empty published grid falls back to live registered positions.
- **Selector:** after `refreshScarcityGoal`, an eligible pup currently on Follow still calls `bindKinFollow` while `selectorCooldown > 0`, so a dead or missing leader is repaired during cooldown. Otherwise bind runs only when combat, flee, and hunger do not own the motive. This is the one selector enter into Follow, and only for eligible animals. Wander→Follow enter respects cooldown and arms 2.0 s. A handled kin-follow home return does not also `restoreHomeRole` onto Follow. Scarcity travel is civilian-only. Animals have no class schedule; `scheduledHomeRole` returns assign-time `homeRole`.
- **Home restore:** `restoreHomeRole` calls `bindKinFollow` for an eligible pup and returns. It does not restore Follow without a leader.
- **Active Follow:** after the combat/fear preamble, `executeFollow` calls `bindKinFollow` when `lastTarget` is missing or dead, before the Follow `updateInterval` throttle. The near band then uses the existing Follow executor.
- **Coarse Follow:** `tryCoarseKinFollowGoal` repairs the leader, then writes `leaderPos - normalize(leaderPos - pupPos) * followDistance` (Follow default 100). Inside `followDistance`, the goal is the pup’s current position. `BackgroundSimulationManager` `integrateToward` that point and does not request a path. No leader: velocity zero. A non-eligible Follow on the coarse step also returns false and holds velocity at zero.
- **Save:** `lastTarget` is runtime memory. Capture omits Follow targets. Restore recreates the animal; factory `suggestedBehavior` Follow; spawn bind recomputes the leader. Populate still spawns Adult only.
- **Birth:** each pup created by `VoidLight::tickBreeding` uses that same `createAnimal` → `assignBehavior` → `bindKinFollow(..., true)` path. Breeding does not copy bind radius, leader test, or Wander fallback ([Breeding](Breeding.md)). Anonymous Hibernated pups stay unbound until a KinFollow clock.

## Seasonal herds

`Behaviors::` in `include/ai/SeasonHerd.hpp` / `src/ai/SeasonHerd.cpp` owns herd home and wander bias. EDM stores the authored `seasonHome` row on `AnimalRoleInfo`. Callers invoke that owner. They do not copy its eligibility, offsets, or arrival radius. There is no new behavior type. Full contract: [SeasonHerd](SeasonHerd.md).

| Constant | Value | Meaning |
| --- | --- | --- |
| `SEASON_HERD_ARRIVAL_RADIUS` | `48 px` | Active wander and coarse arrival hold |

- **Authored table:** Adult and Alpha ship `seasonHome` offsets Spring `(0,0)`, Summer `(256,0)`, Fall `(0,256)`, Winter `(-256,0)`. Pup ships no row. A missing row means no change. A present row whose current-season offset is `(0,0)` means no movement change. Fallback animal roles leave `hasSeasonRow` false.
- **Eligibility:** Animal, a present table row, Idle/Wander/Guard, a non-zero offset for the published season, combat/flee clear, and hunger clear. Humanoids, monsters, and Pup never qualify. Hunt still outranks seasonal wander.
- **Live home:** un-offset anchor plus `offset[publishedSeason]`. Guard uses `assignedPosition`, Idle uses `originalPosition`, Wander uses `homeAnchor`. Those anchors stay the spawn / zero-offset home. First Idle/Wander/Guard init records the live pose. Later inits for the same handle reuse that stored home.
- **Active:** after scarcity and shelter, Wander writes direction toward live home while outside the arrival radius, then `keepActiveSeasonHerdHome` holds that leash every tick after movement starts. Idle burst origin is live home when SeasonHerd owns. Guard post, return-to-post, and roam center use live home. Investigation and threat movement stay on their current targets.
- **Coarse:** after hunt close, scarcity, and shelter, Idle/Wander/Guard ask `tryCoarseSeasonHerdGoal`. On true the visit `integrateToward`s that goal and does not request a path. Follow stays KinFollow.
- **Publish:** `AIManager` copies live season on `publishCoarseFrameCaches`, beside `EnvironmentSnapshot` and published weather. Workers read `ctx.publishedSeason` or `getPublishedSeason()`. They do not call `GameTimeManager`. `EnvironmentSnapshot` stays detection, speed, caution, and period.
- **Pups:** KinFollow stays pup follow. Season moving Adult and Alpha is visible to pups through that existing bind. Active seasonal wander stays inside the arrival radius so pups keep following after the Adult arrives.
- **Save:** capture stores live pose only. Restore recreates animals. Session clock restore runs only when the session `worldId` matches. After animals exist, and after that optional clock restore, `restoreSeasonHerdHome` uses `GameTimeManager::getSeason()` and subtracts `offset[season]`. An absent or mismatched session tail keeps the live in-process clock. No save tail. Slice 31 weather shelter stays.

## Messages and Transitions

Behaviors react through queued messages and command-bus transitions instead of direct cross-controller mutation.

Important message IDs:

- `ATTACK_TARGET`
- `RETREAT`
- `RANGED_ATTACK_FAILED`
- `PANIC`
- `CALM_DOWN`
- `DISTRESS`
- `RAISE_ALERT`

Use:

- `Behaviors::queueBehaviorMessage(...)` from the main thread
- `Behaviors::deferBehaviorMessage(...)` only from executor code inside an `AIManager` batch; it writes a thread-local buffer that `AIManager` collects at the end of each batch. There is no main-thread drain, so main-thread callers (controllers, handlers, tests) must use `queueBehaviorMessage`

## Notes

- persistent behavior state must live in EDM
- variant-specific state lives in the matching dense state pool, not in `BehaviorData`
- per-frame locals must not be used for path/state that should survive updates
- behavior switching is `Behaviors::switchBehavior()` (enqueue) then `AIManager::commitQueuedBehaviorTransitions()` (clears, then `Behaviors::init`). Do not call `reassignBehaviorConfig` from gameplay/controllers.
- Attack, Guard, and help-call scans consult the `AIManager` directed NPC-faction stance table for NPC targets; the player target reads the by-value `ctx.hostileTowardPlayer` (humanoid faction standing, or that Monster/Animal's creature score; filled on the main thread). `Behaviors::isHostileTowardTarget` routes between the two; never look the player up in the stance row (the player has no faction)
- Attack and Chase keep a remembered `lastTarget` only while `Behaviors::shouldKeepCombatTarget` holds: the target is `memoryData.lastAttacker` **and** still inside `RETALIATION_KEEP_SECONDS` (`COMBAT_TIMEOUT_SECONDS` = 5.0 s), or still hostile per `isHostileTowardTarget`. Attack also keeps a prey `lastTarget` while `Behaviors::keepHuntTarget` is true. Attack `tryAcquireTarget` asks `Behaviors::acquireHuntPrey` after the Hostile scan when no Hostile target won. Prey is not written into the stance table. Attack and Chase also re-acquire `lastAttacker` only inside that same window. Controllers never clear EDM `lastAttacker`. Outside the bound with Allied/Neutral player relation, the keep-target path clears so gifts that lift standing or a creature score out of Hostile de-escalate attackers
- Idle / Wander / Patrol / Forage / Chase (no current target) call `tryEngageHostileInRange` after recent-attack / fear checks; it returns immediately unless the row has a Hostile cell or `ctx.hostileTowardPlayer`. For `CreatureCategory::NPC`, the player branch is skipped (selector owns civilian flee-vs-attack); Monsters/Animals keep the player Attack branch. Its NPC scan is `AIManager::scanHostileInRadius` over the faction index (members of Hostile factions only), within `HOSTILE_ENGAGE_RANGE * envSnapshot.detectionScale`
- Cross-behavior preemption is `Behaviors::selectBehaviorIfNeeded` in the fused loop (stagger 8, hysteresis 0.15, cooldown 2 s on `NPCMemoryData::selectorCooldown`); see [Behavior Execution Pipeline](BehaviorExecutionPipeline.md#autonomous-selector-slice-7)
- `Behaviors::getRelationshipLevel` remains per-NPC memory (emotions + interaction memories) and is unchanged by faction stance or player standing scores
- Player standing and creature scores are read on the main thread only (`AIManager::getPlayerStanding` / `getPlayerRelation` / `getPlayerCreatureScore` / `getPlayerCreatureRelation`); workers see only `ctx.hostileTowardPlayer`
