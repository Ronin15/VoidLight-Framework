# Architecture

**Code:** `README.md`, `docs/core/GameEngine.md`, `docs/events/EventManager.md`, `docs/managers/EntityDataManager.md`, `docs/managers/WorldResourceManager.md`, `docs/core/TimestepManager.md`, `docs/gpu/GPURendering.md`

## Overview

The engine is layered as:

- Core
- Managers
- GameStates
- Entities / Controllers

**Code dependency direction:** `Core → Managers → GameStates → Entities/Controllers` (higher layers may include lower layers; managers must not depend on states).

### Managers serve the states

Runtime ownership is the reverse of “managers run the game”:

| Role | Owns | Does not own |
|------|------|----------------|
| **GameStates** | Screen lifecycle (`enter` / `exit` / pause / resume), which managers to use and when, which domain controllers that screen needs, event tokens, what UI that screen shows | Permanent manager infrastructure, frame present, worker pools |
| **Domain managers** (AI, World, UI, Collision, …) | Systems, data, and APIs states call (`prepareForStateTransition()`, load, query, update) | Screen flow, which state is active, menu/gameplay policy |
| **GameStateManager** | Active state **stack** and transition order | Gameplay rules; it is **state-machine infrastructure** (lives under `managers/` for history, but is not a domain manager) |
| **GameEngine** | Frame loop, init/shutdown, driving the state machine | Per-screen content |

**Rule of thumb:** states *drive*; managers *serve*. Domain managers never advance the state graph or invent screen policy. States (or `GameStateManager` on their behalf for stack transitions) call manager services.

Feature paths are in `AGENTS.md`. Game state is the persistent play runtime in EDM. `GameStates` own screen lifecycle. NPC decision policy lives in one AI module.

### Controllers are domains

A controller is a named gameplay domain. It owns that domain's logic and the named items registered to that domain. `ControllerRegistry` is the state's list of those domains. A state adds the controllers it needs in `enter()` and clears them in `exit()`.

Live domains already work this way: `HarvestController`, `CombatController`, `InventoryController`, `RestockController`, `SocialController`, `HudController`, `WeatherController`, and `DayNightController`. `GamePlayState::enter()` picks that set with `m_controllers.add<T>()`.

A new domain gets a named controller: crafting, farming, harvesting, fishing, building, survival, quests, and the same for later domains. A new crop, recipe, catch, building, quest, or other named item is a row on that domain's registry. Hundreds of named items stay findable because each name belongs to one domain.

Controllers do not own global data. That data lives in EDM. Managers stay engine services. NPC decision policy stays in AI. A controller reads and writes those EDM facts through the domain logic. Managers do not depend on controllers.

Current branch contracts:

- `EventManager` is the central event hub with main-thread deferred draining, built-in combat processing, and sequence-preserved ordering across combat and non-combat queues
- AI is EDM-backed and executed through `BehaviorExecutors` + `AICommandBus`
- `WorldResourceManager` is a registry/spatial index over EDM, not a quantity store
- GPU rendering uses explicit swapchain acquisition
- `TimestepManager` accepts real display refresh data for cadence snapping
- `GameOverState` is part of the state graph

## Update Flow

Typical frame shape:

1. `GameEngine` starts the frame
2. input and deferred events are processed
3. active GameState updates UI/controllers/state logic (states use manager services as needed)
4. managers such as AI, collision, particles, and background simulation run (engine-ordered services for the active play context)
5. render path draws scene/UI
6. present completes the frame

### Sequential manager slots

Managers update one after another on the main thread. A manager that fans
work out to `ThreadSystem` (sized by `WorkerBudget`) joins those batches
before its `update()` or event handler returns, so the next slot never runs
beside another manager's workers. Detached work that outlives its slot is
limited to:

- `PathfinderManager::requestPathToEDM()` path tasks. Each reads the grid
  snapshot it captured; results are committed on the main thread by
  `commitCompletedPaths()` (called from `AIManager::update()` and
  `PathfinderManager::update()`).
- The `LoadingState` load task and the load-time pathfinding grid rebuild
  (`StaticCollidersReady` → `PathfinderManager::rebuildGrid()`), both inside
  LoadingState's global-pause window; Loading waits on `isGridReady()`.
- The `WorldManager` task that posts the deferred `WorldLoaded` event after a
  load.
- `GameEngine::init()` manager initialization tasks.

## Rendering Path

```text
beginFrame
gsm.recordGPUVertices()   // scene from highest hasGPUScene(); UI from top
beginScenePass            // internally acquires the swapchain texture on first use
gsm.renderGPUScene()      // highest hasGPUScene() state; overlay uses alpha 1
beginSwapchainPass
renderComposite           // scene texture -> swapchain, zoom applied here
gsm.renderGPUUI()         // top state
endFrame                  // called from GameEngine::present(), separate from render()
```

`GameStateManager` records/renders the scene from the highest stacked state with `hasGPUScene()` (GamePlay under Pause/Settings) and UI from the top state. Overlay scene uses interpolation alpha 1 so the frozen world is re-recorded, not a `LOADOP_LOAD`. Frame lifetime, swapchain acquisition, compositing, and presentation remain engine/GPURenderer-owned. The scene pass still `LOADOP_CLEAR`s.

## GameState Flow

Key states include:

- `LogoState`
- `MainMenuState`
- `SettingsMenuState`
- `LoadingState`
- `GamePlayState`
- `PauseState`
- `AIDemoState` (load test)
- `EventDemoState` (power bench)
- `GameOverState`

Important transitions:

- `MainMenuState -> LoadingState -> GamePlayState`
- `GamePlayState -> GameOverState`
- Only `GamePlayState` sets a `GameOverState` return state; AIDemo/EventDemo do not route to `GameOverState`

## State Transitions (UI + lifecycle)

The transition model is **standard exit-then-enter**. Full-screen UI is cleared in the transition and rebuilt in `enter()`.

```text
Full-screen replace (changeState when stack empties, or changeStateClearingStack):
  exit(old state(s))
  → UIManager::prepareForStateTransition()   // state machine uses UI service once
  → enter(new state)                           // rebuild that screen's UI

Overlay (pushState / popState):
  pause(under) → enter(overlay)                // no full UI clear
  exit(overlay) → resume(under)                // overlay removes only its widgets
```

`GameStateManager` policy:

1. `exit()` the leaving state(s) — state tears down world/AI/controllers and calls manager services; overlay states remove only their own widgets
2. If the stack is empty after those exits (**full-screen replace**), clear global UI once via `UIManager::prepareForStateTransition()` (UI manager **serves** the transition; it does not choose the next state)
3. `enter()` the destination — rebuild UI for full-screen owners; overlay states only add their widgets
4. If `enter()` fails, restore the previous state(s) when possible

Stacked replace without emptying the stack (e.g. Pause → Settings while GamePlay remains underneath) does **not** full-clear UI so the underlying HUD stays registered.

Full-screen `enter()` may still defensively wipe-first; that is optional belt-and-suspenders, not a second ownership model.

## State Teardown

AI/world-heavy states follow this pattern in `exit()` (state drives; managers serve):

1. destroy state-owned NPCs and unregister state-owned handlers
2. call `prepareForStateTransition()` on active managers in dependency order (AI, Projectile, BSM, World, WRM, Event, Collision, Pathfinder, EDM, WorkerBudget, Particle)
3. unload the world with an explicit `WorldManager::unloadWorld()` after World `prepareForStateTransition()` — not inside it — so harvestable/NPC destroy still has EDM and WRM available
4. clear controllers / cameras / player handles (full-screen UI is cleared by `GameStateManager` after `exit()`, using `UIManager` as a service)
5. reset remaining cached state (init flags, etc.)

This matters because deferred events, AI command commits, and WRM spatial indices all participate in runtime state now. Order: world/entity teardown in `exit()` → transition UI clear (if full-screen) → destination `enter()` — see `GamePlayState::exit()`.

## Related Docs

- [GameEngine](core/GameEngine.md)
- [GameStateManager](managers/GameStateManager.md)
- [GameStates overview](gameStates/README.md)
- [EventManager](events/EventManager.md)
- [EntityDataManager](managers/EntityDataManager.md)
- [WorldResourceManager](managers/WorldResourceManager.md)
- [TimestepManager](core/TimestepManager.md)
