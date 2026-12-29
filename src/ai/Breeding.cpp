/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/Breeding.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/Season.hpp"
#include "utils/FloatBits.hpp"
#include <bit>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<Behaviors::BreedingSpeciesRow> s_rows;

[[nodiscard]] uint8_t seasonBit(Season season) {
    switch (season) {
        case Season::Spring:
            return 1;
        case Season::Summer:
            return 2;
        case Season::Fall:
            return 4;
        case Season::Winter:
            return 8;
    }
    return 0;
}

[[nodiscard]] const Behaviors::BreedingSpeciesRow* rowForAnimal(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized() || edmIndex >= edm.getHotDataArray().size()) {
        return nullptr;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Animal) {
        return nullptr;
    }
    if (character.typeId >= s_rows.size()) {
        return nullptr;
    }
    const Behaviors::BreedingSpeciesRow& row = s_rows[character.typeId];
    if (!row.present) {
        return nullptr;
    }
    return &row;
}

[[nodiscard]] bool parentRoleAllowed(const Behaviors::BreedingSpeciesRow& row, uint8_t subtypeId) {
    for (uint8_t i = 0; i < row.parentRoleCount; ++i) {
        if (row.parentRoleIds[i] == subtypeId) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool breedingFed(size_t edmIndex, const Behaviors::BreedingSpeciesRow& row) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.hasNpcNeed(edmIndex)) {
        return true;
    }
    return edm.getNpcNeedPressure(edmIndex) < row.fedPressureMax;
}

[[nodiscard]] bool seasonAllows(const Behaviors::BreedingSpeciesRow& row) {
    if (!row.hasSeasonMask) {
        return true;
    }
    return (row.seasonMask & seasonBit(AIManager::Instance().getPublishedSeason())) != 0;
}

[[nodiscard]] bool eligibleParent(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized() || edmIndex >= edm.getHotDataArray().size()) {
        return false;
    }
    const EntityHandle handle = edm.getHandle(edmIndex);
    if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
        return false;
    }
    if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
        return false;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Animal) {
        return false;
    }
    const Behaviors::BreedingSpeciesRow* row = rowForAnimal(edmIndex);
    if (row == nullptr) {
        return false;
    }
    if (!parentRoleAllowed(*row, character.subtypeId)) {
        return false;
    }
    if (!breedingFed(edmIndex, *row)) {
        return false;
    }
    if (Behaviors::breedingCooldownRemaining(edmIndex) > 0.0f) {
        return false;
    }
    return seasonAllows(*row);
}

} // namespace

namespace Behaviors {

void rebuildBreedingSpeciesTables() {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        s_rows.clear();
        return;
    }

    const auto& speciesIds = edm.getSpeciesIds();
    s_rows.assign(speciesIds.size(), BreedingSpeciesRow{});
    for (uint32_t id = 0; id < speciesIds.size(); ++id) {
        const SpeciesInfo* info = edm.getSpeciesInfoById(id);
        if (info == nullptr || !info->hasBreedingRow) {
            continue;
        }
        BreedingSpeciesRow& row = s_rows[id];
        row.present = true;
        row.pupRole = info->breedingPupRole.empty() ? "Pup" : info->breedingPupRole;
        row.pairRadius = info->breedingPairRadius;
        row.cooldownSeconds = info->breedingCooldownSeconds;
        row.pupsPerBirth = info->breedingPupsPerBirth == 0 ? BREEDING_DEFAULT_PUPS_PER_BIRTH
                                                           : info->breedingPupsPerBirth;
        row.hasSeasonMask = info->hasBreedingSeasonMask;
        row.seasonMask = info->breedingSeasonMask;
        row.fedPressureMax = info->hasBreedingFedMax ? info->breedingFedMax : BREEDING_FED_PRESSURE_MAX;
        row.parentRoleCount = 0;
        for (const std::string& roleName : info->breedingParentRoles) {
            if (row.parentRoleCount >= row.parentRoleIds.size()) {
                break;
            }
            const AnimalRoleInfo* role = edm.getAnimalRoleInfo(roleName);
            if (role == nullptr) {
                continue;
            }
            for (uint32_t roleId = 0; roleId < 256; ++roleId) {
                if (edm.getAnimalRoleName(roleId) == roleName) {
                    row.parentRoleIds[row.parentRoleCount++] = static_cast<uint8_t>(roleId);
                    break;
                }
            }
        }
    }
}

void tickBreedingCooldowns(float deltaSeconds) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized() || deltaSeconds <= 0.0f) {
        return;
    }
    auto& sidecar = edm.breedingCooldownSidecar();
    for (size_t i = sidecar.activeCount(); i > 0; --i) {
        const size_t slot = i - 1;
        auto dense = sidecar.dense();
        auto owners = sidecar.owners();
        dense[slot].remaining -= deltaSeconds;
        if (dense[slot].remaining <= 0.0f) {
            sidecar.remove(owners[slot]);
        }
    }
}

bool tryCommitBirth(BirthRequest& out) {
    out = BirthRequest{};
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    if (!edm.isInitialized() || !ai.isInitialized()) {
        return false;
    }

    const auto npcSpan = edm.getIndicesByKind(EntityKind::NPC);
    for (size_t parentA : npcSpan) {
        if (!eligibleParent(parentA)) {
            continue;
        }
        const CharacterData& charA = edm.getCharacterDataByIndex(parentA);
        const BreedingSpeciesRow* row = rowForAnimal(parentA);
        if (row == nullptr) {
            continue;
        }
        const Vector2D posA = edm.getTransformByIndex(parentA).position;
        size_t parentB = std::numeric_limits<size_t>::max();
        ai.walkLiveNpcInRadius(posA, row->pairRadius, [&](const auto& entry) {
            const size_t candidate = entry.edmIndex;
            if (candidate <= parentA || !eligibleParent(candidate)) {
                return;
            }
            const CharacterData& charB = edm.getCharacterDataByIndex(candidate);
            if (charB.typeId != charA.typeId) {
                return;
            }
            if (parentB == std::numeric_limits<size_t>::max() || candidate < parentB) {
                parentB = candidate;
            }
        });
        if (parentB == std::numeric_limits<size_t>::max()) {
            continue;
        }

        const std::string_view speciesName = edm.getSpeciesName(charA.typeId);
        if (speciesName.empty()) {
            continue;
        }
        out.species = std::string(speciesName);
        out.pupRole = row->pupRole;
        out.pose = posA;
        out.tracked = edm.hasActorIdentity(parentA) || edm.hasActorIdentity(parentB);
        out.parentA = parentA;
        out.parentB = parentB;
        out.cooldownSeconds = row->cooldownSeconds;
        out.pupsPerBirth = row->pupsPerBirth;
        return true;
    }
    return false;
}

float breedingCooldownRemaining(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        return 0.0f;
    }
    return edm.getBreedingCooldownRemaining(edmIndex);
}

void restoreBreedingCooldown(size_t edmIndex, float remaining) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        return;
    }
    if (!(remaining > 0.0f) || !VoidLight::isFiniteFloat(remaining)) {
        edm.removeBreedingCooldown(edmIndex);
        return;
    }
    edm.ensureBreedingCooldown(edmIndex).remaining = remaining;
}

void writeAnonymousBreedingCooldown(std::array<uint8_t, 16>& reserved, float remaining) {
    reserved[0] = 0;
    reserved[1] = 0;
    reserved[2] = 0;
    reserved[3] = 0;
    if (!(remaining > 0.0f) || !VoidLight::isFiniteFloat(remaining)) {
        return;
    }
    const uint32_t bits = std::bit_cast<uint32_t>(remaining);
    reserved[0] = static_cast<uint8_t>(bits & 0xFFu);
    reserved[1] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
    reserved[2] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
    reserved[3] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
}

float readAnonymousBreedingCooldown(const std::array<uint8_t, 16>& reserved) {
    const uint32_t bits = static_cast<uint32_t>(reserved[0]) |
        (static_cast<uint32_t>(reserved[1]) << 8) |
        (static_cast<uint32_t>(reserved[2]) << 16) |
        (static_cast<uint32_t>(reserved[3]) << 24);
    const float remaining = std::bit_cast<float>(bits);
    if (!(remaining > 0.0f) || !VoidLight::isFiniteFloat(remaining)) {
        return 0.0f;
    }
    return remaining;
}

} // namespace Behaviors
