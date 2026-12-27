/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef CREATURE_NEED_HPP
#define CREATURE_NEED_HPP

#include "ai/BehaviorConfig.hpp"
#include "entities/EntityHandle.hpp"
#include "managers/EntityDataTypes.hpp"
#include "utils/Vector2D.hpp"
#include "world/HarvestCommit.hpp"
#include "world/HarvestRespawn.hpp"
#include "world/WorldData.hpp"
#include <cstddef>
#include <span>

struct BehaviorContext;

namespace Behaviors {

inline constexpr float NEED_PRESSURE_PER_SECOND = 1.0f / 180.0f;
inline constexpr float FORAGE_ENTER_THRESHOLD = 0.7f;
inline constexpr float FORAGE_RETRY_COOLDOWN = 15.0f;
inline constexpr uint8_t FORAGE_MAX_BACKOFF_SHIFT = 4;
inline constexpr float FORAGE_STALL_REACH = 1.5f * VoidLight::HarvestCommit::HARVEST_RANGE;
inline constexpr uint8_t FORAGE_MAX_FAILED_ATTEMPTS = 3;
inline constexpr float NEED_ENTRY_STAGGER_SECONDS = 30.0f;
inline constexpr float MERCHANT_FORAGE_LEASH_RADIUS =
    static_cast<float>(VoidLight::VILLAGE_RADIUS) * VoidLight::TILE_SIZE;
inline constexpr float SCARCITY_ARRIVAL_RADIUS = VoidLight::HarvestCommit::HARVEST_RANGE;

struct NeedMotiveScores {
    float forageRaw{0.0f};
    float huntRaw{0.0f};
};

void seedNeed(NpcNeedData& need, EntityHandle::IDType entityId, const Vector2D& home,
    const CharacterData& charData);

void tickNeed(NpcNeedData& need, float deltaTime);

[[nodiscard]] bool hasForageCandidate(const BehaviorContext& ctx);

bool shouldStartForage(BehaviorContext& ctx, BehaviorType currentType);

void abandonForageInventoryFull(size_t edmIndex, NpcNeedData& need);

void applyForageBackoff(NpcNeedData& need);

void syncNeedForRole(size_t edmIndex, BehaviorType behaviorType, bool defaultConfig);

// Main thread. No-op unless hasNpcNeed. Clamps to [0, 1] and writes pressure
// only. Does not create an entry or change home, leash, cooldown, or failCount.
void restoreNeedPressure(size_t edmIndex, float pressure);

void ensureForageNeed(size_t edmIndex);

void satisfyNeed(NpcNeedData& need);

[[nodiscard]] bool creatureHunts(size_t edmIndex);

[[nodiscard]] bool isPreyAnimal(size_t edmIndex);

[[nodiscard]] bool huntReady(size_t edmIndex);

[[nodiscard]] NeedMotiveScores scoreNeedMotives(const BehaviorContext& ctx);

// True when Forage is current, or scoreNeedMotives has a live forage or hunt
// score. The index overload reads published harvestables and the published
// environment snapshot so coarse and init callers share this owner.
[[nodiscard]] bool hungerOwnsMotive(const BehaviorContext& ctx);
[[nodiscard]] bool hungerOwnsMotive(size_t edmIndex);

[[nodiscard]] size_t findNearestPreyIndex(size_t hunterIndex, const Vector2D& center,
    float range);

[[nodiscard]] size_t findNearestFreshPreyDeath(const Vector2D& center, float range);

[[nodiscard]] bool tryConsumeFreshPreyDeath(size_t hunterIndex);

[[nodiscard]] bool keepHuntTarget(const BehaviorContext& ctx, size_t targetIdx);

[[nodiscard]] bool acquireHuntPrey(BehaviorContext& ctx, float attackRange,
    EntityHandle& outTarget, Vector2D& outPos);

[[nodiscard]] bool tryCoarseHuntClose(size_t index, float range, Vector2D& outPreyPos);

[[nodiscard]] bool coarseWanderUsesNeedHome(size_t index);

void refreshScarcityGoal(BehaviorContext& ctx);

[[nodiscard]] bool scarcityTravelOwns(const BehaviorContext& ctx);

// True while scarcity relocation is live for this civilian, including the
// arrival hold. Reads published scarce areas. Travel helpers still require
// scarcityGoalActive; this owner covers hold as well.
[[nodiscard]] bool scarcityOwnsMotive(size_t edmIndex);

[[nodiscard]] bool tryActiveScarcityTravel(BehaviorContext& ctx);

[[nodiscard]] bool tryCoarseScarcityTravel(size_t index, Vector2D& outGoal);

[[nodiscard]] bool civilianHomeIsScarce(const NpcNeedData& need,
    std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas);

[[nodiscard]] bool forageLeashApplies(const NpcNeedData& need);

// Merchant Idle return-to-post uses need.home unless arrival is holding the
// merchant at a relocation destination while home is still scarce.
[[nodiscard]] bool merchantIdleAnchorsToHome(const NpcNeedData& need);

[[nodiscard]] bool visitorMayCoarseEncounter(size_t index);

[[nodiscard]] bool isCoarseNeedEncounter(size_t initiator, size_t partner);

[[nodiscard]] bool dropNeedOnPreyHit(size_t attackerIdx, size_t victimIdx);

} // namespace Behaviors

#endif // CREATURE_NEED_HPP
