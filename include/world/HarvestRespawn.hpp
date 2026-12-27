/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef HARVEST_RESPAWN_HPP
#define HARVEST_RESPAWN_HPP

/**
 * @file HarvestRespawn.hpp
 * @brief Main-thread harvestable respawn timer and scarce-area cache
 *
 * Owns the depleted list and the edge-triggered scarcity cell cache.
 * WorldResourceManager::update schedules tick and stores no availability.
 * Tile writes go through WorldManager::restoreHarvestObstacle.
 * Main-thread only.
 */

#include "entities/EntityHandle.hpp"
#include "managers/SaveGameManager.hpp"
#include "managers/Season.hpp"
#include "utils/Vector2D.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace VoidLight::HarvestRespawn {

struct ScarceAreaRecord {
    int32_t cellX{0};
    int32_t cellY{0};
    Vector2D center{};
};

void tick(float deltaTime);
// Main thread. Rate multiplier from the authored season table; > 1 refills
// sooner. Missing or invalid scale is 1. Slice 65 reads this. Does not refill
// crop plots.
[[nodiscard]] float seasonRespawnScale(Season season);
[[nodiscard]] float seasonRespawnScale();
void clear() noexcept;
void trackDepleted(EntityHandle handle, size_t staticIndex);
[[nodiscard]] bool tryEnterScarce(const Vector2D& position);
// Main thread. Clears `out` first and copies the live scarce-cell record.
void copyScarceAreas(std::vector<ScarceAreaRecord>& out);
// Main thread. Clears `out` first and copies live depleted harvestable keys
// and remaining respawn times. Handles are not saved.
void copyDepletedSaveRecords(std::vector<HarvestableDepletionSaveRecord>& out);
// Main thread. Empty or mismatched worldId writes nothing. Matching restore
// clears the live lists, reattaches depleted nodes, writes remaining time,
// clears depleted obstacle tiles, and refills scarce cells.
void restoreWorldHarvest(const WorldSaveBlob& blob, const std::string& currentWorldId);

} // namespace VoidLight::HarvestRespawn

#endif // HARVEST_RESPAWN_HPP
