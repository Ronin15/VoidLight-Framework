/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
*/

#ifndef PAUSE_STATE_HPP
#define PAUSE_STATE_HPP

#include "gameStates/GameState.hpp"

#include <array>
#include <cstddef>
#include <string_view>

class PauseState : public GameState {
public:
    bool enter() override;
    void update(float deltaTime) override;
    void handleInput() override;
    bool exit() override;
    GameStateId getStateId() const override { return GameStateId::PAUSE; }

    void recordGPUUIVertices(VoidLight::GPURenderer& gpuRenderer) override;
    void renderGPUUI(VoidLight::GPURenderer& gpuRenderer,
        SDL_GPURenderPass* swapchainPass) override;

private:
    static constexpr std::array<std::string_view, 5> kNavOrder{
        "pause_resume_btn",
        "pause_save_btn",
        "pause_load_btn",
        "pause_settings_btn",
        "pause_mainmenu_btn",
    };

    // Return-to-main-menu confirm dialog navigation — Cancel first so it is
    // the default focus (mirrors MainMenuState's quit-confirm dialog).
    static constexpr std::array<std::string_view, 2> kConfirmNavOrder{
        "pause_confirm_cancel_btn",
        "pause_confirm_yes_btn",
    };

    static constexpr std::array<std::string_view, 2> kLoadConfirmNavOrder{
        "pause_load_confirm_cancel_btn",
        "pause_load_confirm_yes_btn",
    };

    static constexpr std::array<std::string_view, 1> kSaveFailedNavOrder{
        "pause_save_failed_ok_btn",
    };

    size_t m_selectedIndex{0};
    bool m_confirmDialogOpen{false};
    bool m_loadConfirmDialogOpen{false};
    bool m_saveFailedDialogOpen{false};

    void openMainMenuConfirm();
    void closeMainMenuConfirm();
    void openLoadConfirm();
    void closeLoadConfirm();
    void openSaveFailedDialog();
    void closeSaveFailedDialog();
    void setPauseButtonsVisible(bool visible);
};

#endif // PAUSE_STATE_HPP
