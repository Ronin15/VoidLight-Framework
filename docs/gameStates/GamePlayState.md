# GamePlayState

**Code:** `include/gameStates/GamePlayState.hpp`, `src/gameStates/GamePlayState.cpp`

## Overview

`GamePlayState` owns the main gameplay screen. It coordinates world loading,
player setup, camera ownership, state-scoped controllers, gameplay UI, event
tokens, GPU scene recording, pause/game-over transitions, and transition-safe
manager cleanup. It is the only production caller that fills save blobs, reads
slot `SaveGameManager::kCurrentPlaySlot` (1), and invokes restore owners.
Pause and Main Menu invoke this state. `SaveGameManager` still returns blobs
and does not apply them.

## Enter Flow

When no world is loaded, `enter()` sets a deferred loading intent and returns.
`update()` configures `LoadingState` with `GameStateId::GAME_PLAY` and performs
the transition. A saved load reads slot 1 on the main thread with a stack
`Player`, copies prefix place and state, then `Player::clean()`. A non-empty
world `worldId` configures `SavedWorld`. An empty world tail configures
`OlderSlot` with the 200×200 time-seed config and `populate = false`. A new
game keeps the 200×200 time-seed config and `NewWorld`.

A failed slot read calls `requestNewGame()`, clears `m_worldLoaded`, and
returns to Main Menu from `update()`. A saved generate that hands off with no
world sets `m_needsMainMenu` in `enter()` and `update()` then
`changeState(MAIN_MENU)`. The next Start Game generates.

When the world is ready, `enter()`:

- resets the breeding cadence accumulator and caches the live `worldId`
  on `m_breedingWorldId` (`src/gameStates/GamePlayState.cpp:102-105`)
- resumes global managers
- on a saved load, restores discovery, harvest, tracked actors, tracked
  health, tracked inventories, and herds, then
  `populateWorldEntities(handles, matching)` where matching is true only
  when the world blob `worldId` equals the live `worldId`.
  `restoreDiscovery` runs on every saved load. A matching discovery
  `worldId` that fails restore returns to Main Menu
- restores the session clock and AI weather when the session `worldId`
  matches. Then, if restored handles exist, calls
  `Behaviors::restoreSeasonHerdHome` with `GameTimeManager::getSeason()` for
  each restored handle. A matching session restores the clock first, so that
  season is the restored clock. An absent or mismatched session tail keeps
  the live in-process clock, and un-offset uses that live season
  ([SeasonHerd](../ai/SeasonHerd.md)). Stance restores when its `worldId`
  matches
- creates and initializes the player one tile east of the first settlement
  center (screen center if the world has no settlements)
- on a saved load, restores the player pack, place, and state after
  `initializeInventory`
- spawns the starter gear chest near the player
- caches the player handle in `AIManager`
- on a saved load, restores player health and faction standing, then
  `VoidLight::restoreTrackedMemories`
- initializes the camera and `GPUSceneRecorder`
- registers controllers through `ControllerRegistry`, including
  `RestockController` immediately before `SocialController`, then enables
  EDM restock recording (`src/gameStates/GamePlayState.cpp:214-217`)
- creates event log, time label, and FPS label (session chrome)
- initializes inventory UI, then `HudController::initializeActionHUD()` and `initializeHotbarUI()`
- subscribes controllers, then `registerEventHandlers()`
- on a saved load whose session `worldId` matches, writes the
  `WeatherController` view, re-emits Weather, and dirties the status bar
- a new game world arrives inhabited from `WorldManager::loadNewWorld`
  (settlement NPCs, sparse wilderness Warriors with faction 1 and Chase home
  role, and capped wildlife). A saved load generates with populate off and
  populates in this `enter()`. `GamePlayState` does not call `createMonster`
  or `createAnimal`. Debug `R` spawns a faction-1 Warrior via `spawnNpc` and
  drops player standing with faction 1 to the minimum via
  `AIManager::adjustPlayerStanding` (the stance table is untouched; not in
  the populate registry)
- state-owned transient handlers:
  - `Time` and `Weather`: time label, weather particles, and event log
  - `Harvest`: calls `WorldManager::handleHarvestResource()` to clear the
    depleted node's tile obstacle
  - `StanceChanged`: logs only events with `isTowardPlayer()` (an NPC
    faction's relation toward the player changed), prefixed with the
    settlement id when the incident had one; NPC-faction ↔ NPC-faction stance
    changes are not logged
  - `Scarcity`: player-relevance filter — the event is unfiltered at emission,
    so the handler logs it only when the player was the harvester or the
    depletion center is within the event's scarcity radius of the player

Pause/resume toggles session chrome (`event_log`, `time_label`, `fps`) directly
and the action HUD through `HudController::setVisible()`. The state does not
enumerate `hud_*` widget ids. Each update feeds `HarvestController` progress
into `HudController::setHarvestProgress()`.

## Update cadence

`GamePlayState::update` advances `GameTimeManager` first
(`src/gameStates/GamePlayState.cpp:423`). After the player update it calls
`m_controllers.updateAll` (`:439`). `RestockController` drains EDM restock
records on that seat, then `SocialController` refreshes an open merchant
list ([RestockController](../controllers/RestockController.md)). After UI,
when WorldManager is initialized, a world is active, the cached breeding
`worldId` is non-empty, and that world is populated, it accumulates
unscaled `deltaTime`. Every `1.0` of that accumulator it subtracts `1.0`
and calls `VoidLight::tickBreeding` with the cached id (`:499-506`). The
play frame does not call `getCurrentWorldId()`. Pause stacks `PauseState`,
and `GameStateManager::update` runs only the top state, so the accumulator
does not advance while paused. `pause()` and `resume()` leave the cache
and accumulator alone. `exit()` clears both (`:561-562`). Birth stays on
this main-thread seat. It does not run in the AI worker batch or the BSM
coarse batch. Play `update` runs before `AIManager::update` and
`BackgroundSimulationManager::update`, so a harvest queued this frame
drains on the next play update.

## Controller Ownership

`GamePlayState` registers:

- `WeatherController`
- `DayNightController`
- `CombatController`
- `HudController`
- `InventoryController`
- `HarvestController`
- `ResourceRenderController`
- `RestockController`
- `SocialController`

`NPCRenderController` and `ProjectileRenderController` are direct state
members (render helpers), not registry entries.

The state stores controllers in `ControllerRegistry`. Both exit paths
disable EDM restock recording and `clearRestockPending` (`:646-647`,
`:726-727`), then call `m_controllers.clear()` so re-entry creates fresh
instances with valid player/UI references.

## Input Routing

- trade UI is modal through `SocialController::handleTradeInput(...)`
- `Pause` pushes `PauseState`
- Pause Save calls `saveCurrentSlot()`. Pause Load and Main Menu Load call
  `requestSavedLoad()`. Start Game calls `requestNewGame()`
- `OpenInventory` delegates to `InventoryController`
- hotbar input delegates to `HudController`
- attack delegates to `CombatController`
- `Interact` prioritizes merchant trade, then nearby container open, pickup, and
  harvesting
- zoom commands call `Camera::zoomIn()` / `zoomOut()`

## Cleanup

Full exit and loading transitions both clear the breeding cadence
accumulator and cached world id, then unregister state-owned handlers before
manager transition cleanup. AI-heavy cleanup follows the project manager order:

1. AI
2. Projectile
3. Background simulation
4. World
5. World resources
6. Event
7. Collision
8. Pathfinder
9. EDM
10. WorkerBudget
11. Particle

World unload happens before WRM/EventManager transition cleanup so persistent
world-unload handlers and reverse lookups remain available.

Full exit clears `m_worldLoaded`. Pause Load calls
`changeStateClearingStack(GAME_PLAY)`, which takes full `GamePlayState::exit()`
and clears `m_worldLoaded`. `m_savedLoadRequested` survives because full exit
never clears it. The loading-transition exit is the later Play → Loading hop,
after the slot is already read. A loading transition keeps `m_worldLoaded` so
the world-ready `enter()` does not loop back into Loading.

## Related Docs

- [LoadingState](LoadingState.md)
- [PauseState](PauseState.md)
- [MainMenuState](MainMenuState.md)
- [ControllerRegistry](../controllers/ControllerRegistry.md)
- [InventoryController](../controllers/InventoryController.md)
- [HudController](../controllers/HudController.md)
- [RestockController](../controllers/RestockController.md)
- [SocialController](../controllers/SocialController.md)
- [GPU Rendering](../gpu/GPURendering.md)
- [Breeding](../ai/Breeding.md)
- [World Population](../world/WorldPopulation.md)
