# AIManager

**Code:** `include/managers/AIManager.hpp`, `src/managers/AIManager.cpp`

## Overview

`AIManager` is a data processor and orchestrator. It does not own per-entity polymorphic behavior objects. Behavior logic lives in free functions under `Behaviors::`, while persistent state and configuration live in `EntityDataManager` (EDM).

Responsibilities:

- register known behavior names
- assign or remove behavior configs on entities
- build `BehaviorContext` for batch execution
- choose single-threaded vs multi-threaded execution through `WorkerBudget`
- collect deferred events from worker batches
- apply command-bus results and faction changes on the main thread
- maintain fast spatial scans for active entities, factions, and guards

## Architecture

### Source of Truth

- `EntityDataManager`: transform, hot data, behavior config/state, path data, NPC memory, character data
- `AIManager`: orchestration, batching, scans, player cache, update sequencing
- `BehaviorExecutors`: per-behavior execute/init functions
- `AICommandBus`: queued behavior messages, transitions, faction changes,
  ranged attacks, melee fallback equipment swaps, and Forage harvest requests
- `HarvestCommit` (`include/world/HarvestCommit.hpp`): shared main-thread
  depletion path used by `commitQueuedHarvests()` and the player's
  `HarvestController`

### Update Pipeline

1. after the init/pause guard, **quiet stance recovery** (`tickFactionStanceRecovery`) on the main thread, then `EntityDataManager::tickDeathRecords` with `GameTimeManager::getTotalGameTimeSeconds()`, then return if no AI-managed entities remain (see [Faction Stance](#faction-stance))
2. **pre-batch main-thread commit** of the command bus (faction, melee fallback, queued transitions, messages) — required so workers see this frame's assignments
3. gather active EDM indices into `m_activeIndicesBuffer`
4. cache world bounds, then `publishCoarseFrameCaches()` fills per-frame player position, game time, `EnvironmentSnapshot`, published weather, published season, shelter walkables, player-hostile-by-faction, the per-creature hostile bit for Monster/Animal (`m_creatureHostileTowardPlayer`), `refreshHarvestableSnapshot()`, copies scarce areas, settlement centers, and stocked clusters, rebuilds the NPC spatial grid, and stamps published NPC positions (see [Harvestable Snapshot and Survival Need](#harvestable-snapshot-and-survival-need) and [Environment Snapshot](#environment-snapshot))
5. publish the fear-contagion snapshot (`publishFearContagionSnapshot`) from live registered indices with memory, sized to `getHotDataArray().size()`, so worker pull reads post-decay allied fear without racing neighbor writes. Then stamp this visit's sources with `publishCoarseVisitSources`
6. ask `WorkerBudgetManager` for a batch strategy against the full active workload
7. run each contiguous batch through `processBatch(...)`
8. in the per-entity fused loop, apply emotional **decay** (`edm.updateEmotionalDecay`), then staggered fear-contagion pull (`Behaviors::applyFearContagion` on the same 8-way stagger as the selector, `effectiveDt = deltaTime * 8`), tick survival need (`Behaviors::tickNeed`) for entities with an `NpcNeedData` entry, tick `Behaviors::tickSelectorCooldown` every entity and call staggered `Behaviors::selectBehaviorIfNeeded` when `edmIndex % 8 == frameCounter % 8` (value passed into `processBatch` before the end-of-frame increment), then switch on `BehaviorConfigRef::type`, call the typed executor, process movement, and consume knockback sidecar state. Selector details: [Behavior Execution Pipeline](BehaviorExecutionPipeline.md#autonomous-selector-slice-7).
9. after batches join, push fear onto anonymous Hibernated allied receivers (`Behaviors::pushFearContagionToHibernated`) with the pre-increment `frameCounter`. Only sources on the 8-way stagger produce. Gather may thread through `ThreadSystem`; it does not learn, reset, or hill-climb `SystemType::BackgroundSim`. The write skips tracked actors and this step's sources and does not wake the receiver
10. drain knockback-expiry queues on the main thread
11. enqueue deferred damage events collected from the batches
12. **post-batch** main-thread commit of command-bus outputs (ranged spawns, equipment, `commitQueuedHarvests()`, transitions, messages). Harvests commit before transitions so a successful forager's `restoreHomeRole` enqueue lands in the same frame. `applySocialInteraction` scales social emotion deltas before `modifyEmotions`. After that commit, when hunt records exist, the main thread walks Active indices and calls `Behaviors::tryConsumeFreshPreyDeath` for each `huntReady` hunter with a need entry. Workers do not consume death records.
13. increment the frame counter

`BehaviorContext` pre-fetches shared state needed by the typed executors, including the EDM knockback sidecar, a by-value `envSnapshot`, published weather, published season, and the shelter walkable span. Worker threads may read/update their entity's behavior state, but structural behavior changes and sidecar removal are committed on the main thread. Workers must not call `GameTimeManager`, `WeatherController`, or `WorldManager`. AIManager workers read the by-value `BehaviorContext` copy of the environment snapshot, published weather, published season, and shelter walkables. After the main thread publishes caches with `publishCoarseFrameCaches()`, BSM workers may read `getEnvironmentSnapshot()`, `getPublishedWeather()`, `getPublishedSeason()`, and `getPublishedShelterWalkables()`.

## Behavior Assignment

Register built-in names once:

```cpp
AIManager::Instance().registerDefaultBehaviors();
```

Assign by name:

```cpp
aiMgr.assignBehavior(handle, "Guard");
```

Assign by full config:

```cpp
VoidLight::BehaviorConfigData cfg{};
cfg.type = BehaviorType::Attack;
aiMgr.assignBehavior(handle, cfg);
```

Do not use a `clone()`-based behavior instance model.
`assignBehavior(...)` stores the config in EDM's per-variant dense config pool and creates the matching per-variant state slot. Runtime dispatch uses `BehaviorConfigRef`, not a virtual behavior object. Both overloads also snapshot the assigned config into `EntityStorage::homeConfigs` (and `homeDefaultConfig`), write `CharacterData::homeRole` / `behaviorType`, and call `syncNeedForRole`. After `m_entitiesMutex` is released, both overloads call `Behaviors::bindKinFollow(edmIndex, true)` so spawn and restore bind walk the live herd on the main thread. `getHomeConfig` / `homeWasDefaultConfig` expose that snapshot. `Behaviors::restoreHomeRole` uses it when the scheduled bias equals assign-time `homeRole`. Kin-follow policy lives in `Behaviors::` (`docs/ai/BehaviorModes.md`).

## Spatial Queries

Branch-local helper APIs:

- `scanActiveHandlesInRadius(...)`
- `scanActiveIndicesInRadius(...)`
- `scanGuardsInRadius(...)`
- `scanAlliedInRadius(...)` — factions whose directed stance from the caller is Allied (includes the diagonal)
- `scanHostileInRadius(...)` — factions whose directed stance from the caller is Hostile; returns empty immediately when `factionRowHasHostile()` is false, so cost is proportional to Hostile-faction membership, not all active entities. Used by `tryEngageHostileInRange` and Attack `tryAcquireTarget`
- `findNearestHostileIndex(...)` — nearest registered NPC on a Hostile cell of the caller's row; skips unpublished, unregistered, and optionally the player. Walks Hostile faction lists against positions published by `publishCoarseFrameCaches`, with no allocation. Safe for worker reads after that publish. Used by the coarse tracked village travel in `BackgroundSimulationManager`
- `getPublishedNpcPosition(...)` — position stamped for an EDM index by `publishCoarseFrameCaches`. Worker-safe after publish
- `walkPublishedNpcInRadius(...)` — visits registered living NPCs in radius using published positions. If the grid is empty it walks registered live NPCs with live positions. No prey filter. Worker-safe after publish. The need module filters prey
- `walkLiveNpcInRadius(...)` — visits every registered living NPC in radius using live positions. Main thread only. Coarse encounters use this walk at `HOSTILE_ENGAGE_RANGE` after BSM batches have joined. Spawn and restore kin-follow bind use this walk before the next publish

Both faction scans read the incrementally maintained faction index (AI-registered, alive entities; not tier-filtered) and are safe for worker reads during batches. When the published `AISpatialGrid` is live, the scan queries that grid and then applies the same alive, storage, stance, and player filters; emit order stays the faction-index walk. When the grid is empty, the scan walks the faction lists. `scanActiveIndicesInRadius` stays the Active-only linear scan (`src/managers/AIManager.cpp:1269`).

Fear contagion does not use those ordered scans. `walkAlliedInRadius` visits the same allied membership on the live grid, or the same linear faction walk when the grid is empty, and skips the rank sort and caller hit vector. Grid entries carry faction, tier, tracked, and memory flags filled at rebuild. `publishCoarseFrameCaches()` rebuilds the grid on the main thread from live AI-registered indices and stamps `m_publishedNpcPositions` / `m_publishedNpcValid` for those same live indices. The grid and those published position arrays clear on AI `clean`, `prepareForStateTransition`, and `resetBehaviors`.

Prefer EDM indices in behavior code to avoid repeated handle-to-index lookups.

Crowd queries (`include/ai/internal/Crowd.hpp`): `AIInternal::CountNearbyEntities` (Flee crowd-size tactic) and `AIInternal::GetNearbyEntitiesWithPositions` (Chase cluster center) wrap `scanActiveIndicesInRadius` filtered to `EntityKind::NPC` (player, projectiles, and area effects excluded) behind a per-worker `thread_local` cache, and exclude the caller's EDM index. `AIManager::update()` calls `InvalidateSpatialCache()` before dispatching batches; it advances a Crowd-owned monotonic stamp that never resets, so cached EDM indices never survive into a later frame or state (`m_frameCounter` restarts at 0 on `init()` / `prepareForStateTransition()`). Only Chase and Flee write `BehaviorData::cachedNearbyCount` / `cachedClusterCenter`. Wander, Attack, and the `shouldFleeFromFear` / `shouldRetaliate` crowd-courage bonus (called from Idle, Wander, Patrol, Follow, Forage) read them but see the cleared value (0), because a behavior transition clears `BehaviorData`. They do not use `CollisionManager::queryArea`: CollisionManager storage holds only static bodies and triggers.

## Faction Stance

`AIManager` owns a directed 16×16 Allied / Neutral / Hostile table between **NPC factions only**. This table is the engagement authority for NPC-vs-NPC targeting in Attack, Guard, and help-call scans. It is **not** a player-hostility bitmask, it does **not** default faction 0 vs 1 to Hostile (that default made warriors agro the player), and player actions never write it. `CharacterData.faction` is an NPC faction id; the player has none (`CharacterData::NO_FACTION`, see [Player Relations](#player-relations)). Humanoid NPC `Layer_Enemy` collision grouping follows the faction's relation toward the player. Monster and Animal `Layer_Enemy` follows that creature's `PlayerCreatureRelation` score. `syncFactionCollisionTowardPlayer` skips wildlife. The stance table does not drive either path. EDM stores the layers via `setNpcCollisionAsEnemy`; it does not consult faction id and does not call AIManager.

Defaults after `resetFactionStances()`:

- `stance[i][i] = Allied`
- `kMonsterFactionId` (14) is Hostile toward factions 0–13 and Neutral toward `kAnimalFactionId` (15)
- every other pair is Neutral, including animals toward everyone else and humanoid factions toward monsters and animals
- Those cells are written directly (`src/managers/AIManager.cpp:1549-1560`). Reset does not call `setStance` and emits nothing. `refreshFactionHasHostile` then runs for every row (`:1561-1563`), so `m_factionHasHostile[14]` is true and `scanHostileInRadius` from faction 14 does not take the empty early-out (`:2366`). Humanoid rows and the animal row have no Hostile cell, so their flags stay false. Recovery cells are then cleared unarmed (`:1564`).

Public APIs (main-thread writes; workers bind a const-ref `BehaviorContext` row plus a per-faction hostile flag, or `scanAlliedInRadius` / `scanHostileInRadius`):

- `getStance` / `setStance` / `isHostileTo` / `isAlliedTo`
- `worsenStance` (Allied → Neutral → Hostile)
- `improveStance` (Hostile → Neutral → Allied)
- `noteFactionPeaceAct` — one gift or completed trade between members of two NPC factions steps each eligible directed cell back once
- `tickFactionStanceRecovery` — one quiet-interval step on armed Hostile/Neutral cells
- `resetFactionStances()`
- `factionRowHasHostile()` — out-of-range returns false

Out-of-range gets return Neutral / false. Out-of-range or diagonal sets/worsen/improve are no-ops so the diagonal stays Allied.

`resetFactionStances()` runs from `init()`, `prepareForStateTransition()`, `clean()`, and `resetBehaviors()`. Reset also clears the recovery table to unarmed defaults and emits nothing.

Stance recovery is owned by `AIManager` on the main thread. The 16×16 `FactionStance` table stays three-valued. Quiet state lives in a second 16×16 `FactionStanceRecoveryCell` table (`lastDisturbGameTime`, `peaceActs`, `armed`). Workers never read that table.

- Quiet interval: `STANCE_RECOVERY_QUIET_GAME_SECONDS` (3600 game seconds). `tickFactionStanceRecovery()` runs at the start of `AIManager::update`, after the init/pause guard and before the empty-entity return. An armed off-diagonal Hostile or Neutral cell whose last disturb is at least 3600 game seconds ago steps once toward Allied, then restamps last disturb. Allied disarms.
- Peace acts: `STANCE_RECOVERY_PEACE_ACTS_PER_STEP` is 1. `noteFactionPeaceAct(a, b)` increments both directed cells; at count 1 each eligible cell steps once and the count resets. Allied cells ignore the act. Theft does not call this.
- A cell is armed by a real `setStance` or `improveStance` to Hostile or Neutral, by `worsenStance` (including when the cell is already Hostile), by a combat restart, or by a peace act that leaves the cell not Allied. A real commit to Allied disarms. `resetFactionStances()` writes defaults unarmed, so default monster Hostile (`kMonsterFactionId` toward 0–13) stays Hostile until a hit, theft worsen, `setStance`, or peace act arms it. Default humanoid Neutral stays Neutral until a peace act, a prior worsen, a hit, or `setStance` arms it.
- An NPC-versus-NPC hit between different in-range factions always restarts the quiet clock on both directed cells, clears peace-act counts, arms both cells, and still forces both directions Hostile. The restart runs before the already-Hostile return. Slice 18 Immediate `DamageEvent` commits reuse this same handler.
- Player gift, player trade, player theft, and player hits stay on standing / creature score. There is no live NPC-versus-NPC gift or trade completion path; tests and later NPC social callers invoke `noteFactionPeaceAct`.
- `captureFactionStances` / `restoreFactionStances` save and restore the
  16×16 cells and quiet-recovery cells. Restore writes the cells directly,
  refreshes `m_factionHasHostile`, emits nothing, and does not call
  `setStance`. Empty or mismatched `worldId` restores nothing and leaves
  `resetFactionStances`.

Coarse encounters reuse this stance table and the published creature-score bit. Pairing reads `isHostileTo` in either direction, then `Behaviors::isCoarseNeedEncounter` when the initiator is hunt-ready and the partner is prey, then `isCreatureHostileTowardPlayer` on a non-hunter Monster or Animal initiator when the partner is an Animal. The table itself is unchanged. Immediate coarse `DamageEvent` commits reuse the persistent Combat handler below.

A persistent `EventTypeId::Combat` handler (registered in `init()` when `EventManager` is already initialized) runs after the committed `DamageEvent` (`damage > 0`):

- After the damage and index checks, and before player-incident or same-faction returns, the handler calls `Behaviors::dropNeedOnPreyHit`. A hunter hit on prey resets that hunter's need through `Behaviors::satisfyNeed`. The later death-record consume does not drop that hunger a second time.
- Player attacker → `recordPlayerIncident(wasLethal() ? Kill : Assault, player, victim)`. No stance write.
- Player victim → no stance or standing change (the NPC's retaliation comes from `memoryData.lastAttacker`).
- NPC vs NPC with different in-range factions → restart both directed recovery cells, then both directions Hostile, with the territory settlement at the victim. Already-Hostile pairs still restart the quiet clock. Same-faction hits write no stance.

The handler is not unregistered on state transition; `clean()` removes it.

Real cell mutations dispatch `EventTypeId::StanceChanged` immediately (`StanceChangedEvent`: from, toward, old, new, settlementId, `isTowardPlayer() == false`). `setStance` / `worsenStance` / `improveStance` report settlement 0; the combat handler reports the settlement containing the victim. No-ops (already equal, out of range, diagonal) and `resetFactionStances()` emit nothing. `GamePlayState` owns the transient event-log handler; AIManager does not log.

## Territory Query

Main-thread only. Consumes Slice 2 `WorldManager::findSettlementAtPixel` / `findSettlementAtTile` (first match wins). Wilderness is not a faction. Do not put territory on `BehaviorContext`. Do not cache settlements every frame. Workers must not call WorldManager.

```cpp
struct TerritoryQueryResult {
    uint32_t settlementId{0}; // SettlementRecord.id, 1-based
    uint8_t faction{0};
};
std::optional<TerritoryQueryResult> queryTerritoryAtPixel(float worldX, float worldY) const;
std::optional<TerritoryQueryResult> queryTerritoryAtTile(int tileX, int tileY) const;
```

## Player Relations

The player is handled separately from NPC factions. `EDM::registerPlayer` sets `CharacterData::faction = CharacterData::NO_FACTION` (0xFF) and `EDM::setFaction` rejects `EntityKind::Player`. Humanoid player relation is per-faction standing in the EDM `SparseSidecar<PlayerFactionStanding>` (keyed by the player slot; NPCMemoryData stays 448 B). Monster and Animal player relation is the EDM `SparseSidecar<PlayerCreatureRelation>` keyed by the creature index. `ActorIdentity` does not store a relation. `Behaviors::getRelationshipLevel` remains emotions + interaction memories; standing and creature scores are not mixed into it.

```cpp
enum class PlayerIncident : uint8_t { Assault, Kill, Theft, Gift };
void recordPlayerIncident(PlayerIncident incident, EntityHandle player, EntityHandle npc);
void adjustPlayerStanding(EntityHandle playerHandle, uint8_t towardFaction, int8_t delta);
int8_t getPlayerStanding(EntityHandle playerHandle, uint8_t faction) const;
void capturePlayerStanding(EntityHandle player, const std::string& worldId,
    PlayerStandingSaveBlob& out) const;
void restorePlayerFactionStanding(EntityHandle player,
    std::string_view savedWorldId,
    std::span<const int8_t> scores,
    std::string_view currentWorldId);
void restorePlayerCreatureScore(size_t edmIndex, int8_t score);
FactionStance getPlayerRelation(uint8_t faction) const; // for the current player handle
int8_t getPlayerCreatureScore(size_t edmIndex) const;
FactionStance getPlayerCreatureRelation(size_t edmIndex) const;
```

All writes are main-thread only in gameplay. Load-time seed and identity write run on the load worker inside LoadingState's exclusive window, same as `assignBehavior` / populate. Humanoid deltas: Assault `-10` (only while the relation is not already Hostile), Kill `-30` (always), Theft `-25`, Gift `+15`. Standing and creature scores clamp to `[-100, 100]`; the relation is derived: `<= -50` Hostile, `>= +50` Allied, else Neutral.

`assignBehavior` seeds a Monster or Animal score when the sidecar is absent (`src/managers/AIManager.cpp:947`, `:1040`, `:1692-1716`). Re-assign does not overwrite a live score. Seed looks up kind data by `CharacterData::typeId`. A Monster seeds `-50` when `MonsterTypeInfo::hostileToPlayer` is true, else `0`. Missing JSON `hostileToPlayer` loads as true (`src/managers/EntityDataManager.cpp:5322`). A missing type row also seeds Hostile. An Animal seeds `-50` when `SpeciesInfo::predator` is true, else `0`. Missing JSON `predator` loads as false (`:5481`). No species or monster name is special-cased in the seed path. After seed, `syncNpcCollisionTowardPlayer` sets `Layer_Enemy` from that creature's score.

`recordPlayerIncident` is a no-op for an invalid or non-`EntityKind::Player` player, or a non-`EntityKind::NPC` target. When `CreatureCategory` is `Monster` or `Animal`, it writes that creature's score and returns before the faction read (`src/managers/AIManager.cpp:1616-1619`). The gate is category, not faction id, so a goblin overridden onto faction 1 still does not move Warrior standing. Wildlife Assault sets the score to `PLAYER_STANDING_HOSTILE_AT` (`-50`) while the creature is not already Hostile (`:1733-1737`). Humanoid Assault stays `-10`. Kill, Theft, and Gift use the same deltas as faction standing. A Monster or Animal incident writes no `PlayerFactionStanding`, so factions 1, 2, 14, and 15 stay at 0 unless another writer moves them. A humanoid faction `>= MAX_FACTIONS` is a no-op. Kind stays `EntityKind::NPC`. Settlement id comes from `queryTerritoryAtPixel` at the NPC.

After a Monster or Animal direct write actually changes the victim's score, `applyWitnessedCreatureIncident` runs on the main thread in the same incident call (`src/managers/AIManager.cpp:1778`, `:1781-1881`). The pass still runs when that score change leaves the victim's derived relation unchanged. Each living same-kind creature in `PLAYER_INCIDENT_WITNESS_RADIUS` (`250` px, inclusive, the `Behaviors::HOSTILE_ENGAGE_RANGE` constant, not detection-scaled) adds half of the victim's applied delta (`PLAYER_INCIDENT_WITNESS_NUMERATOR` / `PLAYER_INCIDENT_WITNESS_DENOMINATOR`, toward-zero) to its own score. Same clamp `[-100, 100]` and thresholds (`<= -50` Hostile, `>= +50` Allied). Applied delta is `next - current` after the victim write. Kill `-30` witnesses `-15`; Theft `-25` witnesses `-12`; Gift `+15` witnesses `+7`; wildlife Assault from `0` applies `-50` and witnesses `-25`. Wildlife Assault sets the score to `-50` from any non-Hostile value, so a gifted deer at `90` applies `-140` and witnesses `-70`. If the half truncates to `0`, that witness is a no-op. Same-kind is `category` plus `typeId` (`monsterTypeId` / `speciesId`); `subtypeId` and faction are ignored, so Goblin Scout and Goblin Brute witness each other, and deer and wolf do not. The pass skips the victim, dead creatures, and unregistered indices. All four incidents witness. The witness uses the victim's applied delta after the Slice 15 write, not the humanoid Assault `-10`. A no-op direct write (Assault while already Hostile, or a clamp that leaves the score unchanged) skips the pass. Humanoid incidents stay on faction standing and do not witness. `adjustPlayerStanding` and `restorePlayerFactionStanding` do not witness.

The pass reuses the existing AI spatial membership. When `m_npcSpatialGrid` is live it calls `queryRadius` around the victim's live EDM position; hit membership and positions are the last `rebuildNpcSpatialGrid`. The victim need not be in the rebuilt grid, and the pass reads victim `category`, `typeId`, and position without requiring the victim to be alive, so a lethal victim still centers the scan. When the grid is empty (tests, first frames, `clean` / `prepareForStateTransition` / `resetBehaviors` clear) it walks `m_storage.edmIndices` with live EDM positions and the same alive + registered filter as the rebuild. It does not rebuild the grid inside the incident. A 0 Hz / Hibernated creature in radius still receives the sidecar write (seeded with `seedPlayerCreatureRelationIfAbsent` if missing) and is not woken: no `setSimulationTier`, no `assignBehavior`, no Active/coarse buffer. Collision resync is allowed. Per witness whose derived relation changes, and only for the current player handle, `syncNpcCollisionTowardPlayer` runs for that witness and `StanceChangedEvent` emits at the witness position. `m_creatureHostileTowardPlayer` refreshes on the next `publishCoarseFrameCaches()`, same lag as a direct Slice 15 write.

`adjustPlayerStanding` (`:1652`, tests and debug R) has no category gate. It still applies a raw delta, including to factions 14 and 15, through `applyPlayerStandingDelta` with settlement 0. Wildlife collision and `hostileTowardPlayer` ignore factions 14 and 15.

`capturePlayerStanding` (`:1893-1898`) copies `worldId` and the 16 `getPlayerStanding` scores into a caller blob. `restorePlayerFactionStanding` (`:1913-1946`) is the standing load write. Main thread only. It is a no-op unless `player` is a live `EntityKind::Player` and `scores.size()` is 16. Empty `savedWorldId`, or a mismatch with `currentWorldId`, replaces all 16 scores with 0. Otherwise each score is clamped to `[PLAYER_STANDING_MIN, PLAYER_STANDING_MAX]` (`[-100, 100]`) and the sidecar row is replaced through `EntityDataManager::replacePlayerFactionStanding`. Restore does not call `addPlayerFactionStanding` or `adjustPlayerStanding`, so a second restore of the same blob stays at the saved scores. If `player` already matches `m_playerHandle`, restore resyncs all 16 humanoid factions with `syncFactionCollisionTowardPlayer`. Restore does not walk `PlayerCreatureRelation`, does not write that sidecar, and does not emit `StanceChangedEvent`. Wildlife scores stay off this path. `SaveGameManager` returns the standing blob; the caller unpacks `worldId` and the 16 scores. Production `GamePlayState::enter()` calls `setPlayerHandle`, then `restorePlayerFactionStanding`.

`restorePlayerCreatureScore` (`:1948-1972`) is the wildlife load write. Main thread only. It is a no-op unless `edmIndex` is a live `EntityKind::NPC` whose category is Monster or Animal. The score is clamped to `[PLAYER_STANDING_MIN, PLAYER_STANDING_MAX]` and written onto that creature's `PlayerCreatureRelation`. When `m_playerHandle` is live, restore resyncs that creature's collision. Restore does not record an incident, does not run the witness pass, and does not emit `StanceChangedEvent`. Factory `assignBehavior` still seeds a missing wildlife score from kind data; actor restore then replaces that seed. Humanoid actor records do not call this write.

`syncNpcCollisionTowardPlayer` (`:1978-2003`): `CreatureCategory::NPC` uses `getPlayerRelation(faction)`; Monster and Animal use `getPlayerCreatureRelation(edmIndex) == Hostile`. `syncFactionCollisionTowardPlayer` (`:2005-2022`) skips Monster and Animal members so a faction-1 standing change cannot overwrite a goblin overridden onto faction 1. Create still defaults to not-Enemy; seed then syncs from the score. `setPlayerHandle` resyncs all 16 factions, then walks the creature-score sidecar and resyncs those indices (`:1115-1128`). `GamePlayState` creates the player after load and calls `setPlayerHandle`.

When a humanoid delta changes the derived relation, AIManager resyncs that faction's collision (current player handle only) and emits `StanceChangedEvent` with `isTowardPlayer() == true`, `fromFaction` = the NPC faction, `towardFaction = NO_FACTION`, old/new relation, and the incident settlement. A wildlife relation change resyncs that creature's collision only and emits the same event with `fromFaction` = the creature's faction id.

Producers: the combat handler (Assault/Kill), `SocialController::reportTheft` (player thief → Theft), and `SocialController::recordGift` (Gift). None writes the stance table.

Workers never read standing or the creature score. `publishCoarseFrameCaches()` rebuilds `m_playerHostileByFaction` from the player sidecar and fills `m_creatureHostileTowardPlayer` from the creature-score dense list (`:2120-2138`). `processBatch` and BSM set the by-value `BehaviorContext::hostileTowardPlayer` from the creature bit for Monster/Animal, otherwise from the faction bit (`:3302`, `src/managers/BackgroundSimulationManager.cpp:666`, `:758`). `clean()` and `prepareForStateTransition()` clear both published arrays and keep capacity (`src/managers/AIManager.cpp:363-364`, `:452-453`). `resetFactionStances()` does not touch standing or creature scores. The faction sidecar dies with the player slot. The creature sidecar dies with the creature slot (destroy, reuse, `prepareForStateTransition`, `clean`). A new player starts at 0. A new wildlife spawn seeds from kind data. Standing restore does not run on unload.

## Environment Snapshot

`AIManager` owns `m_environmentSnapshot` (`detectionScale`, `moveSpeedScale`, `cautionScale`, `period`). `publishCoarseFrameCaches()` fills it on the main thread from `hourToTimePeriod(GameTimeManager::getGameHour())` and the last `EventTypeId::Weather` type. `combineEnvironmentScales` still writes the three scales and now stores that `TimePeriod` on the snapshot. Scale math is unchanged. The snapshot has no weather field and no season field. The same publish copies `m_lastWeatherType` into `m_publishedWeather`, copies `GameTimeManager::getSeason()` into `m_publishedSeason`, and calls `refreshShelterPublish()`. `update()` and `BackgroundSimulationManager::update()` both call that publish before their batches. `update()` then copies the snapshot, published weather, published season, and shelter walkable span into `processBatch` (same as `gameTime`). After that publish, BSM workers may read `getEnvironmentSnapshot()`, `getPublishedWeather()`, `getPublishedSeason()`, and `getPublishedShelterWalkables()`. There is no setter. Workers do not call `getCurrentWeather()`, `GameTimeManager`, or `WorldManager`. Tests that call `setCurrentWeather` or change the clock season must `publishCoarseFrameCaches()` before expecting shelter or herd home. Herd policy stays in SeasonHerd (`docs/ai/SeasonHerd.md`).

`refreshShelterPublish()` is main-thread. If `WorldManager` is not initialized, it clears `m_shelterWalkables` and resets `m_shelterWalkableVersion` to `UINT64_MAX`. Otherwise it reads `WorldManager::getWorldVersion()` and returns when that version matches the cached one. On a version change it calls `WorldManager::copyBuildingShelterWalkables` into the reused `m_shelterWalkables` buffer (`reserve(256)` in `init`) and stores the version. `clear()` keeps capacity. Shelter policy stays in RoleSchedule (`docs/ai/BehaviorModes.md`).

A persistent `EventTypeId::Weather` handler (also registered in `init()`, not from `GamePlayState`) stores only the last weather type; weather params (intensity, visibility) are not read, because the weather rows already encode visibility. Default until the first event is Clear. `getCurrentWeather` reads that fact. `setCurrentWeather` writes it and does not emit. Restore writes the fact, then re-emits Weather through `EventManager::changeWeather`. `prepareForStateTransition()` and `clean()` reset cached weather and the snapshot to identity (`period` Day). `clearHarvestableSnapshot()`, which those paths already call, also clears shelter walkables, resets the walkable version to `UINT64_MAX`, resets published weather to Clear, and resets published season to Spring. The handler stays registered across transitions and is removed only in `clean()`.

`init()` requires `PathfinderManager`, `CollisionManager`, and `EntityDataManager` to be initialized. After `registerDefaultBehaviors()`, it calls `Behaviors::rebuildRoleScheduleTables()`, then `Behaviors::rebuildKinFollowRoleTables()`, then `Behaviors::rebuildSeasonHerdRoleTables()`, then `Behaviors::rebuildBreedingSpeciesTables()`. Production `GameEngine::init` waits for those three managers before queuing `AIManager::init`.

Combine is `combineEnvironmentScales(TimePeriod, WeatherType)`: `timeScale * weatherScale`, each output clamped to `[0.25, 1.5]`. There is no visibility multiply (Slice 6R WP5). `Custom` weather uses Clear scales. Tables live in `src/ai/EnvironmentModifiers.cpp`.

## Harvestable Snapshot and Survival Need

Forage workers never query `WorldResourceManager`. `AIManager` owns a
main-thread snapshot of the active world's harvestables:

- `refreshHarvestableSnapshot()` runs from `publishCoarseFrameCaches()` after
  the environment snapshot. `update()` and BSM both call that publish. It reads
  `WorldResourceManager::getHarvestableVersion()` **before**
  copying; if the version equals the cached one it returns with no WRM traffic.
  Otherwise it copies the active world's harvestable indices into a reusable
  scratch buffer, sorts them, and gathers live, non-depleted EDM harvestables
  (`HarvestableSnapshotEntry{position, handle, staticIndex}`).
  `bucketHarvestableSnapshot()` then counting-sorts them into
  `m_harvestableSnapshot` by 512 px grid cell (`HarvestableSnapshotView::CELL_SIZE`
  = `SCARCITY_RADIUS`), ascending static index inside each cell, with
  `m_harvestableCellStarts` holding `cols × rows + 1` offsets. All buffers are
  reused members; a rebuild costs O(harvestables + cells) and happens only on a
  version change.
- The snapshot is passed to `processBatch` as a `HarvestableSnapshotView`
  (entries, cell offsets, origin, dims) and is read-only while batches run.
  After `publishCoarseFrameCaches()`, BSM workers read the same view through
  `getHarvestableSnapshotView()`.
  Forage scans touch only the cells within 512 px (at most 3×3), not the whole
  world. `getHarvestableSnapshot()` and `getHarvestableSnapshotRebuildCount()`
  are main-thread diagnostics.
- After `refreshHarvestableSnapshot()`, `refreshScarcityPublish` copies
  `HarvestRespawn` scarce areas and `WorldManager::copySettlements` into
  reusable member buffers, then rebuilds stocked clusters from the current
  snapshot when that snapshot rebuilt or the cluster list is empty. A
  published settlement center is `(centerTile + 0.5) * TILE_SIZE`. A
  stocked cluster is a snapshot cell with at least `SCARCITY_THRESHOLD`
  available nodes whose centroid is not in a scarce area. Workers and the
  coarse step read `getPublishedScarceAreas()`,
  `getPublishedSettlementCenters()`, and `getPublishedScarcityClusters()`.
  They do not call `HarvestRespawn` or `WorldManager`. `clearHarvestableSnapshot`
  clears those buffers, the shelter walkables, published weather, and published
  season with the harvestable snapshot on AI `clean` and `prepareForStateTransition`.
  Relocation policy stays in the need module.
- `syncNeedForRole(edmIndex, type, defaultConfig)` runs at both
  role-assignment sites and calls `Behaviors::syncNeedForRole`. That module
  ensures an EDM `NpcNeedData` entry for civilian Idle/Wander default-config
  roles, predator animals, and `hunts` monsters. A new entry is seeded via
  `Behaviors::seedNeed` with a per-entity pressure stagger and the forage
  leash (home = current position; `MERCHANT_FORAGE_LEASH_RADIUS` for
  merchants, 0 otherwise). Existing entries are never re-seeded, so the anchor
  survives `switchBehavior()` round trips. Civilian entries are removed on
  preset, explicit config, or non-civilian role assigns. Hunter entries
  survive later role assigns. Forage assignments leave the entry to
  `initForage`.
- `walkPublishedNpcInRadius` visits registered living NPCs in radius using
  positions published by `publishCoarseFrameCaches`. If the grid is empty it
  walks registered live NPCs with live positions. The need module filters
  prey. Workers may call it after publish.
- `commitQueuedHarvests()` drains `AICommandBus` harvest requests into the
  reusable `m_pendingHarvests`, sorts by (harvestable static index, harvester
  EDM index) so the lowest harvester index wins a contested node, and rejects
  stale harvester handles, harvesters without an inventory, stale harvestable
  handles, and harvesters farther than `Behaviors::FORAGE_STALL_REACH` from the
  node. `required` is `max(yieldMin, yieldMax)`; a non-positive required skips
  the commit. It pre-checks
  `EDM::canAddToInventory(inventory, yieldResource, required)`. On a miss,
  `Behaviors::consumeForHarvest` sheds Material into the reusable
  `m_consumptionChanges` buffer (`reserve(8)` in `init`, `clear()` per command
  and in `clean()` / `prepareForStateTransition()`, capacity kept). A shed
  does not clear need. A false return dispatches any stuck `"consumed"`
  changes, calls `Behaviors::abandonForageInventoryFull` (cooldown to the
  240 s cap, `restoreHomeRole`, pressure kept), and does not deplete. A full
  rollback restored the inventory and left need untouched, so that dispatch
  is empty. A true return calls
  `HarvestCommit::commit(node, harvester, NPC_HARVEST_RESERVE)`. A `nullopt`
  with a non-empty shed calls `Behaviors::restoreHarvestShed`; `"consumed"`
  is dispatched only for units that stayed removed, and need is left at the
  pre-shed values. On a yield it dispatches `"consumed"` for the shed, adds
  to the forager inventory, dispatches `"harvested"`, and, after a
  successful add, calls `edm.appendRestockPending` with the forager handle,
  yielded handle, and landed quantity. A failed add does not queue. The
  append is a no-op when play restock recording is off. `AIManager` does
  not include `RestockController` and does not move restock inventory.
  Drain is `RestockController` on the next `GamePlayState::update`
  ([RestockController](../controllers/RestockController.md)). The commit
  then calls `Behaviors::satisfyNeed`, then `Behaviors::restoreHomeRole`
  (scheduled home config for the published period; `returnBehavior` is
  diagnostics/fallback only when `homeRole` is None). A failed
  `addToInventory` during restore is logged inside `restoreHarvestShed`; the
  buffer then holds one change per handle for the units that stayed removed,
  and `consumeForHarvest` returns true only when the yield then fits. Workers
  do not consume.
  `BackgroundSimulationManager` publishes coarse caches with
  `publishCoarseFrameCaches()`, lets workers enqueue harvests from
  `advanceCoarseForage`, then calls `commitQueuedHarvests()` and
  `commitQueuedBehaviorTransitions()` at the end of its update. Drain-once:
  the next `AIManager::update` sees empty queues.
- `prepareForStateTransition()` and `clean()` clear the snapshot, scratch,
  pending harvests, and `m_consumptionChanges`, call
  `EntityDataManager::clearRestockPending()`, and reset the cached version;
  `AICommandBus::clearAll()` clears queued harvests. Commit-time generation
  checks cover leftovers.

Need eligibility, growth, threshold, forage vs hunt motive, prey test,
pressure reset, and hunt consume live in the need module; see
[Behavior Modes](BehaviorModes.md#survival-need-and-forage). The persistent
Combat handler calls `Behaviors::dropNeedOnPreyHit` on a hunter-prey hit.
Active consume of a fresh prey death runs on the main thread after the
command-bus commit.

## Combat and Memory Integration

Combat and social reactions rely on EDM-backed memory data plus AI-layer
behavior logic:

- `EventManager` applies core `DamageEvent` results and calls EDM factual
  recording through `EntityDataManager::recordCombatEvent()`
- EDM stores combat totals, last attacker/target bookkeeping, and memory records
- behavior executors consume those records and decide fear, aggression, alert,
  flee, guard, or attack responses
- `AIManager::update()` publishes `publishFearContagionSnapshot` before
  batches. The snapshot is indexed by the EDM hot-data slot span, not live
  entity count. The fused batch loop then runs emotional decay, staggered
  fear-contagion pull, and behavior execution.

Ranged attack behavior queues projectile work through `AICommandBus`. The main
thread validates the attacker handle/index before spawning projectiles; failed
ranged attempts feed `BehaviorMessage::RANGED_ATTACK_FAILED` back to the
attacker so the attack executor can re-evaluate positioning or fallback choices.

See [NPC Memory](NPCMemory.md).

## Threading Model

`AIManager` follows the repository threading pattern:

```cpp
auto decision = WorkerBudgetManager::Instance().shouldUseThreading(SystemType::AI, count);
// execute
WorkerBudgetManager::Instance().reportExecution(SystemType::AI, count,
    decision.shouldThread, batchCount, elapsedMs);
```

Worker threads do not mutate global AI ownership structures directly. They operate on EDM-backed entity data and emit deferred outputs.

## State Transition

Call `prepareForStateTransition()` before tearing down AI-heavy states. This prevents stale work, clears transient orchestration state, and aligns with the expected manager shutdown order.

## Related Docs

- [Behavior Execution Pipeline](BehaviorExecutionPipeline.md)
- [Behavior Modes](BehaviorModes.md)
- [SeasonHerd](SeasonHerd.md)
- [Breeding](Breeding.md)
- [Behavior Quick Reference](BehaviorQuickReference.md)
- [NPC Memory](NPCMemory.md)
