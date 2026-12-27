/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef SEASON_HERD_HPP
#define SEASON_HERD_HPP

#include "managers/Season.hpp"
#include "utils/Vector2D.hpp"
#include <array>
#include <cstddef>

struct BehaviorContext;

namespace Behaviors {

/**
 * @brief Arrival radius for seasonal herd home on Active wander and coarse steps.
 */
inline constexpr float SEASON_HERD_ARRIVAL_RADIUS = 48.0f;

/**
 * @brief Compact animal-role season row copied from EDM AnimalRoleInfo at AI init.
 *
 * present is false when the role ships no "seasonHome" object. Offsets are
 * Spring=0 .. Winter=3 pixel shifts from that animal's live home anchor.
 */
struct SeasonHerdRoleRow {
    bool present{false};
    std::array<Vector2D, 4> seasonHomeOffset{};
};

/**
 * @brief Rebuild the dense subtypeId season-herd table (main thread, AI init).
 *
 * Walks the EDM animal-role registry. After this returns the table is
 * immutable until the next rebuild. Workers read it.
 */
void rebuildSeasonHerdRoleTables();

/**
 * @brief True when season owns herd home or wander bias for this animal.
 *
 * Requires Animal, a present table row, Idle/Wander/Guard, a non-zero offset
 * for the given season, combat/flee clear, and hunger clear. Humanoids,
 * monsters, and Pup never qualify. A missing row or a (0,0) offset means
 * no change.
 */
[[nodiscard]] bool seasonHerdOwns(size_t edmIndex, Season season);

/**
 * @brief Live herd home: behavior anchor plus the published-season offset.
 *
 * Guard uses assignedPosition, Idle uses originalPosition, Wander uses
 * homeAnchor. False when SeasonHerd does not own.
 */
[[nodiscard]] bool trySeasonHerdHome(size_t edmIndex, Season season, Vector2D& outHome);

/**
 * @brief Un-offset home written by Idle/Wander/Guard init.
 *
 * First spawn records the live pose. Later inits for the same handle reuse
 * that spawn/zero-offset home so a home-role return does not re-anchor at the
 * seasonal pose. Roles with no season row return the live pose.
 */
[[nodiscard]] Vector2D seasonHerdInitAnchor(size_t edmIndex);

/**
 * @brief Rebuild the un-offset home from a restored live pose.
 *
 * Call after persist restore has recreated the animal and the session clock
 * has been restored. Writes live pose minus offset[season] into the stored
 * home and the current Idle/Wander/Guard anchor. No-op without a season row.
 * Callers pass the restored clock season; they do not copy the offset row.
 */
void restoreSeasonHerdHome(size_t edmIndex, Season season);

/**
 * @brief Active Wander bias toward the live seasonal home.
 *
 * When SeasonHerd owns and the animal is outside the arrival radius, writes
 * currentDirection toward that home. Inside the radius, random wander resumes.
 */
[[nodiscard]] bool tryActiveSeasonHerdWander(BehaviorContext& ctx);

/**
 * @brief Keep Active seasonal wander inside the arrival radius of live home.
 *
 * Call every Active Wander tick after movement has started. When SeasonHerd
 * owns and the animal is outside the arrival radius, writes velocity toward
 * live home so a throttled wander coast cannot open a pup-follow gap.
 */
void keepActiveSeasonHerdHome(BehaviorContext& ctx);

/**
 * @brief Coarse Idle/Wander/Guard goal at the live seasonal home.
 *
 * Does not request a path. False when SeasonHerd does not own.
 */
[[nodiscard]] bool tryCoarseSeasonHerdGoal(size_t edmIndex, Vector2D& outGoal);

} // namespace Behaviors

#endif // SEASON_HERD_HPP
