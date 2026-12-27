/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef ROLE_SCHEDULE_HPP
#define ROLE_SCHEDULE_HPP

#include "ai/BehaviorConfig.hpp"
#include "events/TimeEvent.hpp"
#include "utils/Vector2D.hpp"
#include <array>
#include <cstddef>

struct BehaviorContext;

namespace Behaviors {

/**
 * @brief Authored weather-column bias. Missing weather keys leave None.
 */
enum class ScheduleWeatherBias : uint8_t {
    None = 0,
    Shelter = 1
};

inline constexpr float SHELTER_ARRIVAL_RADIUS = 48.0f;

/**
 * @brief Compact class schedule row copied from EDM ClassInfo at AI init.
 *
 * present is false when the class ships no table. suggested is the class
 * suggestedBehavior. byPeriod is Morning=0 .. Night=3. hasWeatherColumn is
 * false when the class authors no weather keys; byWeather is Clear=0 .. Custom=7.
 */
struct RoleScheduleTable {
    bool present{false};
    bool hasWeatherColumn{false};
    BehaviorType suggested{BehaviorType::None};
    std::array<BehaviorType, 4> byPeriod{
        BehaviorType::None, BehaviorType::None, BehaviorType::None, BehaviorType::None};
    std::array<ScheduleWeatherBias, 8> byWeather{};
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

/**
 * @brief True when the weather column owns shelter for this NPC.
 *
 * weather is the published value. Requires NPC, a present table, homeRole
 * still equal to suggested, a weather column, Shelter for that weather,
 * Idle or Wander, and combat/flee clear. Hunger and scarcity, including the
 * scarcity arrival hold, stay with the CreatureNeed motive owners.
 */
[[nodiscard]] bool scheduleShelterOwns(size_t edmIndex, WeatherType weather);

/**
 * @brief Active shelter walk. Paths to the nearest published walkable point.
 *
 * Returns true when shelter owns the walk or the arrival hold.
 */
[[nodiscard]] bool tryActiveShelterTravel(BehaviorContext& ctx);

/**
 * @brief Coarse shelter goal. Writes the nearest published settlement center.
 *
 * Does not request a path. Returns false when shelter does not own or the
 * settlement publish is empty.
 */
[[nodiscard]] bool tryCoarseShelterTravel(size_t index, Vector2D& outGoal);

/**
 * @brief Restore a merchant Idle anchor to need.home when shelter no longer owns.
 */
void releaseShelterAnchor(size_t edmIndex);

} // namespace Behaviors

#endif // ROLE_SCHEDULE_HPP
