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
#include "utils/Vector2D.hpp"
#include <cstddef>

namespace VoidLight::HarvestRespawn {

void tick(float deltaTime);
void clear() noexcept;
void trackDepleted(EntityHandle handle, size_t staticIndex);
[[nodiscard]] bool tryEnterScarce(const Vector2D& position);

} // namespace VoidLight::HarvestRespawn

#endif // HARVEST_RESPAWN_HPP
