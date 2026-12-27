/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "world/HarvestRespawn.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/Season.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "utils/FloatBits.hpp"
#include "world/HarvestCommit.hpp"
#include "world/WorldData.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr size_t DEPLETED_RESERVE = 256;
constexpr size_t SCARCE_RESERVE = 64;
// Indexed by Season: Spring, Summer, Fall, Winter. Rate multiplier; > 1
// refills sooner. Missing or invalid scale is 1.
constexpr std::array<float, 4> SEASON_RESPAWN_SCALE{1.0f, 2.0f, 1.0f, 0.5f};

float lookupSeasonRespawnScale(Season season) {
    const uint8_t index = static_cast<uint8_t>(season);
    if (index >= SEASON_RESPAWN_SCALE.size()) {
        return 1.0f;
    }
    const float scale = SEASON_RESPAWN_SCALE[index];
    if (!VoidLight::isFiniteFloat(scale) || scale <= 0.0f) {
        return 1.0f;
    }
    return scale;
}

struct DepletedNode {
    EntityHandle handle{};
    size_t staticIndex{0};
    int tileX{0};
    int tileY{0};
    VoidLight::ObstacleType obstacle{VoidLight::ObstacleType::NONE};
    VoidLight::ResourceHandle resource{};
};

struct ScarceCell {
    int32_t cellX{0};
    int32_t cellY{0};
    Vector2D center{};
};

std::vector<DepletedNode> g_depleted;
std::vector<ScarceCell> g_scarce;

void reserveOnce() {
    if (g_depleted.capacity() == 0) {
        g_depleted.reserve(DEPLETED_RESERVE);
    }
    if (g_scarce.capacity() == 0) {
        g_scarce.reserve(SCARCE_RESERVE);
    }
}

template <typename T>
void swapRemove(std::vector<T>& items, size_t index) {
    if (index + 1 < items.size()) {
        items[index] = std::move(items.back());
    }
    items.pop_back();
}

} // namespace

namespace VoidLight::HarvestRespawn {

float seasonRespawnScale(Season season) {
    return lookupSeasonRespawnScale(season);
}

float seasonRespawnScale() {
    return seasonRespawnScale(GameTimeManager::Instance().getSeason());
}

void tick(float deltaTime) {
    if (deltaTime <= 0.0f || EventManager::Instance().isGloballyPaused()) {
        return;
    }

    const float scale = seasonRespawnScale();
    auto& edm = EntityDataManager::Instance();
    auto& wrm = WorldResourceManager::Instance();
    bool restoredAny = false;

    for (size_t i = 0; i < g_depleted.size();) {
        const DepletedNode node = g_depleted[i];
        if (edm.getStaticHandle(node.staticIndex) != node.handle) {
            swapRemove(g_depleted, i);
            continue;
        }

        const auto& hot = edm.getStaticHotDataByIndex(node.staticIndex);
        HarvestableData& data = edm.getHarvestableData(hot.typeLocalIndex);
        if (!data.isDepleted) {
            swapRemove(g_depleted, i);
            continue;
        }

        const float remaining = data.currentRespawn - deltaTime * scale;
        if (remaining > 0.0f) {
            data.currentRespawn = remaining;
            ++i;
            continue;
        }

        edm.markHarvestableRestored(hot.typeLocalIndex);
        if (node.obstacle != VoidLight::ObstacleType::NONE) {
            WorldManager::Instance().restoreHarvestObstacle(
                node.tileX, node.tileY, node.obstacle, node.resource);
        }
        wrm.notifyHarvestableStateChanged();
        restoredAny = true;
        swapRemove(g_depleted, i);
    }

    if (!restoredAny) {
        return;
    }

    for (size_t i = 0; i < g_scarce.size();) {
        const size_t available = wrm.countAvailableHarvestablesInRadius(
            g_scarce[i].center, HarvestCommit::SCARCITY_RADIUS);
        if (available >= HarvestCommit::SCARCITY_THRESHOLD) {
            swapRemove(g_scarce, i);
            continue;
        }
        ++i;
    }
}

void clear() noexcept {
    g_depleted.clear();
    g_scarce.clear();
}

void trackDepleted(EntityHandle handle, size_t staticIndex) {
    auto& edm = EntityDataManager::Instance();
    if (handle.kind != EntityKind::Harvestable || staticIndex == SIZE_MAX ||
        edm.getStaticHandle(staticIndex) != handle) {
        return;
    }

    reserveOnce();

    const Vector2D position = edm.getStaticHotDataByIndex(staticIndex).transform.position;
    const int tileX = static_cast<int>(position.getX() / TILE_SIZE);
    const int tileY = static_cast<int>(position.getY() / TILE_SIZE);

    DepletedNode node;
    node.handle = handle;
    node.staticIndex = staticIndex;
    node.tileX = tileX;
    node.tileY = tileY;
    node.obstacle = VoidLight::ObstacleType::NONE;
    if (const auto tile = WorldManager::Instance().getTileCopyAt(tileX, tileY)) {
        node.obstacle = tile->obstacleType;
        node.resource = tile->resourceHandle;
    }
    g_depleted.push_back(node);
}

bool tryEnterScarce(const Vector2D& position) {
    reserveOnce();

    const int32_t cellX = static_cast<int32_t>(
        std::floor(position.getX() / HarvestCommit::SCARCITY_RADIUS));
    const int32_t cellY = static_cast<int32_t>(
        std::floor(position.getY() / HarvestCommit::SCARCITY_RADIUS));
    for (const ScarceCell& cell : g_scarce) {
        if (cell.cellX == cellX && cell.cellY == cellY) {
            return false;
        }
    }

    g_scarce.push_back(ScarceCell{cellX, cellY, position});
    return true;
}

void copyScarceAreas(std::vector<ScarceAreaRecord>& out) {
    out.clear();
    out.reserve(g_scarce.size());
    for (const ScarceCell& cell : g_scarce) {
        out.push_back(ScarceAreaRecord{cell.cellX, cell.cellY, cell.center});
    }
}

void copyDepletedSaveRecords(std::vector<HarvestableDepletionSaveRecord>& out) {
    out.clear();
    out.reserve(g_depleted.size());
    auto& edm = EntityDataManager::Instance();
    const auto& templates = ResourceTemplateManager::Instance();
    for (const DepletedNode& node : g_depleted) {
        if (edm.getStaticHandle(node.staticIndex) != node.handle) {
            continue;
        }
        const auto& hot = edm.getStaticHotDataByIndex(node.staticIndex);
        const HarvestableData& data = edm.getHarvestableData(hot.typeLocalIndex);
        if (!data.isDepleted) {
            continue;
        }
        const auto resource = templates.getResourceTemplate(data.yieldResource);
        if (!resource) {
            continue;
        }
        HarvestableDepletionSaveRecord record{};
        record.tileX = node.tileX;
        record.tileY = node.tileY;
        record.harvestType = static_cast<uint8_t>(data.harvestType);
        record.resourceId = resource->getId();
        record.remainingRespawn = data.currentRespawn;
        out.push_back(std::move(record));
    }
}

void restoreWorldHarvest(const WorldSaveBlob& blob, const std::string& currentWorldId) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }

    clear();
    reserveOnce();

    auto& edm = EntityDataManager::Instance();
    auto& wrm = WorldResourceManager::Instance();
    const auto& templates = ResourceTemplateManager::Instance();
    std::vector<size_t> harvestableIndices;
    wrm.copyHarvestableIndices(currentWorldId, harvestableIndices);

    for (const HarvestableDepletionSaveRecord& record : blob.harvestables) {
        EntityHandle match{};
        size_t matchIndex = SIZE_MAX;
        uint32_t typeLocalIndex = 0;
        for (size_t staticIndex : harvestableIndices) {
            const EntityHandle handle = edm.getStaticHandle(staticIndex);
            if (!handle.isValid() || handle.kind != EntityKind::Harvestable) {
                continue;
            }
            const auto& hot = edm.getStaticHotDataByIndex(staticIndex);
            const HarvestableData& data = edm.getHarvestableData(hot.typeLocalIndex);
            const int tileX = static_cast<int>(hot.transform.position.getX() / TILE_SIZE);
            const int tileY = static_cast<int>(hot.transform.position.getY() / TILE_SIZE);
            if (tileX != record.tileX || tileY != record.tileY ||
                static_cast<uint8_t>(data.harvestType) != record.harvestType) {
                continue;
            }
            const auto resource = templates.getResourceTemplate(data.yieldResource);
            if (!resource || resource->getId() != record.resourceId) {
                continue;
            }
            match = handle;
            matchIndex = staticIndex;
            typeLocalIndex = hot.typeLocalIndex;
            break;
        }
        if (!match.isValid() || matchIndex == SIZE_MAX) {
            continue;
        }

        edm.markHarvestableDepleted(typeLocalIndex);
        trackDepleted(match, matchIndex);
        edm.getHarvestableData(typeLocalIndex).currentRespawn = record.remainingRespawn;
        WorldManager::Instance().handleHarvestResource(
            static_cast<int>(match.getId()), record.tileX, record.tileY);
        wrm.notifyHarvestableStateChanged();
    }

    g_scarce.clear();
    g_scarce.reserve(std::max(g_scarce.capacity(), blob.scarceCells.size()));
    for (const ScarceCellSaveRecord& cell : blob.scarceCells) {
        g_scarce.push_back(ScarceCell{
            cell.cellX, cell.cellY, Vector2D(cell.centerX, cell.centerY)});
    }
}

} // namespace VoidLight::HarvestRespawn
