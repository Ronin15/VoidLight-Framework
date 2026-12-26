/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/RoleSchedule.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/CreatureNeed.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/PathfinderManager.hpp"
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<Behaviors::RoleScheduleTable> s_tables;

constexpr float SHELTER_PATH_COOLDOWN = 5.0f;
constexpr float SHELTER_WAYPOINT_RADIUS = 32.0f;

[[nodiscard]] BehaviorType behaviorFromScheduleName(std::string_view name) {
    if (name == "Idle") {
        return BehaviorType::Idle;
    }
    if (name == "Wander") {
        return BehaviorType::Wander;
    }
    if (name == "Guard") {
        return BehaviorType::Guard;
    }
    if (name == "Patrol") {
        return BehaviorType::Patrol;
    }
    if (name == "Follow") {
        return BehaviorType::Follow;
    }
    if (name == "Chase") {
        return BehaviorType::Chase;
    }
    if (name == "Attack") {
        return BehaviorType::Attack;
    }
    if (name == "Flee") {
        return BehaviorType::Flee;
    }
    return BehaviorType::None;
}

[[nodiscard]] uint8_t periodIndex(TimePeriod period) {
    const auto index = static_cast<uint8_t>(period);
    if (index <= static_cast<uint8_t>(TimePeriod::Night)) {
        return index;
    }
    return static_cast<uint8_t>(TimePeriod::Day);
}

[[nodiscard]] uint8_t weatherIndex(WeatherType weather) {
    const auto index = static_cast<uint8_t>(weather);
    if (index <= static_cast<uint8_t>(WeatherType::Custom)) {
        return index;
    }
    return static_cast<uint8_t>(WeatherType::Clear);
}

[[nodiscard]] const Behaviors::RoleScheduleTable* tableForNpc(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::NPC) {
        return nullptr;
    }
    if (character.subtypeId >= s_tables.size()) {
        return nullptr;
    }
    const Behaviors::RoleScheduleTable& row = s_tables[character.subtypeId];
    const BehaviorType homeRole = static_cast<BehaviorType>(character.homeRole);
    if (!row.present || homeRole != row.suggested) {
        return nullptr;
    }
    return &row;
}

[[nodiscard]] bool combatOrFleeOwnsShelter(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(edmIndex).type;
    if (current == BehaviorType::Flee || current == BehaviorType::Chase ||
        current == BehaviorType::Attack) {
        return true;
    }
    if (!edm.hasMemoryData(edmIndex)) {
        return false;
    }
    const NPCMemoryData& memory = edm.getMemoryData(edmIndex);
    return memory.isValid() && memory.lastAttacker.isValid() && memory.lastCombatTime < 2.0f;
}

[[nodiscard]] bool pickNearestWalkable(const Vector2D& from,
    std::span<const Vector2D> walkables, Vector2D& outGoal) {
    if (walkables.empty()) {
        return false;
    }
    size_t bestIndex = 0;
    float bestDistSq = Vector2D::distanceSquared(from, walkables[0]);
    for (size_t i = 1; i < walkables.size(); ++i) {
        const float distSq = Vector2D::distanceSquared(from, walkables[i]);
        if (distSq < bestDistSq || (distSq == bestDistSq && i < bestIndex)) {
            bestDistSq = distSq;
            bestIndex = i;
        }
    }
    outGoal = walkables[bestIndex];
    return true;
}

[[nodiscard]] bool pickNearestSettlement(const Vector2D& from,
    std::span<const ScarcitySettlementCenter> settlements, Vector2D& outGoal) {
    bool found = false;
    float bestDistSq = std::numeric_limits<float>::max();
    uint32_t bestId = std::numeric_limits<uint32_t>::max();
    Vector2D best{};
    for (const ScarcitySettlementCenter& settlement : settlements) {
        const float distSq = Vector2D::distanceSquared(from, settlement.center);
        const bool better = !found || distSq < bestDistSq ||
            (distSq == bestDistSq && settlement.id < bestId);
        if (!better) {
            continue;
        }
        found = true;
        bestDistSq = distSq;
        bestId = settlement.id;
        best = settlement.center;
    }
    if (!found) {
        return false;
    }
    outGoal = best;
    return true;
}

void walkActiveTowardShelter(BehaviorContext& ctx, const Vector2D& target) {
    const float speed = ctx.sharedState.moveSpeed * ctx.envSnapshot.moveSpeedScale;
    const Vector2D currentPos = ctx.transform.position;
    if (ctx.pathData) {
        auto& pathData = *ctx.pathData;
        pathData.pathUpdateTimer += ctx.deltaTime;
        if (pathData.pathRequestCooldown > 0.0f) {
            pathData.pathRequestCooldown -= ctx.deltaTime;
        }
        const bool needsPath = !pathData.hasPath || pathData.navIndex >= pathData.pathLength ||
            pathData.pathUpdateTimer > SHELTER_PATH_COOLDOWN;
        if (needsPath && pathData.pathRequestCooldown <= 0.0f) {
            PathfinderManager::Instance().requestPathToEDM(ctx.edmIndex, currentPos, target,
                PathfinderManager::Priority::Normal);
            pathData.pathRequestCooldown = SHELTER_PATH_COOLDOWN;
        }
        if (pathData.isFollowingPath()) {
            Vector2D toWaypoint = pathData.currentWaypoint - currentPos;
            float dist = toWaypoint.length();
            if (dist < SHELTER_WAYPOINT_RADIUS) {
                EntityDataManager::Instance().advanceWaypointWithCache(ctx.edmIndex);
                pathData.lastNodeDistance = std::numeric_limits<float>::max();
                if (pathData.isFollowingPath()) {
                    toWaypoint = pathData.currentWaypoint - currentPos;
                    dist = toWaypoint.length();
                }
            }
            if (pathData.isFollowingPath() && dist > 0.001f) {
                ctx.transform.velocity = toWaypoint * (speed / dist);
                return;
            }
        }
    }

    const Vector2D toTarget = target - currentPos;
    const float dist = toTarget.length();
    ctx.transform.velocity = dist > 0.001f ? toTarget * (speed / dist) : Vector2D(0.0f, 0.0f);
}

void reanchorIdleAt(size_t edmIndex, const Vector2D& position) {
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    if (ref.type != BehaviorType::Idle) {
        return;
    }
    VoidLight::IdleStateData& idle = edm.getIdleState(ref.index);
    idle.originalPosition = position;
}

} // namespace

namespace Behaviors {

void rebuildRoleScheduleTables() {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        s_tables.clear();
        return;
    }
    size_t count = 0;
    for (uint32_t id = 0; id < 256; ++id) {
        if (!edm.getClassName(id).empty()) {
            count = static_cast<size_t>(id) + 1;
        }
    }

    s_tables.assign(count, RoleScheduleTable{});
    for (uint32_t id = 0; id < count; ++id) {
        const std::string_view className = edm.getClassName(id);
        if (className.empty()) {
            continue;
        }
        const ClassInfo* info = edm.getClassInfo(std::string(className));
        if (!info || !info->hasSchedule) {
            continue;
        }
        RoleScheduleTable& row = s_tables[id];
        row.present = true;
        row.suggested = behaviorFromScheduleName(info->suggestedBehavior);
        row.byPeriod = info->scheduleByPeriod;
        row.hasWeatherColumn = info->hasWeatherColumn;
        row.byWeather = info->scheduleByWeather;
    }
}

BehaviorType scheduledHomeRole(size_t edmIndex, TimePeriod period) {
    auto& edm = EntityDataManager::Instance();
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    const BehaviorType homeRole = static_cast<BehaviorType>(character.homeRole);
    if (character.category != CreatureCategory::NPC) {
        return homeRole;
    }
    if (character.subtypeId >= s_tables.size()) {
        return homeRole;
    }
    const RoleScheduleTable& row = s_tables[character.subtypeId];
    if (!row.present || homeRole != row.suggested) {
        return homeRole;
    }
    const BehaviorType slot = row.byPeriod[periodIndex(period)];
    return slot == BehaviorType::None ? row.suggested : slot;
}

VoidLight::BehaviorConfigData scheduledHomeConfig(size_t edmIndex, TimePeriod period) {
    auto& edm = EntityDataManager::Instance();
    const BehaviorType homeRole =
        static_cast<BehaviorType>(edm.getCharacterDataByIndex(edmIndex).homeRole);
    const BehaviorType bias = scheduledHomeRole(edmIndex, period);
    if (bias == homeRole) {
        return AIManager::Instance().getHomeConfig(edmIndex);
    }
    return getDefaultConfig(bias);
}

bool scheduleShelterOwns(size_t edmIndex, WeatherType weather) {
    const RoleScheduleTable* row = tableForNpc(edmIndex);
    if (!row || !row->hasWeatherColumn) {
        return false;
    }
    if (row->byWeather[weatherIndex(weather)] != ScheduleWeatherBias::Shelter) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(edmIndex).type;
    if (current != BehaviorType::Idle && current != BehaviorType::Wander) {
        return false;
    }
    if (combatOrFleeOwnsShelter(edmIndex) || Behaviors::hungerOwnsMotive(edmIndex) ||
        Behaviors::scarcityOwnsMotive(edmIndex)) {
        return false;
    }
    return true;
}

bool tryActiveShelterTravel(BehaviorContext& ctx) {
    if (!scheduleShelterOwns(ctx.edmIndex, ctx.publishedWeather)) {
        return false;
    }
    if (scarcityTravelOwns(ctx)) {
        return false;
    }
    Vector2D goal{};
    if (!pickNearestWalkable(ctx.transform.position, ctx.shelterWalkables, goal)) {
        return false;
    }
    if (Vector2D::distance(ctx.transform.position, goal) <= SHELTER_ARRIVAL_RADIUS) {
        ctx.transform.velocity = Vector2D(0.0f, 0.0f);
        reanchorIdleAt(ctx.edmIndex, ctx.transform.position);
        return true;
    }
    walkActiveTowardShelter(ctx, goal);
    return true;
}

bool tryCoarseShelterTravel(size_t index, Vector2D& outGoal) {
    auto& ai = AIManager::Instance();
    if (!scheduleShelterOwns(index, ai.getPublishedWeather())) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    const Vector2D position = edm.getTransformByIndex(index).position;
    return pickNearestSettlement(position, ai.getPublishedSettlementCenters(), outGoal);
}

void releaseShelterAnchor(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (scheduleShelterOwns(edmIndex, AIManager::Instance().getPublishedWeather())) {
        return;
    }
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    if (ref.type != BehaviorType::Idle) {
        return;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (!character.isMerchant()) {
        return;
    }
    const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex));
    if (!need || !merchantIdleAnchorsToHome(*need)) {
        return;
    }
    VoidLight::IdleStateData& idle = edm.getIdleState(ref.index);
    idle.originalPosition = need->home;
}

} // namespace Behaviors
