/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef HUD_CONTROLLER_HPP
#define HUD_CONTROLLER_HPP

/**
 * @file HudController.hpp
 * @brief State-scoped owner of the gameplay action HUD
 *
 * HudController owns the action HUD subtree: player HP/SP bars, combat target
 * frame, optional hotbar, harvest progress, and the gameplay minimap with a
 * 256-mark pool. It creates those widgets via UIManager primitives, updates
 * them with dirty-flag setValue/setText/visibility, and exposes setVisible()
 * for pause/resume of its subtree. Pause hides the minimap through that same
 * call.
 *
 * Session chrome (event_log, time_label, fps) stays on GamePlayState.
 * Inventory and trade stay on their controllers. UIManager is the widget service.
 *
 * initializeActionHUD() is required for vitals/target/harvest widgets.
 * initializeHotbarUI() remains optional. initializeMinimap() is separate and
 * idempotent. There is no destroyActionHUD(); UIManager state-transition
 * cleanup removes widgets.
 *
 * Ownership: ControllerRegistry owns the controller instance.
 */

#include "controllers/ControllerBase.hpp"
#include "controllers/IUpdatable.hpp"
#include "entities/EntityHandle.hpp"
#include "utils/ResourceHandle.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class Player;

class HudController : public ControllerBase, public IUpdatable {
public:
    static constexpr float TARGET_DISPLAY_DURATION{3.0f};

    explicit HudController(const std::shared_ptr<Player>& player);

    ~HudController() override = default;

    HudController(HudController&&) noexcept = default;
    HudController& operator=(HudController&&) noexcept = default;

    void subscribe() override;
    [[nodiscard]] std::string_view getName() const override { return "HudController"; }
    void update(float deltaTime) override;

    void initializeActionHUD();
    void initializeMinimap();
    void setVisible(bool visible);
    void setHarvestProgress(bool active, float progress01);

    void initializeHotbarUI();
    void handleHotbarInput();
    void setHotbarSelectedIndex(size_t i);
    bool activateSelectedHotbarItem();
    [[nodiscard]] size_t getHotbarSelectedIndex() const { return m_hotbarSelectedIndex; }

    bool assignHotbarItem(size_t slotIndex, VoidLight::ResourceHandle handle);
    bool moveHotbarItem(size_t sourceSlot, size_t targetSlot);
    void clearHotbarItem(size_t slotIndex);
    [[nodiscard]] VoidLight::ResourceHandle getHotbarItem(size_t slotIndex) const;
    void refreshHotbarUI();

    static constexpr size_t HOTBAR_SLOT_COUNT = 9;
    static constexpr std::string_view HOTBAR_PANEL_ID = "hotbar_panel";
    static std::string hotbarSlotId(size_t i);

    static constexpr std::string_view HEALTH_LABEL_ID = "hud_health_label";
    static constexpr std::string_view HEALTH_BAR_ID = "hud_health_bar";
    static constexpr std::string_view STAMINA_LABEL_ID = "hud_stamina_label";
    static constexpr std::string_view STAMINA_BAR_ID = "hud_stamina_bar";
    static constexpr std::string_view TARGET_NAME_ID = "hud_target_name";
    static constexpr std::string_view TARGET_HP_LABEL_ID = "hud_target_hp_label";
    static constexpr std::string_view TARGET_HEALTH_BAR_ID = "hud_target_health";
    static constexpr std::string_view HARVEST_LABEL_ID = "hud_harvest_label";
    static constexpr std::string_view HARVEST_BAR_ID = "hud_harvest_bar";

    static constexpr std::string_view MINIMAP_PANEL_ID = "hud_minimap_panel";
    static constexpr std::string_view MINIMAP_PLAYER_ID = "hud_minimap_player";
    static constexpr int MINIMAP_CELL_COUNT = 81;
    static constexpr int MINIMAP_DOT_COUNT = 16;
    static constexpr int MINIMAP_MARK_COUNT = 256;
    static std::string_view minimapCellId(int index);
    static std::string_view minimapDotId(int index);
    static std::string_view minimapMarkId(int index);

private:
    [[nodiscard]] bool hasActiveTarget() const;
    void onCombatEvent(const EventData& data);
    void onResourceChange(const EventData& data);
    void clearTarget();
    void applyActionHUDWidgets();
    void applyPlayerVitalsWidgets();
    void applyTargetWidgets();
    void applyHarvestWidgets();
    void applyMinimap();
    void syncMinimapDiscovery(bool chunkChanged, bool tileChanged);
    void applyMinimapCells(int originX, int originY);
    void applyMinimapDots(int originX, int originY, int playerChunkX, int playerChunkY);
    void applyMinimapMarks(int originX, int originY, int tileX, int tileY);
    void applyMinimapMarker(int originX, int originY, int tileX, int tileY);
    void setHotbarVisible(bool visible);
    void applyHotbarSelectionStyling();
    bool activateHotbarItem(VoidLight::ResourceHandle handle);
    static std::string hotbarKeyLabelId(size_t i);
    static std::string hotbarIconId(size_t i);
    static std::string hotbarCountId(size_t i);

    std::weak_ptr<Player> mp_player;
    EntityHandle m_playerHandle{};
    EntityHandle m_targetedHandle{};
    EntityHandle m_lastLabeledHandle{};
    float m_targetDisplayTimer{0.0f};
    float m_cachedTargetHealth{0.0f};
    std::string m_targetLabel{"Target"};

    size_t m_hotbarSelectedIndex{0};
    std::array<VoidLight::ResourceHandle, HOTBAR_SLOT_COUNT> m_hotbarItems{};
    // Set strictly in lockstep with UIManager hotbar component existence; gates pollHotbarInput and visibility ops.
    bool m_hotbarUICreated{false};

    bool m_actionHUDCreated{false};
    bool m_hudVisible{true};
    float m_lastHealthPct{-1.0f};
    float m_lastStaminaPct{-1.0f};
    bool m_lastTargetVisible{false};
    float m_lastTargetHealthPct{-1.0f};
    std::string m_lastTargetLabel{};
    bool m_harvestActive{false};
    float m_harvestProgress{0.0f};
    bool m_lastHarvestVisible{false};
    float m_lastHarvestProgress{-1.0f};

    struct MinimapSettlementCache {
        uint32_t id{0};
        int centerTileX{0};
        int centerTileY{0};
        uint8_t faction{0};
    };

    struct MinimapDotCache {
        int8_t colorKey{-1};
        int8_t visible{-1};
        int chunkX{0};
        int chunkY{0};
        int originX{0};
        int originY{0};
    };

    struct MinimapMarkCache {
        int8_t visible{0};
        int tileX{0};
        int tileY{0};
        int originX{0};
        int originY{0};
    };

    bool m_minimapCreated{false};
    bool m_minimapForceApply{false};
    bool m_haveMinimapSample{false};
    bool m_discoveryReady{false};
    int m_lastMinimapTileX{0};
    int m_lastMinimapTileY{0};
    int m_lastPlayerChunkX{0};
    int m_lastPlayerChunkY{0};
    int m_markerOffsetX{0};
    int m_markerOffsetY{0};
    bool m_markerPlaced{false};
    uint64_t m_cachedWorldVersion{0};
    std::string m_minimapWorldId;
    int m_discoveryChunksX{0};
    int m_discoveryChunksY{0};
    std::vector<uint8_t> m_discoveryBytes;
    std::vector<MinimapSettlementCache> m_minimapSettlements;
    std::array<int8_t, MINIMAP_CELL_COUNT> m_cellVisible{};
    std::array<int8_t, MINIMAP_CELL_COUNT> m_cellExplored{};
    std::array<MinimapDotCache, MINIMAP_DOT_COUNT> m_dotSlots{};
    std::array<MinimapMarkCache, MINIMAP_MARK_COUNT> m_markSlots{};
};

#endif // HUD_CONTROLLER_HPP
