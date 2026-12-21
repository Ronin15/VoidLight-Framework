/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef WORLD_POPULATION_HPP
#define WORLD_POPULATION_HPP

#include "entities/EntityHandle.hpp"
#include "managers/SaveGameManager.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace VoidLight {

struct WorldData;

struct WorldPopulation {
    static constexpr uint32_t MAX_POPULATED_NPCS_PER_WORLD = 256;
    static constexpr uint32_t MAX_WILDERNESS_NPCS_PER_WORLD = 32;
    static constexpr uint32_t MAX_WILDERNESS_ANIMALS_PER_WORLD = 32;
    static constexpr uint32_t MAX_WILDERNESS_MONSTERS_PER_WORLD = 16;
    static constexpr int WILDERNESS_BLOCK_TILES = 64;
    static void populate(const WorldData& world, std::vector<EntityHandle>& outHandles,
        bool matchingWorldRestore = false);
};

// Main thread. Walks live tracked ActorIdentity owners and destroyed tracked
// dead-id snapshots, and fills a save blob.
[[nodiscard]] TrackedActorSaveBlob captureTrackedActors(const std::string& worldId);

// Main thread, once, before populate. Clears then fills outHandles.
// Empty blob.worldId or a mismatch with currentWorldId restores nothing.
void restoreTrackedActors(const TrackedActorSaveBlob& blob,
    const std::string& currentWorldId,
    std::vector<EntityHandle>& outHandles);

// Main thread. Walks live anonymous animals and fills herd records.
[[nodiscard]] WorldSaveBlob captureAnonymousHerds(const std::string& worldId);

// Main thread, after restoreTrackedActors. Appends to inOutHandles.
// Empty blob.worldId or a mismatch with currentWorldId restores nothing.
void restoreAnonymousHerds(const WorldSaveBlob& blob,
    const std::string& currentWorldId,
    std::vector<EntityHandle>& inOutHandles);

}

#endif
