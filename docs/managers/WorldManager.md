# WorldManager

**Code:** `include/managers/WorldManager.hpp`, `src/managers/WorldManager.cpp`

## Overview

`WorldManager` owns the active world, chunk-oriented rendering setup, world
generation/loading, and coordinates harvest/NPC populate helpers. Harvest spawn
policy lives in `WorldHarvestInit`; spawn policy lives in `WorldPopulation`
and the `spawnNpc` / `spawnMonster` / `spawnAnimal` helpers. Registry and
settlement queries stay on WorldManager.

## Responsibilities

- load and unload worlds
- expose world bounds and dimensions
- coordinate chunk cache invalidation and season-driven tile refresh
- initialize harvestable/resource entities for the active world (`WorldHarvestInit`)
- populate settlement NPCs, wilderness Warriors, and capped wildlife after resource init (`WorldPopulation` / spawn helpers, keyed by `worldId`)
- destroy that world's harvestables then enqueue populated NPCs, including wildlife, on unload
- set the active world explicitly on `WorldResourceManager`

## Active World Handoff

When a world becomes current, `WorldManager` explicitly calls:

```cpp
WorldResourceManager::Instance().setActiveWorld(worldId);
```

This replaces the older event-driven active-world ownership model. Do not document or rely on `WorldManager` subscribing itself to world events to discover the active world.

## Harvestable Initialization

`loadNewWorld` and `loadWorld` call `WorldHarvestInit::initialize` after WRM
`setActiveWorld`. Spawn behavior is obstacle-aligned, with biome/elevation
fallbacks when no dedicated tile obstacle exists. Harvestables are static EDM
entities registered into WRM.

`unloadWorldLocked` snapshots that world's harvestable static indices from WRM,
destroys them via `EntityDataManager::destroyEntity` (immediate static path),
then clears populated NPCs and calls WRM `removeWorld`. `WorldManager::clean`
uses the same locked unload. Public `unloadWorld` drains the EDM destruction
queue after locks drop; the `loadNewWorld` worker uses locked unload only.

### Obstacle-aligned spawning

For obstacle-backed resources, every matching tile obstacle becomes a harvestable at the same tile-centered position:

- `TREE` -> wood
- `ROCK` -> stone
- ore deposit obstacles -> ore harvestables
- gem deposit obstacles -> gem harvestables

This keeps:

- rendered obstacle location
- harvest interaction point
- depletion/update flow

in sync.

### Fallback biome/elevation spawning

Some resources are still distributed by biome or elevation when no dedicated tile obstacle exists:

- forest-only rare materials
- celestial or swamp specialty resources
- high-elevation specialty stone/resources

## World Population

`loadNewWorld` with `populate = true` calls
`EntityDataManager::clearDeadTrackedActors()` and then
`populateWorldEntities()` immediately after
`WorldHarvestInit::initialize`, still under `m_worldMutex`. `populate = false`
keeps the session dead-id set. Population is a
load-time helper (`WorldPopulation` + spawn helpers), not a manager singleton and
not a `GamePlayState` tile loop. `populateWorldEntities` is public. The no-arg
form is the `loadNewWorld` path. The span overload seeds live restored
handles, then populate, then stores the combined registry. Restore does
not register handles. A matching restore-then-populate caller uses
`loadWorld`, then `populateWorldEntities(restoredHandles, true)`. An older
slot uses `populateWorldEntities(restoredHandles)` with the default
`matchingWorldRestore = false`. Details:
[World Population](../world/WorldPopulation.md).

- `WorldGenerationConfig::populate` (default `true`) gates the call. `false`
  skips population entirely: no populate registry entry, no NPCs. Tiles,
  settlement records, and harvestables are still generated. AIDemo and
  EventDemo set it `false` (they spawn their own NPCs), as do test fixtures
  that need an empty NPC set. A new game keeps the default. A saved load
  uses `loadWorld`, which forces `populate = false`. An older slot uses
  `loadNewWorld` with `populate = false`.

- Per overworld settlement: 1 merchant, 2 guards, 4 villagers. Empty
  `behaviorOverride` keeps `classes.json` suggestedBehavior (Idle/Guard/Wander).
- Sparse forest/haunted wilderness (Human/Warrior, faction 1) pass empty
  `behaviorOverride` so class Chase is home role. They are not Hostile until
  combat/theft writes stance. Do not change Warrior `suggestedBehavior` in JSON.
- After Warriors, populate places capped wildlife: at most 32 Adult animals
  on plains/forest/swamp and 16 Scout monsters on forest/haunted, still
  inside the shared 256. Wilderness monsters are loaded types except Dragon
  and Boss. Details: [World Population](../world/WorldPopulation.md).
- Total populated NPCs are capped at 256 per `worldId`.
- `appendPopulatedNpc(worldId, handle)` is the main-thread birth append.
  It returns false when the `worldId` is missing, the handle is invalid, or
  the registry is already 256; otherwise it pushes the handle
  (`src/managers/WorldManager.cpp:664-677`).
- Default simulation tier is Active; `BackgroundSimulationManager` retier
  after the player exists. Populate does not assign tiers from camera/player.
- Registry is keyed by `worldId`. If that id is already populated, skip
  (idempotent). `unloadWorldLocked()` / `clearPopulatedNpcs` queue those
  NPC handles for destroy and drop the registry entry before
  `m_currentWorld.reset()`. `unloadWorld()` drains the EDM destruction
  queue on the calling (main/test) thread after dropping world locks, then
  calls `EntityDataManager::clearDeathRecords()`. Hunt records clear.
  Session dead-id facts stay.
- `LoadingState` takes the exclusive structural window (`setGlobalPause(true)`).
  Gameplay producers pause; EventManager stays the gameplay and lifecycle bus
  with deferred drain on so WorldLoaded can complete (WorldManager is not
  paused). GameEngine skips destroy-drain while globally paused.
  `GamePlayState::enter()` already `setGlobalPause(false)`.
- Public queries (shared `m_worldMutex`): `isWorldPopulated(worldId)` and
  `getPopulatedNpcCount(worldId)` for the populate registry; `getSettlements()`,
  `copySettlements`, `findSettlementAtTile`, and `findSettlementAtPixel` for
  the current world (same current-world rule as `getTileCopyAt`).
  `copySettlements` fills a caller buffer and clears it first.
  `AIManager` uses that copy when publishing settlement centers.
  `copyBuildingShelterWalkables` is a main-thread world-tile copy. It takes
  a unique lock because it writes the reusable `m_shelterSeen` scratch.
  It clears the caller buffer first. The scratch resizes to `width * height`,
  fills 0, and keeps capacity across copies. For each `BUILDING` tile it
  emits the pixel center of the first walkable 4-neighbor in order North,
  East, South, West. Walkable means `!isWater && obstacleType == NONE &&
  buildingId == 0`. If that first walkable neighbor was already emitted,
  that `BUILDING` tile adds nothing. `unloadWorldLocked`,
  `prepareForStateTransition`, and `clean` clear the scratch and keep
  capacity. The buffer does not outlive the world. `WorldManager` does not
  own shelter policy. Pathfinding still treats `BUILDING` as blocked.
  `AIManager` copies these points on the main thread when
  `getWorldVersion()` changes. A later tile change that bumps
  `m_worldVersion` is picked up on the next publish.
- Discovery bits live on `WorldData`, not in this manager. `loadNewWorld`
  allocates them in `WorldGenerator::generateNoiseMaps` immediately after the
  tile grid. `unloadWorldLocked` calls `clearDiscovery()` (zeroes the bytes,
  keeps capacity and chunk dimensions) and then destroys the world pointer.
  Pause does not unload.
- Forwarders, next to `getSettlements`: `markPlayerDiscovery` (exclusive lock),
  `copyDiscovery` (shared lock), `restoreDiscovery` (exclusive lock). They do
  not walk neighbors. The 3×3 mark is `WorldData::markExploredNeighborhood`.
  `SaveGameManager` does not call these; the caller copies or restores.
- Debug `R` Warriors spawned from `GamePlayState` via `spawnNpc` are not
  registered in the populated-NPC map. `R` drops the player's standing with
  faction 1 to `AIManager::PLAYER_STANDING_MIN` (`adjustPlayerStanding`) so the
  spawn is a combat hook; the NPC stance table is untouched.

Do not dump later-slice policy into WorldManager (environment/stance/forage/
decision → AI/EDM; discovery → WorldData + SaveGameManager + HUD; background
tick → BSM).

A new game does not populate from `GamePlayState`. A saved load generates
with populate off, then `GamePlayState::enter()` calls
`populateWorldEntities(handles, matching)` after restore. `WorldData` keeps
the `WorldGenerationConfig` used to generate it. `WorldGenerator::generateWorld`
copies that config onto the new world. `copyGenerationConfig` returns it
under the world lock. `WorldGenerator::generateWorld` returns null when
width or height is outside 1–1024
(`WorldGenerator::MAX_GENERATED_WORLD_DIMENSION`). `loadGeneratedWorld`
treats that null as failure.

`loadWorld(config)` regenerates from the saved config, forces
`populate = false`, does not call `clearDeadTrackedActors()`, and does not
populate. The generated `WorldData` stores that forced config, so
`copyGenerationConfig` after `loadWorld` returns `populate = false`.
`loadNewWorld` stays the new-game generator. Restore of discovery,
harvest, tracked actors, and herds stays on the main thread after
`loadWorld`. Matching restore then calls
`populateWorldEntities(handles, true)`. An older slot without a world
block uses `populateWorldEntities(handles)` with the default
`matchingWorldRestore = false`. Production `LoadingState` calls
`loadWorld` for `SavedWorld`, `loadNewWorld` with `populate = false` for
`OlderSlot`, and `loadNewWorld` for `NewWorld`.

## Rendering Notes

- GPU path records tile sprites directly; chunk textures are not used for scene submission.
- Season changes update cached texture IDs and invalidate relevant chunk work.

## Tile harvest restore

`handleHarvestResource` clears `obstacleType` and `resourceHandle` only when the
tile had an obstacle, and returns false for EDM-only nodes. Removal callers are
`GamePlayState`'s transient Harvest handler and matching
`HarvestRespawn::restoreWorldHarvest`, which clears a depleted obstacle tile
through that same write.

`restoreHarvestObstacle(x, y, obstacle, resource)` writes a snapshotted obstacle
back through `applyTileUpdateLocked` (deferred `TileChanged`). It returns false
when uninitialized, the position is invalid, or `obstacle` is `NONE`.
`update()` stays empty. `HarvestRespawn::clear()` runs from
`prepareForStateTransition` and from `unloadWorldLocked` after
`destroyHarvestablesForWorld`.

## Event Notes

`WorldManager` still triggers world loaded/unloaded events through `EventManager`. `setupEventHandlers()` still exists as a thin wrapper around `TileRenderer::subscribeToSeasonEvents()` (persistent Time handler). It is not a second public subscribe API; prefer subscribe-from-init / first load.

## Guidance

- Treat world harvestables as EDM entities registered into WRM, not as an internal WorldManager-only resource table.
- If you add a new harvestable obstacle type, update both the world generation/render data and `WorldHarvestInit`.
