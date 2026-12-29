/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "controllers/ui/HudController.hpp"
#include "ai/FactionStance.hpp"
#include "entities/Player.hpp"
#include "entities/Resource.hpp"
#include "entities/resources/EquipmentResources.hpp"
#include "events/EntityEvents.hpp"
#include "events/ResourceChangeEvent.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/InputManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/UIConstants.hpp"
#include "managers/UIManager.hpp"
#include "managers/WorldManager.hpp"
#include "world/WorldData.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <utility>

namespace {

constexpr int HOTBAR_SLOT_SIZE = 68;
constexpr int HOTBAR_SLOT_GAP = 6;
constexpr int HOTBAR_BOTTOM_OFFSET = 24;
constexpr int HOTBAR_KEY_LABEL_SIZE = 17;
constexpr int HOTBAR_ICON_INSET = 8;
constexpr int HOTBAR_ICON_SIZE = HOTBAR_SLOT_SIZE - (HOTBAR_ICON_INSET * 2);
constexpr int HOTBAR_COUNT_HEIGHT = 16;
constexpr int HOTBAR_COUNT_BOTTOM_OFFSET = HOTBAR_BOTTOM_OFFSET + 7;

constexpr int HOTBAR_TOTAL_WIDTH =
    static_cast<int>(HudController::HOTBAR_SLOT_COUNT) * HOTBAR_SLOT_SIZE +
    (static_cast<int>(HudController::HOTBAR_SLOT_COUNT) - 1) * HOTBAR_SLOT_GAP;

const std::string kHealthLabelId{HudController::HEALTH_LABEL_ID};
const std::string kHealthBarId{HudController::HEALTH_BAR_ID};
const std::string kStaminaLabelId{HudController::STAMINA_LABEL_ID};
const std::string kStaminaBarId{HudController::STAMINA_BAR_ID};
const std::string kTargetNameId{HudController::TARGET_NAME_ID};
const std::string kTargetHpLabelId{HudController::TARGET_HP_LABEL_ID};
const std::string kTargetHealthBarId{HudController::TARGET_HEALTH_BAR_ID};
const std::string kHarvestLabelId{HudController::HARVEST_LABEL_ID};
const std::string kHarvestBarId{HudController::HARVEST_BAR_ID};

constexpr int kTargetNameToBarGap = 16;
constexpr int kTargetBlockTopPad = 10;
constexpr int kHarvestBlockTopPad = 10;

constexpr int kMinimapViewChunks = 9;
constexpr int kMinimapCellSize = 16;
constexpr int kMinimapPanelSize = 144;
constexpr int kMinimapRightMargin = 12;
constexpr int kMinimapTopMargin = UIConstants::STATUS_BAR_HEIGHT + 12;
constexpr int kDiscoveryChunkTiles = VoidLight::DISCOVERY_CHUNK_TILES;
constexpr int kMinimapMarkerSize = 4;
constexpr int kMinimapDotSize = 6;
constexpr int kMinimapMarkSize = 4;
constexpr int kMinimapMarkerPxPerTile = 2;
constexpr int kMinimapCenter = kMinimapViewChunks / 2;

constexpr SDL_Color kMinimapPanelBg{8, 10, 16, 220};
constexpr SDL_Color kMinimapPanelBorder{160, 160, 160, 255};
constexpr SDL_Color kMinimapUnexplored{18, 22, 32, 255};
constexpr SDL_Color kMinimapExplored{78, 120, 72, 255};
constexpr SDL_Color kMinimapPlayer{255, 255, 255, 255};
constexpr SDL_Color kMinimapMark{64, 196, 220, 255};
constexpr SDL_Color kMinimapNeutral{220, 200, 70, 255};
constexpr SDL_Color kMinimapAllied{70, 170, 90, 255};
constexpr SDL_Color kMinimapHostile{200, 60, 60, 255};

constexpr int8_t kDotAllied = 0;
constexpr int8_t kDotNeutral = 1;
constexpr int8_t kDotHostile = 2;

const std::string kMinimapPanelId{HudController::MINIMAP_PANEL_ID};
const std::string kMinimapPlayerId{HudController::MINIMAP_PLAYER_ID};

UIStyle minimapFlatStyle(SDL_Color fill, int borderWidth, SDL_Color border) {
    UIStyle style;
    style.backgroundColor = fill;
    style.borderColor = border;
    style.hoverColor = fill;
    style.highlightOnMouseHover = false;
    style.borderWidth = borderWidth;
    return style;
}

int floorDivChunk(int tile) {
    int quotient = tile / kDiscoveryChunkTiles;
    const int remainder = tile % kDiscoveryChunkTiles;
    if (remainder != 0 && tile < 0) {
        --quotient;
    }
    return quotient;
}

int localChunkTile(int tile, int chunk) {
    return tile - chunk * kDiscoveryChunkTiles;
}

int cellOffsetX(int col) {
    return kMinimapRightMargin + kMinimapPanelSize - (col + 1) * kMinimapCellSize;
}

int cellOffsetY(int row) {
    return kMinimapTopMargin + row * kMinimapCellSize;
}

bool discoveryBit(const std::vector<uint8_t>& bytes, int chunksX, int chunksY,
    int chunkX, int chunkY) {
    if (chunkX < 0 || chunkY < 0 || chunkX >= chunksX || chunkY >= chunksY) {
        return false;
    }
    const int index = chunkY * chunksX + chunkX;
    const size_t byteIndex = static_cast<size_t>(index / 8);
    if (byteIndex >= bytes.size()) {
        return false;
    }
    const uint8_t mask = static_cast<uint8_t>(1u << (index % 8));
    return (bytes[byteIndex] & mask) != 0;
}

void minimapWindowOrigin(int playerChunkX, int playerChunkY, int chunksX, int chunksY,
    int& originX, int& originY) {
    originX = playerChunkX - kMinimapCenter;
    originY = playerChunkY - kMinimapCenter;
    if (chunksX > kMinimapViewChunks) {
        originX = std::clamp(originX, 0, chunksX - kMinimapViewChunks);
    }
    if (chunksY > kMinimapViewChunks) {
        originY = std::clamp(originY, 0, chunksY - kMinimapViewChunks);
    }
}

struct MinimapDotChoice {
    int distSq{0};
    uint32_t id{0};
    int index{0};
};

bool minimapDotBefore(const MinimapDotChoice& lhs, const MinimapDotChoice& rhs) {
    if (lhs.distSq != rhs.distSq) {
        return lhs.distSq < rhs.distSq;
    }
    return lhs.id < rhs.id;
}

struct MinimapMarkChoice {
    int distSq{0};
    uint32_t id{0};
    int tileX{0};
    int tileY{0};
};

bool minimapMarkBefore(const MinimapMarkChoice& lhs, const MinimapMarkChoice& rhs) {
    if (lhs.distSq != rhs.distSq) {
        return lhs.distSq < rhs.distSq;
    }
    return lhs.id < rhs.id;
}

const std::array<std::string, HudController::MINIMAP_CELL_COUNT>& minimapCellIdStorage() {
    static const auto ids = [] {
        std::array<std::string, HudController::MINIMAP_CELL_COUNT> built{};
        for (int i = 0; i < HudController::MINIMAP_CELL_COUNT; ++i) {
            built[static_cast<size_t>(i)] = std::format("hud_minimap_cell_{:02d}", i);
        }
        return built;
    }();
    return ids;
}

const std::array<std::string, HudController::MINIMAP_DOT_COUNT>& minimapDotIdStorage() {
    static const auto ids = [] {
        std::array<std::string, HudController::MINIMAP_DOT_COUNT> built{};
        for (int i = 0; i < HudController::MINIMAP_DOT_COUNT; ++i) {
            built[static_cast<size_t>(i)] = std::format("hud_minimap_dot_{:02d}", i);
        }
        return built;
    }();
    return ids;
}

const std::array<std::string, HudController::MINIMAP_MARK_COUNT>& minimapMarkIdStorage() {
    static const auto ids = [] {
        std::array<std::string, HudController::MINIMAP_MARK_COUNT> built{};
        for (int i = 0; i < HudController::MINIMAP_MARK_COUNT; ++i) {
            built[static_cast<size_t>(i)] = std::format("hud_minimap_mark_{:03d}", i);
        }
        return built;
    }();
    return ids;
}

// BOTTOM_CENTERED positions x = (windowWidth - bounds.width)/2 + offsetX.
// For each slot we want bounds.x = (windowWidth - HOTBAR_TOTAL_WIDTH)/2 + i*(SLOT_SIZE + GAP),
// so offsetX = i*(SLOT_SIZE + GAP) - (HOTBAR_TOTAL_WIDTH - SLOT_SIZE)/2.
constexpr int slotCenterOffsetX(size_t i) {
    return static_cast<int>(i) * (HOTBAR_SLOT_SIZE + HOTBAR_SLOT_GAP) -
        (HOTBAR_TOTAL_WIDTH - HOTBAR_SLOT_SIZE) / 2;
}

int getHotbarDisplayQuantity(EntityDataManager& edm,
    const std::shared_ptr<Player>& player,
    uint32_t inventoryIndex,
    VoidLight::ResourceHandle handle) {
    int quantity = (inventoryIndex != INVALID_INVENTORY_INDEX)
        ? edm.getInventoryQuantity(inventoryIndex, handle)
        : 0;

    if (!player) {
        return quantity;
    }

    const size_t playerIndex = edm.getIndex(player->getHandle());
    if (playerIndex == SIZE_MAX) {
        return quantity;
    }

    const auto& charData = edm.getCharacterDataByIndex(playerIndex);
    quantity += static_cast<int>(std::count(charData.equippedItems.begin(),
        charData.equippedItems.end(),
        handle));

    return quantity;
}

} // namespace

HudController::HudController(const std::shared_ptr<Player>& player)
    : mp_player(player)
    , m_playerHandle(player ? player->getHandle() : EntityHandle{}) {
}

void HudController::subscribe() {
    if (checkAlreadySubscribed()) {
        return;
    }

    auto token = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::Combat,
        [this](const EventData& data) { onCombatEvent(data); });
    addHandlerToken(token);

    auto resourceToken = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::ResourceChange,
        [this](const EventData& data) { onResourceChange(data); });
    addHandlerToken(resourceToken);

    setSubscribed(true);
}

void HudController::update(float deltaTime) {
    if (m_targetDisplayTimer > 0.0f) {
        m_targetDisplayTimer -= deltaTime;
        if (m_targetDisplayTimer <= 0.0f) {
            clearTarget();
        }
    }

    if (m_targetedHandle.isValid()) {
        auto& edm = EntityDataManager::Instance();
        const size_t targetIdx = edm.getIndex(m_targetedHandle);
        if (targetIdx == SIZE_MAX || !edm.getHotDataByIndex(targetIdx).isAlive()) {
            clearTarget();
        } else {
            const auto& charData = edm.getCharacterDataByIndex(targetIdx);
            m_cachedTargetHealth = (charData.maxHealth > 0.0f)
                ? (charData.health / charData.maxHealth) * 100.0f
                : 0.0f;
        }
    }

    applyActionHUDWidgets();
    applyMinimap();
}

bool HudController::hasActiveTarget() const {
    if (m_targetDisplayTimer <= 0.0f || !m_targetedHandle.isValid()) {
        return false;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t targetIdx = edm.getIndex(m_targetedHandle);
    if (targetIdx == SIZE_MAX) {
        return false;
    }

    return edm.getHotDataByIndex(targetIdx).isAlive();
}

void HudController::onCombatEvent(const EventData& data) {
    if (!data.isActive() || !data.event || !m_playerHandle.isValid()) {
        return;
    }

    auto damageEvent = std::dynamic_pointer_cast<DamageEvent>(data.event);
    if (!damageEvent || damageEvent->getSource() != m_playerHandle) {
        return;
    }

    const EntityHandle targetHandle = damageEvent->getTarget();
    if (!targetHandle.isValid() || !targetHandle.isNPC()) {
        return;
    }

    if (damageEvent->wasLethal()) {
        clearTarget();
        return;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t targetIdx = edm.getIndex(targetHandle);
    if (targetIdx == SIZE_MAX || !edm.getHotDataByIndex(targetIdx).isAlive()) {
        clearTarget();
        return;
    }

    m_targetedHandle = targetHandle;
    m_targetDisplayTimer = TARGET_DISPLAY_DURATION;
    const float maxHealth = edm.getCharacterDataByIndex(targetIdx).maxHealth;
    m_cachedTargetHealth = (maxHealth > 0.0f)
        ? (damageEvent->getRemainingHealth() / maxHealth) * 100.0f
        : 0.0f;
    if (targetHandle != m_lastLabeledHandle) {
        m_targetLabel = edm.getCreatureDisplayName(targetHandle);
        m_lastLabeledHandle = targetHandle;
    }
}

void HudController::onResourceChange(const EventData& data) {
    const auto* event = dynamic_cast<const ResourceChangeEvent*>(data.event.get());
    if (!event || event->getOwnerHandle() != m_playerHandle) {
        return;
    }

    refreshHotbarUI();
}

void HudController::clearTarget() {
    m_targetedHandle = EntityHandle{};
    m_lastLabeledHandle = EntityHandle{};
    m_targetDisplayTimer = 0.0f;
    m_cachedTargetHealth = 0.0f;
    if (m_targetLabel != "Target") {
        m_targetLabel = "Target";
    }
}

void HudController::initializeActionHUD() {
    if (m_actionHUDCreated) {
        applyActionHUDWidgets();
        return;
    }

    auto& ui = UIManager::Instance();

    const int healthRowY = UIConstants::HUD_MARGIN_TOP;
    const int staminaRowY = UIConstants::HUD_MARGIN_TOP + UIConstants::HUD_ROW_SPACING;
    const int targetRowY = UIConstants::HUD_MARGIN_TOP +
        UIConstants::HUD_ROW_SPACING * 2 + kTargetBlockTopPad;
    const int targetBarY = targetRowY + UIConstants::HUD_BAR_HEIGHT + kTargetNameToBarGap;
    const int harvestLabelY = targetBarY + UIConstants::HUD_BAR_HEIGHT + kHarvestBlockTopPad;
    const int harvestBarY = harvestLabelY + UIConstants::HUD_BAR_HEIGHT + kTargetNameToBarGap;
    const int barX = UIConstants::HUD_MARGIN_LEFT + UIConstants::HUD_LABEL_WIDTH +
        UIConstants::HUD_LABEL_BAR_GAP;
    const int clusterWidth = UIConstants::HUD_LABEL_WIDTH +
        UIConstants::HUD_LABEL_BAR_GAP +
        UIConstants::HUD_BAR_WIDTH;

    UIStyle hudLabelStyle;
    hudLabelStyle.backgroundColor = {.r = 0, .g = 0, .b = 0, .a = 140};
    hudLabelStyle.textColor = {.r = 255, .g = 255, .b = 255, .a = 255};
    hudLabelStyle.textAlign = UIAlignment::CENTER_CENTER;
    hudLabelStyle.fontID = UIConstants::FONT_UI;
    hudLabelStyle.useTextBackground = false;

    ui.createLabel(kHealthLabelId,
        {UIConstants::HUD_MARGIN_LEFT, healthRowY,
            UIConstants::HUD_LABEL_WIDTH, UIConstants::HUD_BAR_HEIGHT},
        "HP");
    ui.enableAutoSizing(kHealthLabelId, false);
    ui.setStyle(kHealthLabelId, hudLabelStyle);
    ui.setComponentPositioning(kHealthLabelId,
        {UIPositionMode::TOP_ALIGNED,
            UIConstants::HUD_MARGIN_LEFT, healthRowY,
            UIConstants::HUD_LABEL_WIDTH, UIConstants::HUD_BAR_HEIGHT});

    ui.createProgressBar(kHealthBarId,
        {barX, healthRowY, UIConstants::HUD_BAR_WIDTH,
            UIConstants::HUD_BAR_HEIGHT},
        0.0f, 100.0f);
    ui.setComponentPositioning(kHealthBarId,
        {UIPositionMode::TOP_ALIGNED, barX, healthRowY,
            UIConstants::HUD_BAR_WIDTH, UIConstants::HUD_BAR_HEIGHT});

    UIStyle healthStyle;
    healthStyle.backgroundColor = {.r = 40, .g = 40, .b = 40, .a = 255};
    healthStyle.borderColor = {.r = 180, .g = 180, .b = 180, .a = 255};
    healthStyle.hoverColor = {.r = 50, .g = 200, .b = 50, .a = 255};
    healthStyle.borderWidth = 1;
    ui.setStyle(kHealthBarId, healthStyle);

    ui.createLabel(kStaminaLabelId,
        {UIConstants::HUD_MARGIN_LEFT, staminaRowY,
            UIConstants::HUD_LABEL_WIDTH, UIConstants::HUD_BAR_HEIGHT},
        "SP");
    ui.enableAutoSizing(kStaminaLabelId, false);
    ui.setStyle(kStaminaLabelId, hudLabelStyle);
    ui.setComponentPositioning(kStaminaLabelId,
        {UIPositionMode::TOP_ALIGNED,
            UIConstants::HUD_MARGIN_LEFT, staminaRowY,
            UIConstants::HUD_LABEL_WIDTH, UIConstants::HUD_BAR_HEIGHT});

    ui.createProgressBar(kStaminaBarId,
        {barX, staminaRowY, UIConstants::HUD_BAR_WIDTH,
            UIConstants::HUD_BAR_HEIGHT},
        0.0f, 100.0f);
    ui.setComponentPositioning(kStaminaBarId,
        {UIPositionMode::TOP_ALIGNED, barX, staminaRowY,
            UIConstants::HUD_BAR_WIDTH, UIConstants::HUD_BAR_HEIGHT});

    UIStyle staminaStyle;
    staminaStyle.backgroundColor = {.r = 40, .g = 40, .b = 40, .a = 255};
    staminaStyle.borderColor = {.r = 180, .g = 180, .b = 180, .a = 255};
    staminaStyle.hoverColor = {.r = 255, .g = 200, .b = 50, .a = 255};
    staminaStyle.borderWidth = 1;
    ui.setStyle(kStaminaBarId, staminaStyle);

    ui.createLabel(kTargetNameId,
        {UIConstants::HUD_MARGIN_LEFT, targetRowY,
            clusterWidth, UIConstants::HUD_BAR_HEIGHT},
        "");
    ui.enableAutoSizing(kTargetNameId, false);
    ui.setComponentPositioning(kTargetNameId,
        {UIPositionMode::TOP_ALIGNED,
            UIConstants::HUD_MARGIN_LEFT, targetRowY,
            clusterWidth, UIConstants::HUD_BAR_HEIGHT});
    ui.setComponentVisible(kTargetNameId, false);

    ui.createProgressBar(kTargetHealthBarId,
        {barX, targetBarY, UIConstants::HUD_BAR_WIDTH,
            UIConstants::HUD_BAR_HEIGHT},
        0.0f, 100.0f);
    ui.setComponentPositioning(kTargetHealthBarId,
        {UIPositionMode::TOP_ALIGNED, barX, targetBarY,
            UIConstants::HUD_BAR_WIDTH, UIConstants::HUD_BAR_HEIGHT});
    ui.setComponentVisible(kTargetHealthBarId, false);

    UIStyle targetHealthStyle;
    targetHealthStyle.backgroundColor = {.r = 40, .g = 40, .b = 40, .a = 255};
    targetHealthStyle.borderColor = {.r = 180, .g = 180, .b = 180, .a = 255};
    targetHealthStyle.hoverColor = {.r = 200, .g = 50, .b = 50, .a = 255};
    targetHealthStyle.borderWidth = 1;
    ui.setStyle(kTargetHealthBarId, targetHealthStyle);

    ui.createLabel(kTargetHpLabelId,
        {UIConstants::HUD_MARGIN_LEFT, targetBarY,
            UIConstants::HUD_LABEL_WIDTH, UIConstants::HUD_BAR_HEIGHT},
        "HP");
    ui.enableAutoSizing(kTargetHpLabelId, false);
    ui.setStyle(kTargetHpLabelId, hudLabelStyle);
    ui.setComponentPositioning(kTargetHpLabelId,
        {UIPositionMode::TOP_ALIGNED,
            UIConstants::HUD_MARGIN_LEFT, targetBarY,
            UIConstants::HUD_LABEL_WIDTH, UIConstants::HUD_BAR_HEIGHT});
    ui.setComponentVisible(kTargetHpLabelId, false);

    ui.createLabel(kHarvestLabelId,
        {UIConstants::HUD_MARGIN_LEFT, harvestLabelY,
            clusterWidth, UIConstants::HUD_BAR_HEIGHT},
        "Harvest");
    ui.enableAutoSizing(kHarvestLabelId, false);
    ui.setStyle(kHarvestLabelId, hudLabelStyle);
    ui.setComponentPositioning(kHarvestLabelId,
        {UIPositionMode::TOP_ALIGNED,
            UIConstants::HUD_MARGIN_LEFT, harvestLabelY,
            clusterWidth, UIConstants::HUD_BAR_HEIGHT});
    ui.setComponentVisible(kHarvestLabelId, false);

    ui.createProgressBar(kHarvestBarId,
        {barX, harvestBarY, UIConstants::HUD_BAR_WIDTH,
            UIConstants::HUD_BAR_HEIGHT},
        0.0f, 1.0f);
    ui.setComponentPositioning(kHarvestBarId,
        {UIPositionMode::TOP_ALIGNED, barX, harvestBarY,
            UIConstants::HUD_BAR_WIDTH, UIConstants::HUD_BAR_HEIGHT});
    ui.setComponentVisible(kHarvestBarId, false);

    UIStyle harvestStyle;
    harvestStyle.backgroundColor = {.r = 40, .g = 40, .b = 40, .a = 255};
    harvestStyle.borderColor = {.r = 180, .g = 180, .b = 180, .a = 255};
    harvestStyle.hoverColor = {.r = 220, .g = 160, .b = 40, .a = 255};
    harvestStyle.borderWidth = 1;
    ui.setStyle(kHarvestBarId, harvestStyle);

    m_actionHUDCreated = true;

    if (!m_hudVisible) {
        ui.setComponentVisible(kHealthLabelId, false);
        ui.setComponentVisible(kHealthBarId, false);
        ui.setComponentVisible(kStaminaLabelId, false);
        ui.setComponentVisible(kStaminaBarId, false);
        return;
    }

    applyActionHUDWidgets();
}

void HudController::setVisible(bool visible) {
    if (m_hudVisible == visible) {
        return;
    }

    m_hudVisible = visible;

    if (m_actionHUDCreated) {
        auto& ui = UIManager::Instance();
        ui.setComponentVisible(kHealthLabelId, visible);
        ui.setComponentVisible(kHealthBarId, visible);
        ui.setComponentVisible(kStaminaLabelId, visible);
        ui.setComponentVisible(kStaminaBarId, visible);

        if (visible) {
            applyPlayerVitalsWidgets();
            applyTargetWidgets();
            applyHarvestWidgets();
        } else {
            if (m_lastTargetVisible) {
                ui.setComponentVisible(kTargetNameId, false);
                ui.setComponentVisible(kTargetHpLabelId, false);
                ui.setComponentVisible(kTargetHealthBarId, false);
                m_lastTargetVisible = false;
            }
            if (m_lastHarvestVisible) {
                ui.setComponentVisible(kHarvestLabelId, false);
                ui.setComponentVisible(kHarvestBarId, false);
                m_lastHarvestVisible = false;
            }
        }
    }

    if (m_minimapCreated) {
        UIManager::Instance().setComponentVisible(kMinimapPanelId, visible);
        if (visible) {
            m_minimapForceApply = true;
            applyMinimap();
        }
    }

    setHotbarVisible(visible);
}

void HudController::setHarvestProgress(bool active, float progress01) {
    m_harvestActive = active;
    m_harvestProgress = std::clamp(progress01, 0.0f, 1.0f);
    applyHarvestWidgets();
}

void HudController::applyActionHUDWidgets() {
    if (!m_actionHUDCreated || !m_hudVisible) {
        return;
    }

    applyPlayerVitalsWidgets();
    applyTargetWidgets();
    applyHarvestWidgets();
}

void HudController::applyPlayerVitalsWidgets() {
    auto player = mp_player.lock();
    if (!player) {
        return;
    }

    auto& ui = UIManager::Instance();
    const float maxHealth = player->getMaxHealth();
    const float healthPct = (maxHealth > 0.0f)
        ? (player->getHealth() / maxHealth) * 100.0f
        : 0.0f;
    if (healthPct != m_lastHealthPct) {
        ui.setValue(kHealthBarId, healthPct);
        m_lastHealthPct = healthPct;
    }

    const float maxStamina = player->getMaxStamina();
    const float staminaPct = (maxStamina > 0.0f)
        ? (player->getStamina() / maxStamina) * 100.0f
        : 0.0f;
    if (staminaPct != m_lastStaminaPct) {
        ui.setValue(kStaminaBarId, staminaPct);
        m_lastStaminaPct = staminaPct;
    }
}

void HudController::applyTargetWidgets() {
    if (!m_actionHUDCreated) {
        return;
    }

    auto& ui = UIManager::Instance();
    const bool showTarget = m_hudVisible && hasActiveTarget();
    if (showTarget != m_lastTargetVisible) {
        ui.setComponentVisible(kTargetNameId, showTarget);
        ui.setComponentVisible(kTargetHpLabelId, showTarget);
        ui.setComponentVisible(kTargetHealthBarId, showTarget);
        m_lastTargetVisible = showTarget;
    }

    if (!showTarget) {
        return;
    }

    if (m_cachedTargetHealth != m_lastTargetHealthPct) {
        ui.setValue(kTargetHealthBarId, m_cachedTargetHealth);
        m_lastTargetHealthPct = m_cachedTargetHealth;
    }
    if (m_targetLabel != m_lastTargetLabel) {
        ui.setText(kTargetNameId, m_targetLabel);
        m_lastTargetLabel = m_targetLabel;
    }
}

void HudController::applyHarvestWidgets() {
    if (!m_actionHUDCreated) {
        return;
    }

    auto& ui = UIManager::Instance();
    const bool showHarvest = m_hudVisible && m_harvestActive;
    if (showHarvest != m_lastHarvestVisible) {
        ui.setComponentVisible(kHarvestLabelId, showHarvest);
        ui.setComponentVisible(kHarvestBarId, showHarvest);
        m_lastHarvestVisible = showHarvest;
    }

    if (showHarvest && m_harvestProgress != m_lastHarvestProgress) {
        ui.setValue(kHarvestBarId, m_harvestProgress);
        m_lastHarvestProgress = m_harvestProgress;
    }
}

void HudController::initializeMinimap() {
    if (m_minimapCreated) {
        if (m_hudVisible) {
            applyMinimap();
        }
        return;
    }

    auto& ui = UIManager::Instance();
    ui.createPanel(kMinimapPanelId, {0, 0, kMinimapPanelSize, kMinimapPanelSize});
    ui.setStyle(kMinimapPanelId, minimapFlatStyle(kMinimapPanelBg, 1, kMinimapPanelBorder));
    ui.setComponentPositioning(kMinimapPanelId,
        {UIPositionMode::TOP_RIGHT, kMinimapRightMargin, kMinimapTopMargin,
            kMinimapPanelSize, kMinimapPanelSize});

    const UIStyle unexplored = minimapFlatStyle(kMinimapUnexplored, 0, kMinimapUnexplored);
    for (int index = 0; index < MINIMAP_CELL_COUNT; ++index) {
        const int row = index / kMinimapViewChunks;
        const int col = index % kMinimapViewChunks;
        const std::string& id = minimapCellIdStorage()[static_cast<size_t>(index)];
        ui.createPanel(id, {0, 0, kMinimapCellSize, kMinimapCellSize}, kMinimapPanelId);
        ui.setStyle(id, unexplored);
        ui.setComponentPositioning(id,
            {UIPositionMode::TOP_RIGHT, cellOffsetX(col), cellOffsetY(row),
                kMinimapCellSize, kMinimapCellSize});
        ui.setComponentZOrder(id, 1);
        m_cellVisible[static_cast<size_t>(index)] = -1;
        m_cellExplored[static_cast<size_t>(index)] = -1;
    }

    const UIStyle neutral = minimapFlatStyle(kMinimapNeutral, 0, kMinimapNeutral);
    for (int index = 0; index < MINIMAP_DOT_COUNT; ++index) {
        const std::string& id = minimapDotIdStorage()[static_cast<size_t>(index)];
        ui.createPanel(id, {0, 0, kMinimapDotSize, kMinimapDotSize}, kMinimapPanelId);
        ui.setStyle(id, neutral);
        ui.setComponentPositioning(id,
            {UIPositionMode::TOP_RIGHT, kMinimapRightMargin, kMinimapTopMargin,
                kMinimapDotSize, kMinimapDotSize});
        ui.setComponentZOrder(id, 2);
        ui.setComponentVisible(id, false);
        m_dotSlots[static_cast<size_t>(index)] = MinimapDotCache{};
        m_dotSlots[static_cast<size_t>(index)].visible = 0;
    }

    const UIStyle markStyle = minimapFlatStyle(kMinimapMark, 0, kMinimapMark);
    for (int index = 0; index < MINIMAP_MARK_COUNT; ++index) {
        const std::string& id = minimapMarkIdStorage()[static_cast<size_t>(index)];
        ui.createPanel(id, {0, 0, kMinimapMarkSize, kMinimapMarkSize}, kMinimapPanelId);
        ui.setStyle(id, markStyle);
        ui.setComponentPositioning(id,
            {UIPositionMode::TOP_RIGHT, kMinimapRightMargin, kMinimapTopMargin,
                kMinimapMarkSize, kMinimapMarkSize});
        ui.setComponentZOrder(id, 3);
        ui.setComponentVisible(id, false);
        m_markSlots[static_cast<size_t>(index)] = MinimapMarkCache{};
        m_markSlots[static_cast<size_t>(index)].visible = 0;
    }

    ui.createPanel(kMinimapPlayerId,
        {0, 0, kMinimapMarkerSize, kMinimapMarkerSize}, kMinimapPanelId);
    ui.setStyle(kMinimapPlayerId, minimapFlatStyle(kMinimapPlayer, 0, kMinimapPlayer));
    ui.setComponentPositioning(kMinimapPlayerId,
        {UIPositionMode::TOP_RIGHT, kMinimapRightMargin, kMinimapTopMargin,
            kMinimapMarkerSize, kMinimapMarkerSize});
    ui.setComponentZOrder(kMinimapPlayerId, 4);

    m_minimapCreated = true;
    if (!m_hudVisible) {
        ui.setComponentVisible(kMinimapPanelId, false);
        return;
    }
    applyMinimap();
}

void HudController::applyMinimap() {
    if (!m_minimapCreated || !m_hudVisible) {
        return;
    }

    int tileX = 0;
    int tileY = 0;
    if (auto player = mp_player.lock()) {
        const Vector2D position = player->getPosition();
        tileX = static_cast<int>(std::floor(position.getX() / VoidLight::TILE_SIZE));
        tileY = static_cast<int>(std::floor(position.getY() / VoidLight::TILE_SIZE));
    }

    const bool tileChanged = !m_haveMinimapSample || tileX != m_lastMinimapTileX ||
        tileY != m_lastMinimapTileY;

    const int playerChunkX = floorDivChunk(tileX);
    const int playerChunkY = floorDivChunk(tileY);
    const bool chunkChanged = !m_haveMinimapSample || playerChunkX != m_lastPlayerChunkX ||
        playerChunkY != m_lastPlayerChunkY;

    syncMinimapDiscovery(chunkChanged, tileChanged);

    m_lastMinimapTileX = tileX;
    m_lastMinimapTileY = tileY;
    m_lastPlayerChunkX = playerChunkX;
    m_lastPlayerChunkY = playerChunkY;
    m_haveMinimapSample = true;

    int originX = 0;
    int originY = 0;
    minimapWindowOrigin(playerChunkX, playerChunkY, m_discoveryChunksX, m_discoveryChunksY,
        originX, originY);

    applyMinimapCells(originX, originY);
    applyMinimapDots(originX, originY, playerChunkX, playerChunkY);
    applyMinimapMarks(originX, originY, tileX, tileY);
    applyMinimapMarker(originX, originY, tileX, tileY);
    m_minimapForceApply = false;
}

void HudController::syncMinimapDiscovery(bool chunkChanged, bool tileChanged) {
    auto& world = WorldManager::Instance();
    if (!world.isInitialized()) {
        if (!m_minimapWorldId.empty() || m_discoveryChunksX != 0 || !m_minimapSettlements.empty()) {
            m_minimapWorldId.clear();
            m_minimapSettlements.clear();
            m_discoveryBytes.clear();
            m_discoveryChunksX = 0;
            m_discoveryChunksY = 0;
        }
        m_cachedWorldVersion = 0;
        m_discoveryReady = true;
        return;
    }

    const uint64_t version = world.getWorldVersion();
    const bool versionChanged = !m_discoveryReady || version != m_cachedWorldVersion;
    if (!versionChanged && !chunkChanged && !tileChanged && m_discoveryReady) {
        return;
    }

    std::string worldId;
    int chunksX = 0;
    int chunksY = 0;
    if (!world.copyDiscovery(worldId, chunksX, chunksY, m_discoveryBytes)) {
        m_minimapWorldId.clear();
        m_minimapSettlements.clear();
        m_discoveryBytes.clear();
        m_discoveryChunksX = 0;
        m_discoveryChunksY = 0;
        m_cachedWorldVersion = version;
        m_discoveryReady = true;
        return;
    }

    if (worldId != m_minimapWorldId) {
        m_minimapWorldId = std::move(worldId);
        const auto records = world.getSettlements();
        m_minimapSettlements.clear();
        m_minimapSettlements.reserve(records.size());
        for (const auto& record : records) {
            m_minimapSettlements.push_back(MinimapSettlementCache{
                record.id, record.centerTileX, record.centerTileY, record.faction});
        }
    }

    m_discoveryChunksX = chunksX;
    m_discoveryChunksY = chunksY;
    m_cachedWorldVersion = version;
    m_discoveryReady = true;
}

void HudController::applyMinimapCells(int originX, int originY) {
    auto& ui = UIManager::Instance();
    const bool noWorld = m_discoveryChunksX <= 0 || m_discoveryChunksY <= 0;
    const UIStyle unexploredStyle = minimapFlatStyle(kMinimapUnexplored, 0, kMinimapUnexplored);
    const UIStyle exploredStyle = minimapFlatStyle(kMinimapExplored, 0, kMinimapExplored);

    for (int row = 0; row < kMinimapViewChunks; ++row) {
        for (int col = 0; col < kMinimapViewChunks; ++col) {
            const int index = row * kMinimapViewChunks + col;
            const std::string& id = minimapCellIdStorage()[static_cast<size_t>(index)];
            const int chunkX = originX + col;
            const int chunkY = originY + row;
            const bool inside = noWorld || (chunkX >= 0 && chunkY >= 0 && chunkX < m_discoveryChunksX && chunkY < m_discoveryChunksY);
            const bool isExplored = inside && !noWorld &&
                discoveryBit(m_discoveryBytes, m_discoveryChunksX, m_discoveryChunksY, chunkX, chunkY);
            const int8_t exploredKey = isExplored ? static_cast<int8_t>(1) : static_cast<int8_t>(0);
            const int8_t visibleKey = inside ? static_cast<int8_t>(1) : static_cast<int8_t>(0);
            const size_t slot = static_cast<size_t>(index);

            if (m_minimapForceApply || m_cellVisible[slot] != visibleKey) {
                ui.setComponentVisible(id, inside);
                m_cellVisible[slot] = visibleKey;
            }
            if (inside && m_cellExplored[slot] != exploredKey) {
                ui.setStyle(id, isExplored ? exploredStyle : unexploredStyle);
                m_cellExplored[slot] = exploredKey;
            }
        }
    }
}

void HudController::applyMinimapDots(int originX, int originY, int playerChunkX, int playerChunkY) {
    std::array<MinimapDotChoice, MINIMAP_DOT_COUNT> chosen{};
    int chosenCount = 0;
    const bool noWorld = m_discoveryChunksX <= 0 || m_discoveryChunksY <= 0;

    if (!noWorld) {
        for (int index = 0; index < static_cast<int>(m_minimapSettlements.size()); ++index) {
            const auto& settlement = m_minimapSettlements[static_cast<size_t>(index)];
            const int chunkX = floorDivChunk(settlement.centerTileX);
            const int chunkY = floorDivChunk(settlement.centerTileY);
            if (chunkX < originX || chunkY < originY ||
                chunkX >= originX + kMinimapViewChunks ||
                chunkY >= originY + kMinimapViewChunks) {
                continue;
            }
            if (!discoveryBit(m_discoveryBytes, m_discoveryChunksX, m_discoveryChunksY,
                    chunkX, chunkY)) {
                continue;
            }

            const int deltaX = chunkX - playerChunkX;
            const int deltaY = chunkY - playerChunkY;
            MinimapDotChoice candidate{deltaX * deltaX + deltaY * deltaY, settlement.id, index};
            if (chosenCount < MINIMAP_DOT_COUNT) {
                chosen[static_cast<size_t>(chosenCount)] = candidate;
                ++chosenCount;
                continue;
            }

            int worst = 0;
            for (int slot = 1; slot < chosenCount; ++slot) {
                if (minimapDotBefore(chosen[static_cast<size_t>(worst)],
                        chosen[static_cast<size_t>(slot)])) {
                    worst = slot;
                }
            }
            if (minimapDotBefore(candidate, chosen[static_cast<size_t>(worst)])) {
                chosen[static_cast<size_t>(worst)] = candidate;
            }
        }

        for (int index = 1; index < chosenCount; ++index) {
            MinimapDotChoice value = chosen[static_cast<size_t>(index)];
            int slot = index;
            while (slot > 0 &&
                minimapDotBefore(value, chosen[static_cast<size_t>(slot - 1)])) {
                chosen[static_cast<size_t>(slot)] = chosen[static_cast<size_t>(slot - 1)];
                --slot;
            }
            chosen[static_cast<size_t>(slot)] = value;
        }
    }

    auto& ui = UIManager::Instance();
    const bool aiReady = AIManager::Instance().isInitialized();
    const int dotInset = (kMinimapCellSize - kMinimapDotSize) / 2;

    for (int slot = 0; slot < MINIMAP_DOT_COUNT; ++slot) {
        const std::string& id = minimapDotIdStorage()[static_cast<size_t>(slot)];
        auto& cache = m_dotSlots[static_cast<size_t>(slot)];
        if (slot >= chosenCount) {
            if (m_minimapForceApply || cache.visible != 0) {
                ui.setComponentVisible(id, false);
                cache.visible = 0;
                cache.colorKey = -1;
            }
            continue;
        }

        const auto& settlement =
            m_minimapSettlements[static_cast<size_t>(chosen[static_cast<size_t>(slot)].index)];
        const int chunkX = floorDivChunk(settlement.centerTileX);
        const int chunkY = floorDivChunk(settlement.centerTileY);
        const int col = chunkX - originX;
        const int row = chunkY - originY;
        const int offsetX = cellOffsetX(col) + dotInset;
        const int offsetY = cellOffsetY(row) + dotInset;

        int8_t colorKey = kDotNeutral;
        if (aiReady) {
            switch (AIManager::Instance().getPlayerRelation(settlement.faction)) {
                case FactionStance::Allied:
                    colorKey = kDotAllied;
                    break;
                case FactionStance::Hostile:
                    colorKey = kDotHostile;
                    break;
                case FactionStance::Neutral:
                    colorKey = kDotNeutral;
                    break;
            }
        }

        const bool moved = cache.visible != 1 || cache.chunkX != chunkX || cache.chunkY != chunkY ||
            cache.originX != originX || cache.originY != originY;
        if (m_minimapForceApply || cache.visible != 1) {
            ui.setComponentVisible(id, true);
            cache.visible = 1;
        }
        if (m_minimapForceApply || moved) {
            ui.setComponentPositioning(id,
                {UIPositionMode::TOP_RIGHT, offsetX, offsetY, kMinimapDotSize, kMinimapDotSize});
            cache.chunkX = chunkX;
            cache.chunkY = chunkY;
            cache.originX = originX;
            cache.originY = originY;
        }
        if (cache.colorKey != colorKey) {
            SDL_Color color = kMinimapNeutral;
            if (colorKey == kDotAllied) {
                color = kMinimapAllied;
            } else if (colorKey == kDotHostile) {
                color = kMinimapHostile;
            }
            ui.setStyle(id, minimapFlatStyle(color, 0, color));
            cache.colorKey = colorKey;
        }
    }
}

void HudController::applyMinimapMarks(int originX, int originY, int tileX, int tileY) {
    std::array<MinimapMarkChoice, MINIMAP_MARK_COUNT> chosen{};
    int chosenCount = 0;
    const bool noWorld = m_discoveryChunksX <= 0 || m_discoveryChunksY <= 0;

    if (!noWorld) {
        auto& edm = EntityDataManager::Instance();
        const auto identities = edm.actorIdentitySidecar().dense();
        const auto owners = edm.actorIdentitySidecar().owners();
        for (size_t i = 0; i < identities.size(); ++i) {
            const size_t edmIndex = owners[i];
            if (!edm.isTrackedActor(edmIndex)) {
                continue;
            }
            const EntityHandle handle = edm.getHandle(edmIndex);
            if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
                continue;
            }
            if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
                continue;
            }

            const auto& transform = edm.getTransformByIndex(edmIndex);
            const int actorTileX = static_cast<int>(
                std::floor(transform.position.getX() / VoidLight::TILE_SIZE));
            const int actorTileY = static_cast<int>(
                std::floor(transform.position.getY() / VoidLight::TILE_SIZE));
            const int chunkX = floorDivChunk(actorTileX);
            const int chunkY = floorDivChunk(actorTileY);
            if (chunkX < originX || chunkY < originY ||
                chunkX >= originX + kMinimapViewChunks ||
                chunkY >= originY + kMinimapViewChunks) {
                continue;
            }
            if (!discoveryBit(m_discoveryBytes, m_discoveryChunksX, m_discoveryChunksY,
                    chunkX, chunkY)) {
                continue;
            }

            const int deltaX = actorTileX - tileX;
            const int deltaY = actorTileY - tileY;
            MinimapMarkChoice candidate{
                deltaX * deltaX + deltaY * deltaY, identities[i].id, actorTileX, actorTileY};
            if (chosenCount < MINIMAP_MARK_COUNT) {
                chosen[static_cast<size_t>(chosenCount)] = candidate;
                ++chosenCount;
                continue;
            }

            int worst = 0;
            for (int slot = 1; slot < chosenCount; ++slot) {
                if (minimapMarkBefore(chosen[static_cast<size_t>(worst)],
                        chosen[static_cast<size_t>(slot)])) {
                    worst = slot;
                }
            }
            if (minimapMarkBefore(candidate, chosen[static_cast<size_t>(worst)])) {
                chosen[static_cast<size_t>(worst)] = candidate;
            }
        }

        for (int index = 1; index < chosenCount; ++index) {
            MinimapMarkChoice value = chosen[static_cast<size_t>(index)];
            int slot = index;
            while (slot > 0 &&
                minimapMarkBefore(value, chosen[static_cast<size_t>(slot - 1)])) {
                chosen[static_cast<size_t>(slot)] = chosen[static_cast<size_t>(slot - 1)];
                --slot;
            }
            chosen[static_cast<size_t>(slot)] = value;
        }
    }

    auto& ui = UIManager::Instance();
    for (int slot = 0; slot < MINIMAP_MARK_COUNT; ++slot) {
        const std::string& id = minimapMarkIdStorage()[static_cast<size_t>(slot)];
        auto& cache = m_markSlots[static_cast<size_t>(slot)];
        if (slot >= chosenCount) {
            if (m_minimapForceApply || cache.visible != 0) {
                ui.setComponentVisible(id, false);
                cache.visible = 0;
            }
            continue;
        }

        const auto& choice = chosen[static_cast<size_t>(slot)];
        const int actorChunkX = floorDivChunk(choice.tileX);
        const int actorChunkY = floorDivChunk(choice.tileY);
        const int col = actorChunkX - originX;
        const int row = actorChunkY - originY;
        const int localX = localChunkTile(choice.tileX, actorChunkX);
        const int localY = localChunkTile(choice.tileY, actorChunkY);
        const int offsetX = cellOffsetX(col) + (kMinimapCellSize - kMinimapMarkSize) -
            localX * kMinimapMarkerPxPerTile;
        const int offsetY = cellOffsetY(row) + localY * kMinimapMarkerPxPerTile;

        const bool moved = cache.visible != 1 || cache.tileX != choice.tileX ||
            cache.tileY != choice.tileY || cache.originX != originX || cache.originY != originY;
        if (m_minimapForceApply || cache.visible != 1) {
            ui.setComponentVisible(id, true);
            cache.visible = 1;
        }
        if (m_minimapForceApply || moved) {
            ui.setComponentPositioning(id,
                {UIPositionMode::TOP_RIGHT, offsetX, offsetY, kMinimapMarkSize, kMinimapMarkSize});
            cache.tileX = choice.tileX;
            cache.tileY = choice.tileY;
            cache.originX = originX;
            cache.originY = originY;
        }
    }
}

void HudController::applyMinimapMarker(int originX, int originY, int tileX, int tileY) {
    const int playerChunkX = floorDivChunk(tileX);
    const int playerChunkY = floorDivChunk(tileY);
    const int col = playerChunkX - originX;
    const int row = playerChunkY - originY;
    const int localX = localChunkTile(tileX, playerChunkX);
    const int localY = localChunkTile(tileY, playerChunkY);
    const int offsetX = cellOffsetX(col) + (kMinimapCellSize - kMinimapMarkerSize) -
        localX * kMinimapMarkerPxPerTile;
    const int offsetY = cellOffsetY(row) + localY * kMinimapMarkerPxPerTile;

    if (!m_minimapForceApply && m_markerPlaced && m_markerOffsetX == offsetX &&
        m_markerOffsetY == offsetY) {
        return;
    }

    UIManager::Instance().setComponentPositioning(kMinimapPlayerId,
        {UIPositionMode::TOP_RIGHT, offsetX, offsetY, kMinimapMarkerSize, kMinimapMarkerSize});
    m_markerOffsetX = offsetX;
    m_markerOffsetY = offsetY;
    m_markerPlaced = true;
}

void HudController::initializeHotbarUI() {
    if (m_hotbarUICreated) {
        applyHotbarSelectionStyling();
        return;
    }

    auto& ui = UIManager::Instance();

    // No parent panel: slots are positioned independently via BOTTOM_CENTERED.
    // A parent panel would also receive a HOVERED state from UIManager when
    // the mouse is over any slot, painting its theme hoverColor behind the
    // slots and leaking visual state we do not own.

    for (size_t i = 0; i < HOTBAR_SLOT_COUNT; ++i) {
        const std::string slotComponentId = hotbarSlotId(i);
        ui.createButton(slotComponentId,
            {0, 0, HOTBAR_SLOT_SIZE, HOTBAR_SLOT_SIZE},
            "");
        ui.setComponentPositioning(
            slotComponentId,
            {UIPositionMode::BOTTOM_CENTERED, slotCenterOffsetX(i),
                HOTBAR_BOTTOM_OFFSET, HOTBAR_SLOT_SIZE, HOTBAR_SLOT_SIZE});
        ui.setOnClick(slotComponentId, [this, i]() { setHotbarSelectedIndex(i); });

        const std::string iconComponentId = hotbarIconId(i);
        ui.createAtlasImage(iconComponentId,
            {0, 0, HOTBAR_ICON_SIZE, HOTBAR_ICON_SIZE},
            "", UIRect{});
        ui.setComponentPositioning(
            iconComponentId,
            {UIPositionMode::BOTTOM_CENTERED, slotCenterOffsetX(i),
                HOTBAR_BOTTOM_OFFSET + HOTBAR_ICON_INSET,
                HOTBAR_ICON_SIZE, HOTBAR_ICON_SIZE});

        UIStyle countStyle;
        countStyle.backgroundColor = {.r = 0, .g = 0, .b = 0, .a = 0};
        countStyle.textColor = {.r = 255, .g = 255, .b = 255, .a = 255};
        countStyle.textAlign = UIAlignment::CENTER_RIGHT;
        countStyle.fontID = UIConstants::FONT_UI;
        countStyle.useTextBackground = true;
        countStyle.textBackgroundColor = {.r = 0, .g = 0, .b = 0, .a = 150};
        countStyle.textBackgroundPadding = 2;

        const std::string countComponentId = hotbarCountId(i);
        ui.createLabel(countComponentId,
            {0, 0, HOTBAR_SLOT_SIZE - 4, HOTBAR_COUNT_HEIGHT},
            "");
        ui.enableAutoSizing(countComponentId, false);
        ui.setStyle(countComponentId, countStyle);
        ui.setComponentPositioning(
            countComponentId,
            {UIPositionMode::BOTTOM_CENTERED, slotCenterOffsetX(i),
                HOTBAR_COUNT_BOTTOM_OFFSET, HOTBAR_SLOT_SIZE - 4, HOTBAR_COUNT_HEIGHT});

        UIStyle keyLabelStyle;
        keyLabelStyle.backgroundColor = {.r = 0, .g = 0, .b = 0, .a = 0};
        keyLabelStyle.textColor = {.r = 220, .g = 225, .b = 235, .a = 230};
        keyLabelStyle.textAlign = UIAlignment::TOP_LEFT;
        keyLabelStyle.fontID = UIConstants::FONT_UI;

        const std::string keyLabelComponentId = hotbarKeyLabelId(i);
        ui.createLabel(keyLabelComponentId,
            {0, 0, HOTBAR_KEY_LABEL_SIZE, HOTBAR_KEY_LABEL_SIZE},
            std::to_string(i + 1));
        ui.setStyle(keyLabelComponentId, keyLabelStyle);
        ui.setComponentPositioning(
            keyLabelComponentId,
            {UIPositionMode::BOTTOM_CENTERED, slotCenterOffsetX(i) + 4,
                HOTBAR_BOTTOM_OFFSET + HOTBAR_SLOT_SIZE - HOTBAR_KEY_LABEL_SIZE - 2,
                HOTBAR_KEY_LABEL_SIZE, HOTBAR_KEY_LABEL_SIZE});
    }

    m_hotbarUICreated = true;
    refreshHotbarUI();
    applyHotbarSelectionStyling();
    if (!m_hudVisible) {
        setHotbarVisible(false);
    }
}

void HudController::setHotbarVisible(bool visible) {
    if (!m_hotbarUICreated) {
        return;
    }
    auto& ui = UIManager::Instance();
    for (size_t i = 0; i < HOTBAR_SLOT_COUNT; ++i) {
        ui.setComponentVisible(hotbarSlotId(i), visible);
        ui.setComponentVisible(hotbarIconId(i), visible);
        ui.setComponentVisible(hotbarCountId(i), visible);
        ui.setComponentVisible(hotbarKeyLabelId(i), visible);
    }
}

void HudController::handleHotbarInput() {
    // Must run from a per-render-frame path (e.g. GamePlayState::handleInput),
    // not from update(). isCommandPressed is rising-edge; refreshCommandState
    // advances the edge each render frame, so polling from a fixed-step update
    // drops taps whenever render rate exceeds the update rate.
    if (!m_hotbarUICreated) {
        return;
    }
    using C = InputManager::Command;
    static constexpr std::array<C, HOTBAR_SLOT_COUNT> kHotbarCommands{
        C::HotbarSlot1,
        C::HotbarSlot2,
        C::HotbarSlot3,
        C::HotbarSlot4,
        C::HotbarSlot5,
        C::HotbarSlot6,
        C::HotbarSlot7,
        C::HotbarSlot8,
        C::HotbarSlot9,
    };
    const auto& inputMgr = InputManager::Instance();
    for (size_t i = 0; i < kHotbarCommands.size(); ++i) {
        if (inputMgr.isCommandPressed(kHotbarCommands[i])) {
            setHotbarSelectedIndex(i);
            break;
        }
    }
}

void HudController::setHotbarSelectedIndex(size_t i) {
    if (i >= HOTBAR_SLOT_COUNT) {
        return;
    }
    if (i == m_hotbarSelectedIndex && m_hotbarUICreated) {
        activateSelectedHotbarItem();
        return;
    }
    m_hotbarSelectedIndex = i;
    applyHotbarSelectionStyling();
    activateSelectedHotbarItem();
}

bool HudController::activateSelectedHotbarItem() {
    if (m_hotbarSelectedIndex >= HOTBAR_SLOT_COUNT) {
        return false;
    }

    return activateHotbarItem(m_hotbarItems[m_hotbarSelectedIndex]);
}

bool HudController::activateHotbarItem(VoidLight::ResourceHandle handle) {
    if (!handle.isValid()) {
        return false;
    }

    auto player = mp_player.lock();
    if (!player) {
        return false;
    }

    auto resourceTemplate =
        ResourceTemplateManager::Instance().getResourceTemplate(handle);
    if (resourceTemplate && resourceTemplate->isConsumable()) {
        const bool consumed = player->consumeItem(handle);
        if (consumed) {
            refreshHotbarUI();
        }
        return consumed;
    }

    auto equipment = std::dynamic_pointer_cast<Equipment>(resourceTemplate);
    if (!equipment ||
        equipment->getEquipmentSlot() != Equipment::EquipmentSlot::Weapon) {
        return false;
    }

    if (player->getEquippedItem("weapon") == handle) {
        refreshHotbarUI();
        return true;
    }

    const bool equipped = player->equipItem(handle);
    if (equipped) {
        refreshHotbarUI();
    }
    return equipped;
}

bool HudController::assignHotbarItem(size_t slotIndex, VoidLight::ResourceHandle handle) {
    if (slotIndex >= HOTBAR_SLOT_COUNT || !handle.isValid()) {
        return false;
    }

    for (size_t i = 0; i < HOTBAR_SLOT_COUNT; ++i) {
        if (i != slotIndex && m_hotbarItems[i] == handle) {
            m_hotbarItems[i] = VoidLight::ResourceHandle{};
        }
    }
    m_hotbarItems[slotIndex] = handle;
    refreshHotbarUI();
    return true;
}

bool HudController::moveHotbarItem(size_t sourceSlot, size_t targetSlot) {
    if (sourceSlot >= HOTBAR_SLOT_COUNT || targetSlot >= HOTBAR_SLOT_COUNT ||
        !m_hotbarItems[sourceSlot].isValid()) {
        return false;
    }

    if (sourceSlot == targetSlot) {
        return true;
    }

    std::swap(m_hotbarItems[sourceSlot], m_hotbarItems[targetSlot]);
    refreshHotbarUI();
    return true;
}

void HudController::clearHotbarItem(size_t slotIndex) {
    if (slotIndex >= HOTBAR_SLOT_COUNT) {
        return;
    }

    m_hotbarItems[slotIndex] = VoidLight::ResourceHandle{};
    refreshHotbarUI();
}

VoidLight::ResourceHandle HudController::getHotbarItem(size_t slotIndex) const {
    if (slotIndex >= HOTBAR_SLOT_COUNT) {
        return VoidLight::ResourceHandle{};
    }

    return m_hotbarItems[slotIndex];
}

void HudController::refreshHotbarUI() {
    if (!m_hotbarUICreated) {
        return;
    }

    auto& ui = UIManager::Instance();
    auto player = mp_player.lock();
    const uint32_t inventoryIndex = player ? player->getInventoryIndex() : INVALID_INVENTORY_INDEX;
    auto& edm = EntityDataManager::Instance();
    const auto& rtm = ResourceTemplateManager::Instance();

    for (size_t i = 0; i < HOTBAR_SLOT_COUNT; ++i) {
        const std::string iconComponentId = hotbarIconId(i);
        const std::string countComponentId = hotbarCountId(i);
        const VoidLight::ResourceHandle handle = m_hotbarItems[i];

        if (!handle.isValid()) {
            ui.setImageSource(iconComponentId, TextureSource{});
            ui.setText(countComponentId, "");
            continue;
        }

        ui.setImageSource(iconComponentId, rtm.getIconTextureSource(handle));

        const int quantity =
            getHotbarDisplayQuantity(edm, player, inventoryIndex, handle);
        ui.setText(countComponentId, std::format("{}", quantity));
    }
}

void HudController::applyHotbarSelectionStyling() {
    if (!m_hotbarUICreated) {
        return;
    }

    UIStyle defaultStyle;
    defaultStyle.backgroundColor = {.r = 20, .g = 24, .b = 30, .a = 190};
    defaultStyle.borderColor = {.r = 95, .g = 115, .b = 135, .a = 210};
    // Hover/press match background — hotbar selection is owned by us, not by
    // UIManager's interactive state, so the slot must not visually flinch on hover.
    defaultStyle.hoverColor = defaultStyle.backgroundColor;
    defaultStyle.pressedColor = defaultStyle.backgroundColor;
    defaultStyle.borderWidth = 1;
    defaultStyle.textAlign = UIAlignment::CENTER_CENTER;

    UIStyle selectedStyle = defaultStyle;
    selectedStyle.borderColor = {.r = 240, .g = 200, .b = 80, .a = 255};
    selectedStyle.borderWidth = 3;
    selectedStyle.backgroundColor = {.r = 40, .g = 44, .b = 52, .a = 210};
    selectedStyle.hoverColor = selectedStyle.backgroundColor;
    selectedStyle.pressedColor = selectedStyle.backgroundColor;

    auto& ui = UIManager::Instance();
    for (size_t i = 0; i < HOTBAR_SLOT_COUNT; ++i) {
        ui.setStyle(hotbarSlotId(i),
            (i == m_hotbarSelectedIndex) ? selectedStyle : defaultStyle);
    }
}

std::string HudController::hotbarSlotId(size_t i) {
    return std::format("hotbar_slot_{}", i);
}

std::string HudController::hotbarKeyLabelId(size_t i) {
    return std::format("hotbar_key_{}", i);
}

std::string HudController::hotbarIconId(size_t i) {
    return std::format("hotbar_icon_{}", i);
}

std::string HudController::hotbarCountId(size_t i) {
    return std::format("hotbar_count_{}", i);
}

std::string_view HudController::minimapCellId(int index) {
    if (index < 0 || index >= MINIMAP_CELL_COUNT) {
        return {};
    }
    return minimapCellIdStorage()[static_cast<size_t>(index)];
}

std::string_view HudController::minimapDotId(int index) {
    if (index < 0 || index >= MINIMAP_DOT_COUNT) {
        return {};
    }
    return minimapDotIdStorage()[static_cast<size_t>(index)];
}

std::string_view HudController::minimapMarkId(int index) {
    if (index < 0 || index >= MINIMAP_MARK_COUNT) {
        return {};
    }
    return minimapMarkIdStorage()[static_cast<size_t>(index)];
}
