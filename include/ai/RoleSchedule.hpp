/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef ROLE_SCHEDULE_HPP
#define ROLE_SCHEDULE_HPP

#include "ai/BehaviorConfig.hpp"
#include "events/TimeEvent.hpp"
#include <array>
#include <cstddef>

namespace Behaviors {

/**
 * @brief Compact class schedule row copied from EDM ClassInfo at AI init.
 *
 * present is false when the class ships no table. suggested is the class
 * suggestedBehavior. byPeriod is Morning=0 .. Night=3.
 */
struct RoleScheduleTable {
    bool present{false};
    BehaviorType suggested{BehaviorType::None};
    std::array<BehaviorType, 4> byPeriod{
        BehaviorType::None, BehaviorType::None, BehaviorType::None, BehaviorType::None};
};

/**
 * @brief Rebuild the dense subtypeId schedule table (main thread, AI init).
 *
 * Walks the EDM class registry. After this returns the table is immutable
 * until the next rebuild. Workers read it.
 */
void rebuildRoleScheduleTables();

/**
 * @brief Effective home role for the published time period.
 *
 * Non-NPC, missing table, or a homeRole that no longer matches the class
 * suggestedBehavior returns the assign-time homeRole. An empty period slot
 * falls back to suggested.
 */
[[nodiscard]] BehaviorType scheduledHomeRole(size_t edmIndex, TimePeriod period);

/**
 * @brief Config restored for the scheduled home bias.
 *
 * When the bias equals assign-time homeRole, returns AIManager::getHomeConfig
 * so presets survive. Otherwise returns getDefaultConfig(bias).
 */
[[nodiscard]] VoidLight::BehaviorConfigData scheduledHomeConfig(size_t edmIndex,
    TimePeriod period);

} // namespace Behaviors

#endif // ROLE_SCHEDULE_HPP
