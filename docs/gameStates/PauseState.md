# PauseState

**Code:** `include/gameStates/PauseState.hpp`, `src/gameStates/PauseState.cpp`

## Overview

`PauseState` is a stack-pushed overlay state above gameplay. It globally pauses
gameplay managers, displays a dimmed overlay and menu buttons, and resumes,
saves, loads, or returns to the main menu through typed `GameStateId` calls.
Save and Load invoke `GamePlayState`. They do not copy restore rules.

Resume is the same `GamePlayState` instance: `pushState(PAUSE)` pauses GamePlay
and enters Pause; `popState()` exits Pause and resumes that GamePlay (world
intact). The picture is a re-recorded frozen world (`hasGPUScene()` underlayer
at interpolation alpha 1) plus Pause UI on top — not a dropped scene clear to
HammerGray.

## Lifecycle

- `enter()` calls `GameEngine::setGlobalPause(true)`, creates overlay/title/buttons,
  and initializes `MenuNavigation`
- `update()` runs `UIManager::update(...)` and applies the current selection
- `handleInput()` pops the state on `MenuCancel` or `Command::Pause`
- `exit()` calls `GameEngine::setGlobalPause(false)` and removes only
  PauseState-owned UI components

`exit()` does not call `UIManager::prepareForStateTransition()` because gameplay
UI is preserved underneath the pause overlay.

## Transitions

- Resume: `mp_stateManager->popState()`
- Save: `GamePlayState::saveCurrentSlot()` writes slot
  `SaveGameManager::kCurrentPlaySlot` (1) and stays paused
- Load: confirm, then `GamePlayState::requestSavedLoad()` and
  `changeStateClearingStack(GAME_PLAY)`. Load is disabled when slot 1 is empty
- Main Menu: confirm text is `Progress since the last save will be lost.`,
  then `mp_stateManager->changeStateClearingStack(GameStateId::MAIN_MENU)`

## Related Docs

- [GamePlayState](GamePlayState.md)
- [MenuNavigation](../utils/MenuNavigation.md)
- [UIManager Guide](../ui/UIManager_Guide.md)
