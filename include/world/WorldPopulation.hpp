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

// Main thread. Ticks breeding cooldowns, asks Breeding for one birth, refuses
// when populated count plus pupsPerBirth exceeds the 256 cap, then calls
// createAnimal for each pup on the request.
void tickBreeding(const std::string& worldId, float deltaSeconds);

// Main thread. Walks live tracked ActorIdentity owners and destroyed tracked
// dead-id snapshots. Clears records and keeps capacity.
void captureTrackedActors(const std::string& worldId, TrackedActorSaveBlob& out);

// Main thread, once, before populate. Clears then fills outHandles.
// Empty blob.worldId or a mismatch with currentWorldId restores nothing.
void restoreTrackedActors(const TrackedActorSaveBlob& blob,
    const std::string& currentWorldId,
    std::vector<EntityHandle>& outHandles);

// Main thread. Walks live anonymous animals. Clears herds and keeps capacity.
void captureAnonymousHerds(const std::string& worldId, WorldSaveBlob& out);

// Main thread. Fills worldId, versions, config, harvest records, scarce cells,
// and herds into the caller blob. If no world is loaded, config is left default.
void captureWorldSave(const std::string& worldId, WorldSaveBlob& out);

// Main thread, after restoreTrackedActors. Appends to inOutHandles.
// Empty blob.worldId or a mismatch with currentWorldId restores nothing.
void restoreAnonymousHerds(const WorldSaveBlob& blob,
    const std::string& currentWorldId,
    std::vector<EntityHandle>& inOutHandles);

// Main thread. Reuses the caller blob. Walks the player pack and living
// tracked inventories. Anonymous creatures, dead tracked records, and
// container inventories are omitted.
void captureInventories(const std::string& worldId, uint32_t playerInventoryIndex,
    InventorySaveBlob& out);

// Main thread, after restoreTrackedActors. Empty blob.worldId or a mismatch
// with currentWorldId restores nothing.
void restoreTrackedInventories(const InventorySaveBlob& blob,
    const std::string& currentWorldId);

// Main thread, after Player::initializeInventory. Empty worldId, mismatch, or
// hasPlayer == 0 leaves the starter seed.
void restorePlayerInventory(const InventorySaveBlob& blob,
    const std::string& currentWorldId, uint32_t playerInventoryIndex);

// Main thread. Reuses the caller blob. Living tracked actors and the live
// player. Dead tracked records and anonymous herds are omitted.
void captureHealth(const std::string& worldId, HealthSaveBlob& out);

// Main thread, after restoreTrackedActors. Empty blob.worldId or a mismatch
// with currentWorldId restores nothing. Missing or dead actors are skipped.
void restoreTrackedHealth(const HealthSaveBlob& blob,
    const std::string& currentWorldId);

// Main thread, after Player construct. hasPlayer == 1 writes player health.
// worldId mismatch still applies.
void restorePlayerHealth(const HealthSaveBlob& blob, EntityHandle playerHandle);

// Main thread. Reuses the caller blob. Living tracked CreatureCategory::NPC
// only. Wildlife, dead tracked records, and anonymous creatures are omitted.
void captureTrackedMemories(const std::string& worldId, TrackedMemorySaveBlob& out);

// Main thread, after the live player handle exists. Empty blob.worldId or a
// mismatch with currentWorldId restores nothing. Missing, dead, or non-NPC
// ids are skipped. Subject keys rebind to live handles.
void restoreTrackedMemories(const TrackedMemorySaveBlob& blob,
    const std::string& currentWorldId, EntityHandle playerHandle);

}

#endif
