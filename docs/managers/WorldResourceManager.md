# WorldResourceManager

**Code:** `include/managers/WorldResourceManager.hpp`, `src/managers/WorldResourceManager.cpp`

## Overview

`WorldResourceManager` is a registry over EDM data, not a quantity store.

It tracks:

- which inventories belong to which world
- which harvestables belong to which world (the harvestable spatial index is
  the single world-membership + spatial index, EDM indices only)
- spatial indices for dropped items, harvestables, and containers
- the currently active world for proximity queries

Actual inventory quantities, dropped items, and harvestable state live in `EntityDataManager`.

## Responsibility Boundary

WRM behavior is query and registration focused. Quantity mutation belongs in EDM
inventory/resource APIs, not in WRM transfer-style APIs.

Harvest depletion is not WRM policy. `HarvestCommit::commit`
(`include/world/HarvestCommit.hpp`, main thread) is the single depletion path
for the player and AI; WRM only versions the registry and counts available
nodes for it.

## Core API

### Lifecycle

```cpp
init();
clean();
prepareForStateTransition();
update(deltaTime); // HarvestRespawn::tick; no-op when not initialized
```

`prepareForStateTransition()` clears registries, spatial indices, reverse lookups, and the active world (stale EDM indices from the previous state), then re-creates the `"default"` world entries. AI-heavy states call it after `WorldManager::unloadWorld()` (see State Transition Notes).

### World Tracking

```cpp
createWorld(worldId);
removeWorld(worldId);
hasWorld(worldId);
getWorldIds();
setActiveWorld(worldId);
getActiveWorld();
clearSpatialDataForWorld(worldId);
```

### Registration

```cpp
registerInventory(inventoryIndex, worldId);
unregisterInventory(inventoryIndex);

registerHarvestable(edmIndex, position, worldId);
unregisterHarvestable(edmIndex);
copyHarvestableIndices(worldId, out);  // snapshot static EDM indices; unordered; does not destroy

registerDroppedItem(edmIndex, position, worldId);
unregisterDroppedItem(edmIndex);

registerContainerSpatial(edmIndex, position, worldId);
unregisterContainerSpatial(edmIndex);
```

Harvestables have one container per world: the harvestable `SpatialIndex`
(world-membership + spatial index, EDM indices only) plus the
`m_harvestableToWorld` reverse lookup. `getHarvestableCount`,
`copyHarvestableIndices`, `queryHarvestableTotal`, `getWorldResources`, and the
radius queries all read it, so `clearSpatialDataForWorld` and `removeWorld`
empty the count and copy as well as the radius queries. The
`harvestablesRegistered` stat tracks the same container (register, unregister,
`clearSpatialDataForWorld`, `removeWorld`).

`copyHarvestableIndices` order is unspecified. Callers needing a deterministic
order sort the result (`AIManager::refreshHarvestableSnapshot` sorts by static
index before building the worker snapshot).

### Spatial Queries

```cpp
queryDroppedItemsInRadius(center, radius, outIndices);
queryHarvestablesInRadius(center, radius, outIndices);
queryContainersInRadius(center, radius, outIndices);
findClosestDroppedItem(center, radius, outIndex);
countAvailableHarvestablesInRadius(center, radius);  // live, non-depleted, any kind
```

`countAvailableHarvestablesInRadius` walks the active world's harvestable grid
cells directly under the shared registry lock (allocation-free) and counts live,
non-depleted harvestables of any resource kind. `HarvestCommit` uses it for the
NPC area reserve and the scarcity threshold.

`getStats().queryCount` counts `queryHarvestablesInRadius`,
`copyHarvestableIndices`, and `countAvailableHarvestablesInRadius` calls (and
therefore also the player `HarvestController`'s nearest-node lookups). Tests use
it to prove Forage workers do not query WRM per entity per frame.

### Harvestable Version

```cpp
getHarvestableVersion();          // monotonic, never reset
notifyHarvestableStateChanged();  // bump only; WRM stores no availability state
```

`m_harvestableVersion` is an atomic counter bumped by `registerHarvestable`,
`unregisterHarvestable`, `setActiveWorld`, `clearSpatialDataForWorld`,
`removeWorld`, `prepareForStateTransition`, `clean`, and
`notifyHarvestableStateChanged` (called by `HarvestCommit` after the EDM
depletion write, and by `HarvestRespawn` after a restore). `update` forwards
to `HarvestRespawn::tick` and stores no timer, depleted index, scarce cell,
season, or scale. WRM `update` is a no-op when this manager is not
initialized.

`HarvestRespawn` owns the depleted list, the respawn countdown, and a
4-slot season refill-rate table indexed by `Season` (`Spring=0` …
`Winter=3`): Spring `1`, Summer `2`, Fall `1`, Winter `0.5`. Winter is a
table row. The scale is a rate multiplier: a value above `1` refills
sooner. A missing or invalid scale (out-of-range season, non-finite slot,
or slot `<= 0`) is `1`. `HarvestRespawn::seasonRespawnScale(Season)` is
the table lookup. `HarvestRespawn::seasonRespawnScale()` reads live
`GameTimeManager::getSeason()` on the main thread. Slice 65 crop growth
reads this same owner. Crop plot refill stays outside `HarvestRespawn`.

`HarvestRespawn::tick` returns on `deltaTime <= 0` or
`EventManager::isGloballyPaused()`. Otherwise it reads the live season
scale once and subtracts `deltaTime * scale` from EDM `currentRespawn`.
Remaining time stays unscaled EDM seconds. Depletion still seeds
`currentRespawn` from the node's unscaled `respawnTime`. A season change
this frame is visible to the next respawn tick, because
`WorldResourceManager::update` still runs before `GamePlayState` advances
the clock. Workers still read the AI published season. `HarvestRespawn`
reads `GameTimeManager::getSeason()`.

`HarvestRespawn` keeps the edge-triggered scarce-cell record. After a
restore, a scarce cell whose live
`countAvailableHarvestablesInRadius` is at least
`HarvestCommit::SCARCITY_THRESHOLD` is dropped. Scaled refill uses that
same live-reserve recount.
`HarvestRespawn::copyScarceAreas` copies that record on the main thread.
`HarvestRespawn::copyDepletedSaveRecords` copies depleted harvestable
keys `(tileX, tileY, harvestType, resourceId)` and remaining respawn
times. Handles are not saved. There is no save field for the season
scale. `HarvestRespawn::restoreWorldHarvest`
runs on the main thread. An empty or mismatched `worldId` writes
nothing. A matching restore rematches live WRM indices by that key,
writes EDM depletion, snapshots the live obstacle with `trackDepleted`
before the tile clear, overwrites remaining respawn time from the saved
seconds, clears a depleted obstacle tile through
`WorldManager::handleHarvestResource`,
refills scarce cells, and bumps the harvestable version through
`notifyHarvestableStateChanged`. `GamePlayState::enter` restores harvest
remaining time before the session clock. Restore writes the saved
remaining seconds. Restore skips `HarvestCommit::commit`. WRM still
stores no availability.
`HarvestRespawn::clear` runs from WRM `clean` and `prepareForStateTransition`.
The scale table is process-lifetime authored data.
`AIManager` reads the version before copying indices and rebuilds its
worker harvestable snapshot only when it changes.

### Query-only Resource Totals

```cpp
queryInventoryTotal(worldId, handle);
queryHarvestableTotal(worldId, handle);
queryWorldTotal(worldId, handle);
hasResource(worldId, handle, minimumQuantity);
getWorldResources(worldId);
```

## Active World Model

The active world is set explicitly by state/world code, typically through `WorldManager::loadNewWorld()`. Spatial queries without an explicit world parameter operate against `m_activeWorld`.

That means:

- dropped-item pickup
- harvestable proximity lookup
- container proximity lookup

depend on correct active-world setup.

## Relationship to EDM

WRM should be described as a fast lookup/indexing layer:

- EDM owns inventory content
- EDM owns harvestable depletion/yield data
- EDM creates dropped items and static entities
- WRM provides world grouping and spatial acceleration

## State Transition Notes

AI-heavy `exit()` unloads the world **before** WRM `prepareForStateTransition()` (GamePlay: destroy NPCs → AI/projectile/BSM/World prepare → `unloadWorld()` → then WRM prepare). WRM is an index; it is not cleared “before world teardown.” See `AGENTS.md` and `GamePlayState::exit()`.
