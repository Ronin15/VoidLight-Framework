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
- `handleInput()` pops the state on `MenuCancel` or `Command::Pause`. An
  open save-failed, load-confirm, or main-menu confirm dialog is modal:
  cancel closes that dialog and does not resume
- `exit()` calls `GameEngine::setGlobalPause(false)` and removes only
  PauseState-owned UI components

`exit()` does not call `UIManager::prepareForStateTransition()` because gameplay
UI is preserved underneath the pause overlay.

## Transitions

- Resume: `mp_stateManager->popState()`
- Save: `GamePlayState::saveCurrentSlot()` writes slot
  `SaveGameManager::kCurrentPlaySlot` (1) and stays paused. Success stays
  silent. On false, Pause hides the pause buttons and shows
  `pause_save_failed_panel` with title `Save Failed`, text
  `The slot could not be written.`, and OK `pause_save_failed_ok_btn`. OK
  closes the dialog and restores the pause buttons. Load enable still follows
  `slotExists`
- Load: confirm, then `GamePlayState::requestSavedLoad()` and
  `changeStateClearingStack(GAME_PLAY)`. Load is disabled when slot 1 is empty
- Main Menu: confirm text is `Progress since the last save will be lost.`,
  then `mp_stateManager->changeStateClearingStack(GameStateId::MAIN_MENU)`

## Related Docs

- [GamePlayState](GamePlayState.md)
- [MenuNavigation](../utils/MenuNavigation.md)
- [UIManager Guide](../ui/UIManager_Guide.md)
