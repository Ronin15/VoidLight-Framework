/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "world/HarvestRespawn.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/HarvestCommit.hpp"
#include "world/WorldData.hpp"
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace {

constexpr size_t DEPLETED_RESERVE = 256;
constexpr size_t SCARCE_RESERVE = 64;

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

void tick(float deltaTime) {
    if (deltaTime <= 0.0f || EventManager::Instance().isGloballyPaused()) {
        return;
    }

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

        const float remaining = data.currentRespawn - deltaTime;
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

} // namespace VoidLight::HarvestRespawn
