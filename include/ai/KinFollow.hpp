/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef KIN_FOLLOW_HPP
#define KIN_FOLLOW_HPP

#include "utils/Vector2D.hpp"
#include <cstddef>

namespace Behaviors {

/**
 * @brief Bind radius for a kin-follow pup acquiring an Adult or Alpha.
 *
 * Larger than Follow followDistance (100) and witness/engage (250) so a pup
 * can acquire a nearby adult; smaller than one wilderness block (2048 px).
 */
inline constexpr float KIN_FOLLOW_BIND_RADIUS = 512.0f;

/**
 * @brief Rebuild the dense animal-role kin-follow table (main thread, AI init).
 *
 * Walks the EDM animal-role registry. After this returns the table is
 * immutable until the next rebuild. Workers read it.
 */
void rebuildKinFollowRoleTables();

/**
 * @brief True when this entity is a kin-follow pup.
 *
 * Animal, assign-time homeRole Follow, and that role's authored
 * suggestedBehavior is Follow. Humanoids and monsters never qualify.
 */
[[nodiscard]] bool kinFollowEligible(size_t edmIndex);

/**
 * @brief Keep, retarget, or Wander-fallback a kin-follow pup.
 *
 * Bind only on the Active, Background, or Hibernated-and-tracked clock.
 * Writes the pup's own lastTarget. Enqueues Follow or Wander through
 * switchBehavior. Never writes homeRole. Returns whether a transition
 * was enqueued.
 *
 * scanLiveHerd is the spawn/restore path: main thread, before the next
 * publish. Walk live registered NPCs so a reused slot cannot scan a stale
 * published grid. Tick and coarse bind leave it false and use the
 * published grid after publishCoarseFrameCaches.
 */
bool bindKinFollow(size_t edmIndex, bool scanLiveHerd = false);

/**
 * @brief Coarse follow offset for an eligible pup.
 *
 * Repairs the leader if needed, then writes the follow-distance offset
 * from the live leader position. False when there is no leader.
 */
[[nodiscard]] bool tryCoarseKinFollowGoal(size_t edmIndex, Vector2D& outGoal);

} // namespace Behaviors

#endif // KIN_FOLLOW_HPP
