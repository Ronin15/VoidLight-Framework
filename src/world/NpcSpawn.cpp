/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "world/NpcSpawn.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"

namespace VoidLight {

EntityHandle spawnNpc(const Vector2D& position,
    const std::string& race,
    const std::string& charClass,
    Sex sex,
    uint8_t factionOverride,
    const std::string& behaviorOverride) {
    auto& edm = EntityDataManager::Instance();
    EntityHandle handle = edm.createNPCWithRaceClass(
        position, race, charClass, sex, factionOverride);
    if (!handle.isValid()) {
        return handle;
    }

    const size_t index = edm.getIndex(handle);
    if (index != SIZE_MAX) {
        ActorIdentitySpec spec{};
        spec.significance = ActorIdentity::SIGNIFICANCE_TRACKED;
        edm.storeActorIdentity(index, spec);
    }

    if (behaviorOverride.empty()) {
        return handle;
    }

    AIManager::Instance().assignBehavior(handle, behaviorOverride);
    return handle;
}

EntityHandle spawnMonster(const Vector2D& position,
    const std::string& monsterType,
    const std::string& variant,
    Sex sex,
    uint8_t factionOverride) {
    auto& edm = EntityDataManager::Instance();
    EntityHandle handle = edm.createMonster(
        position, monsterType, variant, sex, factionOverride);
    if (!handle.isValid()) {
        return handle;
    }

    const size_t index = edm.getIndex(handle);
    if (index != SIZE_MAX) {
        ActorIdentitySpec spec{};
        spec.significance = ActorIdentity::SIGNIFICANCE_TRACKED;
        edm.storeActorIdentity(index, spec);
    }
    return handle;
}

EntityHandle spawnAnimal(const Vector2D& position,
    const std::string& species,
    const std::string& role,
    Sex sex,
    uint8_t factionOverride) {
    auto& edm = EntityDataManager::Instance();
    EntityHandle handle = edm.createAnimal(
        position, species, role, sex, factionOverride);
    if (!handle.isValid()) {
        return handle;
    }

    const SpeciesInfo* info = edm.getSpeciesInfo(species);
    if (info != nullptr && info->predator) {
        const size_t index = edm.getIndex(handle);
        if (index != SIZE_MAX) {
            ActorIdentitySpec spec{};
            spec.significance = ActorIdentity::SIGNIFICANCE_TRACKED;
            edm.storeActorIdentity(index, spec);
        }
    }
    return handle;
}

}
