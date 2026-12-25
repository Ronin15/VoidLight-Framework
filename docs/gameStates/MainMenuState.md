# MainMenuState

**Code:** `include/gameStates/MainMenuState.hpp`, `src/gameStates/MainMenuState.cpp`

## Overview

`MainMenuState` is the top-level menu state. It pauses gameplay managers through
`GameEngine::setGlobalPause(true)`, creates the main menu UI, and routes button
callbacks to typed `GameStateId` transitions.

Buttons: Start Game, Load Game, AI Demo (load test), Event Demo (power bench),
Settings, Exit. Start Game calls `GamePlayState::requestNewGame()` then
`changeState(GAME_PLAY)`. Load Game calls `GamePlayState::requestSavedLoad()`
then `changeState(GAME_PLAY)`. Load Game is disabled when slot
`SaveGameManager::kCurrentPlaySlot` (1) is empty. Debug-build shortcuts
(`VOIDLIGHT_DEBUG_ONLY`) `A` / `E` / `S` jump to AI Demo / Event Demo /
Settings.

## UI and Input

- menu buttons are centered with `UIManager` positioning helpers
- keyboard/controller focus uses `MenuNavigation`
- mouse hover remains separate from keyboard/controller selection
- the quit action opens a modal dialog instead of stopping the engine directly
- the modal dialog uses a parent panel with linked child components and overlay
  occlusion

## Lifecycle

- `enter()` resets menu navigation, waits briefly for fonts, creates UI, and
  wires callbacks
- `update()` runs `UIManager::update(...)` and applies menu focus
- `handleInput()` routes menu commands through `MenuNavigation`
- `exit()` only `clearKeyboardSelection()`. Full-screen UI clear is owned by `GameStateManager` after `exit()`. Do not unpause here; destination `enter()` owns pause.

## GPU Rendering

The state owns a GPU scene (diorama + particles) and UI:

```cpp
recordGPUSceneVertices(...);  // identity composite, diorama, particles
recordGPUUIVertices(...);     // UIManager
renderGPUScene(...);
renderGPUUI(...);
```

`recordGPUSceneVertices` sets composite zoom to 1 and sub-pixel offset to 0 so
leftover GamePlay camera zoom does not crop the menu background. Diorama layout
uses the scene-texture pixel size, not a possibly-stale `GameEngine` window size.

## Related Docs

- [GamePlayState](GamePlayState.md)
- [MenuNavigation](../utils/MenuNavigation.md)
- [UIManager Guide](../ui/UIManager_Guide.md)
- [GameStateManager](../managers/GameStateManager.md)
