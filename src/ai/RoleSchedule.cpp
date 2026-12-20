/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/RoleSchedule.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<Behaviors::RoleScheduleTable> s_tables;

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

} // namespace Behaviors
