/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/KinFollow.hpp"
#include "ai/BehaviorConfig.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/internal/AISpatialGrid.hpp"
#include "entities/EntityHandle.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct KinFollowRoleBits {
    bool suggestedFollow{false};
    bool leader{false};
};

std::vector<KinFollowRoleBits> s_roleBits;

constexpr float FOLLOW_DISTANCE_DEFAULT = 100.0f;

[[nodiscard]] bool onKinFollowClock(EntityDataManager& edm, size_t index) {
    const auto& hot = edm.getHotDataByIndex(index);
    if (hot.tier == SimulationTier::Active || hot.tier == SimulationTier::Background) {
        return true;
    }
    return hot.tier == SimulationTier::Hibernated && edm.isTrackedActor(index);
}

[[nodiscard]] bool isLeaderRole(const CharacterData& character) {
    if (character.category != CreatureCategory::Animal) {
        return false;
    }
    if (character.subtypeId >= s_roleBits.size()) {
        return false;
    }
    return s_roleBits[character.subtypeId].leader;
}

[[nodiscard]] bool leaderStillValid(EntityDataManager& edm, size_t pupIndex,
    EntityHandle leader, const CharacterData& pupChar, const Vector2D& pupPos) {
    if (!leader.isValid()) {
        return false;
    }
    const size_t leaderIndex = edm.getIndex(leader);
    if (leaderIndex == SIZE_MAX || leaderIndex == pupIndex) {
        return false;
    }
    const auto& leaderHot = edm.getHotDataByIndex(leaderIndex);
    if (!leaderHot.isAlive()) {
        return false;
    }
    const CharacterData& leaderChar = edm.getCharacterDataByIndex(leaderIndex);
    if (leaderChar.category != CreatureCategory::Animal ||
        leaderChar.typeId != pupChar.typeId || !isLeaderRole(leaderChar)) {
        return false;
    }
    return Vector2D::distanceSquared(pupPos, leaderHot.transform.position) <=
        Behaviors::KIN_FOLLOW_BIND_RADIUS * Behaviors::KIN_FOLLOW_BIND_RADIUS;
}

[[nodiscard]] size_t scanNearestLeader(EntityDataManager& edm, size_t pupIndex,
    const CharacterData& pupChar, const Vector2D& pupPos, bool scanLiveHerd) {
    size_t nearest = SIZE_MAX;
    float nearestDistSq = std::numeric_limits<float>::max();
    auto consider = [&](const AISpatialGrid::Entry& entry) {
        const size_t candidate = entry.edmIndex;
        if (candidate == pupIndex) {
            return;
        }
        const auto& hot = edm.getHotDataByIndex(candidate);
        if (!hot.isAlive()) {
            return;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(candidate);
        if (character.category != CreatureCategory::Animal ||
            character.typeId != pupChar.typeId || !isLeaderRole(character)) {
            return;
        }
        const float distSq = Vector2D::distanceSquared(pupPos, entry.position);
        if (distSq < nearestDistSq ||
            (distSq == nearestDistSq && candidate < nearest)) {
            nearestDistSq = distSq;
            nearest = candidate;
        }
    };

    auto& ai = AIManager::Instance();
    // Spawn and restore bind on the main thread before the next publish.
    // m_publishedNpcValid is publish-to-publish: destroy does not clear a
    // reused slot's bit, and the non-empty grid still holds last frame's
    // entries. Walk live registered NPCs on that path. Tick and coarse bind
    // run after publish and use the published grid.
    if (scanLiveHerd) {
        ai.walkLiveNpcInRadius(pupPos, Behaviors::KIN_FOLLOW_BIND_RADIUS, consider);
    } else {
        ai.walkPublishedNpcInRadius(pupPos, Behaviors::KIN_FOLLOW_BIND_RADIUS, consider);
    }
    return nearest;
}

[[nodiscard]] float followDistanceOf(EntityDataManager& edm, size_t edmIndex) {
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    if (ref.type == BehaviorType::Follow) {
        return edm.getFollowConfig(ref.index).followDistance;
    }
    return FOLLOW_DISTANCE_DEFAULT;
}

} // namespace

namespace Behaviors {

void rebuildKinFollowRoleTables() {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        s_roleBits.clear();
        return;
    }
    size_t count = 0;
    for (uint32_t id = 0; id < 256; ++id) {
        if (!edm.getAnimalRoleName(id).empty()) {
            count = static_cast<size_t>(id) + 1;
        }
    }

    s_roleBits.assign(count, KinFollowRoleBits{});
    for (uint32_t id = 0; id < count; ++id) {
        const std::string_view roleName = edm.getAnimalRoleName(id);
        if (roleName.empty()) {
            continue;
        }
        const AnimalRoleInfo* info = edm.getAnimalRoleInfo(std::string(roleName));
        if (!info) {
            continue;
        }
        KinFollowRoleBits& row = s_roleBits[id];
        row.suggestedFollow = info->suggestedBehavior == "Follow";
        row.leader = roleName == "Adult" || roleName == "Alpha";
    }
}

bool kinFollowEligible(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized() || edmIndex >= edm.getHotDataArray().size()) {
        return false;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Animal) {
        return false;
    }
    if (character.homeRole != static_cast<uint8_t>(BehaviorType::Follow)) {
        return false;
    }
    if (character.subtypeId >= s_roleBits.size()) {
        return false;
    }
    return s_roleBits[character.subtypeId].suggestedFollow;
}

bool bindKinFollow(size_t edmIndex, bool scanLiveHerd) {
    if (!kinFollowEligible(edmIndex)) {
        return false;
    }

    auto& edm = EntityDataManager::Instance();
    if (!onKinFollowClock(edm, edmIndex) || !edm.hasMemoryData(edmIndex)) {
        return false;
    }
    if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
        return false;
    }

    const CharacterData& pupChar = edm.getCharacterDataByIndex(edmIndex);
    const Vector2D pupPos = edm.getHotDataByIndex(edmIndex).transform.position;
    NPCMemoryData& memory = edm.getMemoryData(edmIndex);

    size_t leaderIndex = SIZE_MAX;
    if (leaderStillValid(edm, edmIndex, memory.lastTarget, pupChar, pupPos)) {
        leaderIndex = edm.getIndex(memory.lastTarget);
    } else {
        leaderIndex = scanNearestLeader(edm, edmIndex, pupChar, pupPos, scanLiveHerd);
    }

    const BehaviorType currentType = edm.getBehaviorConfigRef(edmIndex).type;
    if (leaderIndex != SIZE_MAX) {
        memory.lastTarget = edm.getHandle(leaderIndex);
        if (currentType != BehaviorType::Follow) {
            switchBehavior(edmIndex, BehaviorType::Follow);
            return true;
        }
        return false;
    }

    memory.lastTarget = EntityHandle{};
    if (currentType != BehaviorType::Wander) {
        switchBehavior(edmIndex, BehaviorType::Wander);
        return true;
    }
    return false;
}

bool tryCoarseKinFollowGoal(size_t edmIndex, Vector2D& outGoal) {
    if (!kinFollowEligible(edmIndex)) {
        return false;
    }

    (void)bindKinFollow(edmIndex);

    auto& edm = EntityDataManager::Instance();
    if (!edm.hasMemoryData(edmIndex)) {
        return false;
    }
    const EntityHandle leader = edm.getMemoryData(edmIndex).lastTarget;
    if (!leader.isValid()) {
        return false;
    }
    const size_t leaderIndex = edm.getIndex(leader);
    if (leaderIndex == SIZE_MAX || !edm.getHotDataByIndex(leaderIndex).isAlive()) {
        return false;
    }

    const Vector2D pupPos = edm.getHotDataByIndex(edmIndex).transform.position;
    const Vector2D leaderPos = edm.getHotDataByIndex(leaderIndex).transform.position;
    const float followDistance = followDistanceOf(edm, edmIndex);
    const Vector2D toLeader = leaderPos - pupPos;
    const float distance = toLeader.length();
    if (distance <= followDistance || distance <= 0.0001f) {
        outGoal = pupPos;
        return true;
    }

    const Vector2D direction = toLeader / distance;
    outGoal = leaderPos - direction * followDistance;
    return true;
}

} // namespace Behaviors
