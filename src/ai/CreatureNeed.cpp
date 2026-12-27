/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/CreatureNeed.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/PathfinderManager.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr uint64_t NEED_STAGGER_BUCKETS = 1024;

[[nodiscard]] bool civilianNeedEligible(size_t edmIndex, BehaviorType behaviorType,
    bool defaultConfig) {
    auto& edm = EntityDataManager::Instance();
    return defaultConfig &&
        (behaviorType == BehaviorType::Idle || behaviorType == BehaviorType::Wander) &&
        edm.getHotDataByIndex(edmIndex).kind == EntityKind::NPC &&
        edm.getCharacterDataByIndex(edmIndex).category == CreatureCategory::NPC;
}

void seedNeedIfMissing(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edm.hasNpcNeed(edmIndex)) {
        return;
    }
    Behaviors::seedNeed(edm.ensureNpcNeed(edmIndex), edm.getHandle(edmIndex).getId(),
        edm.getTransformByIndex(edmIndex).position, edm.getCharacterDataByIndex(edmIndex));
}

[[nodiscard]] bool coarseHuntMotiveOwns(size_t index, float range) {
    auto& edm = EntityDataManager::Instance();
    const BehaviorType currentType = edm.getBehaviorConfigRef(index).type;
    if (currentType == BehaviorType::Flee || currentType == BehaviorType::Chase) {
        return false;
    }

    const CharacterData& character = edm.getCharacterDataByIndex(index);
    if (currentType != BehaviorType::Attack &&
        currentType != static_cast<BehaviorType>(character.homeRole)) {
        return false;
    }

    if (!edm.hasMemoryData(index)) {
        return false;
    }
    const NPCMemoryData& memory = edm.getMemoryData(index);
    const float maxHealth = std::max(character.maxHealth, 1e-3f);
    const float healthFrac = std::clamp(character.health / maxHealth, 0.0f, 1.0f);
    auto& ai = AIManager::Instance();
    const float caution = std::max(0.0f, ai.getEnvironmentSnapshot().cautionScale);
    const float fleeRaw = std::max(memory.emotions.fear, 1.0f - healthFrac);
    const float fleeScore =
        std::clamp(fleeRaw * (1.0f - memory.personality.bravery) * caution, 0.0f, 1.0f);
    if (fleeScore >= 1.0f) {
        return false;
    }

    Vector2D center{};
    if (!ai.getPublishedNpcPosition(index, center)) {
        return false;
    }
    const float rangeSq = range * range;
    const bool wildlife = character.category == CreatureCategory::Monster ||
        character.category == CreatureCategory::Animal;
    if (ai.isCoarsePlayerValid()) {
        const bool hostileTowardPlayer = wildlife
            ? ai.isCreatureHostileTowardPlayer(index)
            : (character.faction < AIManager::MAX_FACTIONS &&
                  ai.isFactionHostileTowardPlayer(character.faction));
        if (hostileTowardPlayer &&
            Vector2D::distanceSquared(center, ai.getCoarsePlayerPosition()) <= rangeSq) {
            return false;
        }
    }
    if (character.faction < AIManager::MAX_FACTIONS && ai.factionRowHasHostile(character.faction)) {
        const size_t hostile = ai.findNearestHostileIndex(character.faction, center, true);
        Vector2D hostilePos{};
        if (hostile != SIZE_MAX && ai.getPublishedNpcPosition(hostile, hostilePos) &&
            Vector2D::distanceSquared(center, hostilePos) <= rangeSq) {
            return false;
        }
    }
    return true;
}

constexpr float SCARCITY_PATH_COOLDOWN = 5.0f;
constexpr float SCARCITY_WAYPOINT_RADIUS = 32.0f;

[[nodiscard]] bool pointInScarceArea(const Vector2D& point,
    std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas) {
    constexpr float RADIUS_SQ = VoidLight::HarvestCommit::SCARCITY_RADIUS *
        VoidLight::HarvestCommit::SCARCITY_RADIUS;
    for (const auto& area : scarceAreas) {
        if (Vector2D::distanceSquared(point, area.center) <= RADIUS_SQ) {
            return true;
        }
    }
    return false;
}

void clearScarcityGoal(NpcNeedData& need) {
    need.scarcityGoal = Vector2D{};
    need.scarcityGoalActive = 0;
    need.scarcityGoalHeld = 0;
}

[[nodiscard]] bool isFreshPreyDeath(const DeathRecord& record) {
    if (record.consumed != 0) {
        return false;
    }
    if (record.category != static_cast<uint8_t>(CreatureCategory::Animal)) {
        return false;
    }
    const SpeciesInfo* species =
        EntityDataManager::Instance().getSpeciesInfoById(record.typeId);
    return species != nullptr && !species->predator;
}

[[nodiscard]] bool scarcityRelocationLive(const NpcNeedData& need) {
    return need.scarcityGoalActive != 0 || need.scarcityGoalHeld != 0;
}

void restoreHomeRoleIfIdleOrWander(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(edmIndex).type;
    if (current == BehaviorType::Idle || current == BehaviorType::Wander) {
        Behaviors::restoreHomeRole(edmIndex);
    }
}

void reanchorIdleIfNeeded(size_t edmIndex, const Vector2D& position) {
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    if (ref.type != BehaviorType::Idle) {
        return;
    }
    VoidLight::IdleStateData& idle = edm.getIdleState(ref.index);
    idle.originalPosition = position;
}

[[nodiscard]] bool pickScarcityDestination(const Vector2D& from,
    std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas,
    std::span<const ScarcitySettlementCenter> settlements,
    std::span<const ScarcityCluster> clusters, Vector2D& outGoal) {
    bool found = false;
    float bestDistSq = std::numeric_limits<float>::max();
    bool bestIsSettlement = false;
    uint32_t bestSettlementId = std::numeric_limits<uint32_t>::max();
    size_t bestCluster = SIZE_MAX;
    Vector2D best{};

    for (const ScarcitySettlementCenter& settlement : settlements) {
        if (pointInScarceArea(settlement.center, scarceAreas)) {
            continue;
        }
        const float distSq = Vector2D::distanceSquared(from, settlement.center);
        const bool better = !found || distSq < bestDistSq ||
            (distSq == bestDistSq &&
                (!bestIsSettlement || settlement.id < bestSettlementId));
        if (!better) {
            continue;
        }
        found = true;
        bestDistSq = distSq;
        bestIsSettlement = true;
        bestSettlementId = settlement.id;
        bestCluster = SIZE_MAX;
        best = settlement.center;
    }

    for (size_t i = 0; i < clusters.size(); ++i) {
        if (pointInScarceArea(clusters[i].centroid, scarceAreas)) {
            continue;
        }
        const float distSq = Vector2D::distanceSquared(from, clusters[i].centroid);
        const bool better = !found || distSq < bestDistSq ||
            (distSq == bestDistSq && !bestIsSettlement && i < bestCluster);
        if (!better) {
            continue;
        }
        found = true;
        bestDistSq = distSq;
        bestIsSettlement = false;
        bestCluster = i;
        best = clusters[i].centroid;
    }

    if (!found) {
        return false;
    }
    outGoal = best;
    return true;
}

void refreshScarcityGoalWithViews(size_t edmIndex, const Vector2D& position,
    NpcNeedData& need,
    std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas,
    std::span<const ScarcitySettlementCenter> settlements,
    std::span<const ScarcityCluster> clusters) {
    if (scarceAreas.empty()) {
        const bool recovering = scarcityRelocationLive(need);
        clearScarcityGoal(need);
        if (recovering) {
            restoreHomeRoleIfIdleOrWander(edmIndex);
        }
        return;
    }

    auto& edm = EntityDataManager::Instance();
    const auto& hot = edm.getHotDataByIndex(edmIndex);
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    const bool eligible = hot.isAlive() && hot.kind == EntityKind::NPC &&
        character.category == CreatureCategory::NPC && !Behaviors::creatureHunts(edmIndex);
    if (!eligible || !pointInScarceArea(need.home, scarceAreas)) {
        const bool recovering = scarcityRelocationLive(need);
        clearScarcityGoal(need);
        if (recovering) {
            restoreHomeRoleIfIdleOrWander(edmIndex);
        }
        return;
    }

    constexpr float ARRIVAL_SQ =
        Behaviors::SCARCITY_ARRIVAL_RADIUS * Behaviors::SCARCITY_ARRIVAL_RADIUS;
    if (need.scarcityGoalActive != 0 &&
        Vector2D::distanceSquared(position, need.scarcityGoal) <= ARRIVAL_SQ) {
        need.scarcityGoalActive = 0;
        need.scarcityGoalHeld = 1;
        reanchorIdleIfNeeded(edmIndex, position);
        return;
    }
    // Arrival holds the stored goal so the next refresh does not re-pick while
    // the civilian is still at the destination, including a destination at the origin.
    if (need.scarcityGoalHeld != 0 &&
        Vector2D::distanceSquared(position, need.scarcityGoal) <= ARRIVAL_SQ &&
        !pointInScarceArea(need.scarcityGoal, scarceAreas)) {
        reanchorIdleIfNeeded(edmIndex, position);
        return;
    }

    const bool goalScarce = need.scarcityGoalActive != 0 &&
        pointInScarceArea(need.scarcityGoal, scarceAreas);
    if (need.scarcityGoalActive == 0 || goalScarce) {
        Vector2D destination{};
        if (pickScarcityDestination(position, scarceAreas, settlements, clusters,
                destination)) {
            need.scarcityGoal = destination;
            need.scarcityGoalActive = 1;
            need.scarcityGoalHeld = 0;
        } else if (need.scarcityGoalHeld != 0) {
            // Arrival already happened. Home is still scarce, so keep the hold
            // when no unscarce destination remains. Idle stays off need.home,
            // and recovery still sees relocation as live.
            need.scarcityGoalActive = 0;
            reanchorIdleIfNeeded(edmIndex, position);
        } else {
            clearScarcityGoal(need);
        }
    }
}

[[nodiscard]] bool combatOrFleeOwnsMotive(const BehaviorContext& ctx) {
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(ctx.edmIndex).type;
    if (current == BehaviorType::Flee || current == BehaviorType::Chase ||
        current == BehaviorType::Attack) {
        return true;
    }
    if (Behaviors::isUnderRecentAttack(ctx, 2.0f)) {
        return true;
    }
    const float engageRange =
        Behaviors::HOSTILE_ENGAGE_RANGE * ctx.envSnapshot.detectionScale;
    const float rangeSq = engageRange * engageRange;
    if (ctx.hostileTowardPlayer && ctx.playerHandle.isValid() &&
        Vector2D::distanceSquared(ctx.transform.position, ctx.playerPosition) <= rangeSq) {
        return true;
    }
    if (ctx.hasHostileInRow) {
        thread_local std::vector<size_t> s_scarcityHostileScan;
        AIManager::Instance().scanHostileInRadius(
            ctx.characterData.faction, ctx.transform.position, engageRange,
            s_scarcityHostileScan);
        if (!s_scarcityHostileScan.empty()) {
            return true;
        }
    }
    return false;
}

void walkActiveTowardGoal(BehaviorContext& ctx, const Vector2D& target) {
    const float speed = ctx.sharedState.moveSpeed * ctx.envSnapshot.moveSpeedScale;
    const Vector2D currentPos = ctx.transform.position;
    if (ctx.pathData) {
        auto& pathData = *ctx.pathData;
        pathData.pathUpdateTimer += ctx.deltaTime;
        if (pathData.pathRequestCooldown > 0.0f) {
            pathData.pathRequestCooldown -= ctx.deltaTime;
        }
        const bool needsPath = !pathData.hasPath || pathData.navIndex >= pathData.pathLength ||
            pathData.pathUpdateTimer > SCARCITY_PATH_COOLDOWN;
        if (needsPath && pathData.pathRequestCooldown <= 0.0f) {
            PathfinderManager::Instance().requestPathToEDM(ctx.edmIndex, currentPos, target,
                PathfinderManager::Priority::Normal);
            pathData.pathRequestCooldown = SCARCITY_PATH_COOLDOWN;
        }
        if (pathData.isFollowingPath()) {
            Vector2D toWaypoint = pathData.currentWaypoint - currentPos;
            float dist = toWaypoint.length();
            if (dist < SCARCITY_WAYPOINT_RADIUS) {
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

[[nodiscard]] bool forageCandidateAt(size_t edmIndex, const Vector2D& position,
    const HarvestableSnapshotView& harvestables) {
    const NpcNeedData* need =
        EntityDataManager::Instance().npcNeedSidecar().get(static_cast<uint32_t>(edmIndex));
    if (!need) {
        return false;
    }
    return Behaviors::findForageTarget(harvestables, position,
               VoidLight::HarvestCommit::SCARCITY_RADIUS, EntityHandle{}, *need) != SIZE_MAX;
}

[[nodiscard]] Behaviors::NeedMotiveScores scoreNeedMotivesAt(size_t edmIndex,
    const Vector2D& position, CreatureCategory category,
    const HarvestableSnapshotView& harvestables, float detectionScale) {
    Behaviors::NeedMotiveScores scores;
    auto& edm = EntityDataManager::Instance();
    const BehaviorType currentType = edm.getBehaviorConfigRef(edmIndex).type;

    if (!Behaviors::creatureHunts(edmIndex) && category == CreatureCategory::NPC) {
        if (const NpcNeedData* need =
                edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex))) {
            if (need->pressure >= Behaviors::FORAGE_ENTER_THRESHOLD &&
                need->retryCooldown <= 0.0f) {
                if (forageCandidateAt(edmIndex, position, harvestables)) {
                    scores.forageRaw = need->pressure;
                } else if (currentType == BehaviorType::Forage) {
                    scores.forageRaw = need->pressure;
                }
            }
        }
    }

    if (!Behaviors::huntReady(edmIndex)) {
        return scores;
    }

    const float range = Behaviors::HOSTILE_ENGAGE_RANGE * detectionScale;
    if (Behaviors::findNearestPreyIndex(edmIndex, position, range) != SIZE_MAX) {
        scores.huntRaw = 1.0f;
    } else if (Behaviors::findNearestFreshPreyDeath(position, Behaviors::HOSTILE_ENGAGE_RANGE) !=
        SIZE_MAX) {
        scores.huntRaw = 1.0f;
    }
    return scores;
}

} // namespace

namespace Behaviors {

void tickNeed(NpcNeedData& need, float deltaTime) {
    need.pressure = std::min(1.0f, need.pressure + NEED_PRESSURE_PER_SECOND * deltaTime);
    if (need.retryCooldown > 0.0f) {
        need.retryCooldown = std::max(0.0f, need.retryCooldown - deltaTime);
    }
}

bool hasForageCandidate(const BehaviorContext& ctx) {
    return forageCandidateAt(ctx.edmIndex, ctx.transform.position, ctx.harvestables);
}

bool shouldStartForage(BehaviorContext& ctx, BehaviorType currentType) {
    if (creatureHunts(ctx.edmIndex) ||
        ctx.characterData.category != CreatureCategory::NPC) {
        return false;
    }

    NpcNeedData* need = ctx.needs.get(static_cast<uint32_t>(ctx.edmIndex));
    if (!need || need->pressure < FORAGE_ENTER_THRESHOLD || need->retryCooldown > 0.0f) {
        return false;
    }

    if (hasForageCandidate(ctx)) {
        need->returnBehavior = currentType;
        switchBehavior(ctx.edmIndex, BehaviorType::Forage);
        return true;
    }

    applyForageBackoff(*need);
    return false;
}

void seedNeed(NpcNeedData& need, EntityHandle::IDType entityId, const Vector2D& home,
    const CharacterData& charData) {
    const float fraction = static_cast<float>(entityId % NEED_STAGGER_BUCKETS) /
        static_cast<float>(NEED_STAGGER_BUCKETS);
    need.pressure = NEED_PRESSURE_PER_SECOND * NEED_ENTRY_STAGGER_SECONDS * fraction;
    need.home = home;
    need.leashRadius = charData.isMerchant() ? MERCHANT_FORAGE_LEASH_RADIUS : 0.0f;
    need.scarcityGoal = Vector2D{};
    need.scarcityGoalActive = 0;
    need.scarcityGoalHeld = 0;
}

void applyForageBackoff(NpcNeedData& need) {
    const uint8_t shift = std::min(need.failCount, FORAGE_MAX_BACKOFF_SHIFT);
    need.retryCooldown = FORAGE_RETRY_COOLDOWN * static_cast<float>(1u << shift);
    if (need.failCount < UINT8_MAX) {
        ++need.failCount;
    }
}

void abandonForageInventoryFull(size_t edmIndex, NpcNeedData& need) {
    need.retryCooldown =
        FORAGE_RETRY_COOLDOWN * static_cast<float>(1u << FORAGE_MAX_BACKOFF_SHIFT);
    if (need.failCount < UINT8_MAX) {
        ++need.failCount;
    }
    restoreHomeRole(edmIndex);
}

void syncNeedForRole(size_t edmIndex, BehaviorType behaviorType, bool defaultConfig) {
    auto& edm = EntityDataManager::Instance();
    if (behaviorType == BehaviorType::Forage) {
        return;
    }
    if (creatureHunts(edmIndex)) {
        seedNeedIfMissing(edmIndex);
        return;
    }
    if (!civilianNeedEligible(edmIndex, behaviorType, defaultConfig)) {
        edm.removeNpcNeed(edmIndex);
        return;
    }
    seedNeedIfMissing(edmIndex);
}

void restoreNeedPressure(size_t edmIndex, float pressure) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.hasNpcNeed(edmIndex)) {
        return;
    }
    NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex));
    if (!need) {
        return;
    }
    need->pressure = std::clamp(pressure, 0.0f, 1.0f);
}

void ensureForageNeed(size_t edmIndex) {
    seedNeedIfMissing(edmIndex);
}

void satisfyNeed(NpcNeedData& need) {
    need.pressure = 0.0f;
    need.failCount = 0;
    need.retryCooldown = 0.0f;
}

bool creatureHunts(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edmIndex >= edm.getHotDataArray().size()) {
        return false;
    }
    const auto& hot = edm.getHotDataByIndex(edmIndex);
    if (hot.kind != EntityKind::NPC) {
        return false;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category == CreatureCategory::Animal) {
        const SpeciesInfo* species = edm.getSpeciesInfoById(character.typeId);
        return species != nullptr && species->predator;
    }
    if (character.category == CreatureCategory::Monster) {
        const MonsterTypeInfo* monster = edm.getMonsterTypeInfoById(character.typeId);
        return monster != nullptr && monster->hunts;
    }
    return false;
}

bool isPreyAnimal(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edmIndex >= edm.getHotDataArray().size()) {
        return false;
    }
    const auto& hot = edm.getHotDataByIndex(edmIndex);
    if (!hot.isAlive() || hot.kind != EntityKind::NPC) {
        return false;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Animal) {
        return false;
    }
    const SpeciesInfo* species = edm.getSpeciesInfoById(character.typeId);
    return species != nullptr && !species->predator;
}

bool huntReady(size_t edmIndex) {
    if (!creatureHunts(edmIndex)) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex));
    return need != nullptr && need->pressure >= FORAGE_ENTER_THRESHOLD;
}

NeedMotiveScores scoreNeedMotives(const BehaviorContext& ctx) {
    return scoreNeedMotivesAt(ctx.edmIndex, ctx.transform.position, ctx.characterData.category,
        ctx.harvestables, ctx.envSnapshot.detectionScale);
}

bool hungerOwnsMotive(const BehaviorContext& ctx) {
    auto& edm = EntityDataManager::Instance();
    if (edm.getBehaviorConfigRef(ctx.edmIndex).type == BehaviorType::Forage) {
        return true;
    }
    const NeedMotiveScores motives = scoreNeedMotives(ctx);
    return motives.forageRaw > 0.0f || motives.huntRaw > 0.0f;
}

bool hungerOwnsMotive(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edm.getBehaviorConfigRef(edmIndex).type == BehaviorType::Forage) {
        return true;
    }
    auto& ai = AIManager::Instance();
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    const NeedMotiveScores motives = scoreNeedMotivesAt(edmIndex,
        edm.getTransformByIndex(edmIndex).position, character.category,
        ai.getHarvestableSnapshotView(), ai.getEnvironmentSnapshot().detectionScale);
    return motives.forageRaw > 0.0f || motives.huntRaw > 0.0f;
}

size_t findNearestFreshPreyDeath(const Vector2D& center, float range) {
    const auto records = EntityDataManager::Instance().deathRecords();
    size_t nearest = SIZE_MAX;
    float nearestDistSq = std::numeric_limits<float>::max();
    const float rangeSq = range * range;
    for (size_t i = 0; i < records.size(); ++i) {
        const DeathRecord& record = records[i];
        if (!isFreshPreyDeath(record)) {
            continue;
        }
        const Vector2D position(record.posX, record.posY);
        const float distSq = Vector2D::distanceSquared(center, position);
        if (distSq > rangeSq) {
            continue;
        }
        if (distSq < nearestDistSq || (distSq == nearestDistSq && i < nearest)) {
            nearestDistSq = distSq;
            nearest = i;
        }
    }
    return nearest;
}

bool tryConsumeFreshPreyDeath(size_t hunterIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edm.deathRecords().empty() || !huntReady(hunterIndex)) {
        return false;
    }
    if (hunterIndex >= edm.getHotDataArray().size() ||
        !edm.getHotDataByIndex(hunterIndex).isAlive()) {
        return false;
    }
    const Vector2D center = edm.getTransformByIndex(hunterIndex).position;
    const size_t deathIdx = findNearestFreshPreyDeath(center, HOSTILE_ENGAGE_RANGE);
    if (deathIdx == SIZE_MAX) {
        return false;
    }
    NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(hunterIndex));
    if (!need) {
        return false;
    }
    satisfyNeed(*need);
    edm.consumeDeathRecord(deathIdx);
    return true;
}

size_t findNearestPreyIndex(size_t hunterIndex, const Vector2D& center, float range) {
    size_t nearest = SIZE_MAX;
    float nearestDistSq = std::numeric_limits<float>::max();
    AIManager::Instance().walkPublishedNpcInRadius(center, range,
        [&](const AISpatialGrid::Entry& entry) {
            const size_t candidate = entry.edmIndex;
            if (candidate == hunterIndex || !isPreyAnimal(candidate)) {
                return;
            }
            const float distSq = Vector2D::distanceSquared(center, entry.position);
            if (distSq < nearestDistSq ||
                (distSq == nearestDistSq && candidate < nearest)) {
                nearestDistSq = distSq;
                nearest = candidate;
            }
        });
    return nearest;
}

bool keepHuntTarget(const BehaviorContext& ctx, size_t targetIdx) {
    return huntReady(ctx.edmIndex) && isPreyAnimal(targetIdx);
}

bool acquireHuntPrey(BehaviorContext& ctx, float attackRange, EntityHandle& outTarget,
    Vector2D& outPos) {
    if (!huntReady(ctx.edmIndex)) {
        return false;
    }
    const float range =
        std::max(attackRange, HOSTILE_ENGAGE_RANGE) * ctx.envSnapshot.detectionScale;
    const size_t preyIdx =
        findNearestPreyIndex(ctx.edmIndex, ctx.transform.position, range);
    if (preyIdx == SIZE_MAX) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    outTarget = edm.getHandle(preyIdx);
    if (!AIManager::Instance().getPublishedNpcPosition(preyIdx, outPos)) {
        outPos = edm.getHotDataByIndex(preyIdx).transform.position;
    }
    return outTarget.isValid();
}

bool tryCoarseHuntClose(size_t index, float range, Vector2D& outPreyPos) {
    if (!huntReady(index) || !coarseHuntMotiveOwns(index, range)) {
        return false;
    }
    auto& ai = AIManager::Instance();
    Vector2D center{};
    if (!ai.getPublishedNpcPosition(index, center)) {
        return false;
    }
    const size_t preyIdx = findNearestPreyIndex(index, center, range);
    if (preyIdx != SIZE_MAX) {
        return ai.getPublishedNpcPosition(preyIdx, outPreyPos);
    }
    const size_t deathIdx = findNearestFreshPreyDeath(center, HOSTILE_ENGAGE_RANGE);
    if (deathIdx == SIZE_MAX) {
        return false;
    }
    const DeathRecord& death = EntityDataManager::Instance().deathRecords()[deathIdx];
    outPreyPos = Vector2D(death.posX, death.posY);
    return true;
}

bool coarseWanderUsesNeedHome(size_t index) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.hasNpcNeed(index) || creatureHunts(index)) {
        return false;
    }
    if (edm.getCharacterDataByIndex(index).category != CreatureCategory::NPC) {
        return false;
    }
    const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(index));
    if (!need) {
        return false;
    }
    return !civilianHomeIsScarce(*need, AIManager::Instance().getPublishedScarceAreas());
}

bool civilianHomeIsScarce(const NpcNeedData& need,
    std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas) {
    if (scarceAreas.empty()) {
        return false;
    }
    return pointInScarceArea(need.home, scarceAreas);
}

bool forageLeashApplies(const NpcNeedData& need) {
    if (need.leashRadius <= 0.0f) {
        return false;
    }
    return !civilianHomeIsScarce(need, AIManager::Instance().getPublishedScarceAreas());
}

bool merchantIdleAnchorsToHome(const NpcNeedData& need) {
    if (need.leashRadius <= 0.0f) {
        return false;
    }
    // After arrival the merchant holds at the destination while home stays scarce.
    // Before relocation, Slice 7 return-to-post still walks Idle toward need.home.
    if (need.scarcityGoalHeld != 0 &&
        civilianHomeIsScarce(need, AIManager::Instance().getPublishedScarceAreas())) {
        return false;
    }
    return true;
}

void refreshScarcityGoal(BehaviorContext& ctx) {
    NpcNeedData* need = ctx.needs.get(static_cast<uint32_t>(ctx.edmIndex));
    if (!need) {
        return;
    }
    refreshScarcityGoalWithViews(ctx.edmIndex, ctx.transform.position, *need, ctx.scarceAreas,
        ctx.settlementCenters, ctx.scarcityClusters);
}

bool scarcityTravelOwns(const BehaviorContext& ctx) {
    const NpcNeedData* need = ctx.needs.get(static_cast<uint32_t>(ctx.edmIndex));
    if (!need || need->scarcityGoalActive == 0) {
        return false;
    }
    if (ctx.characterData.category != CreatureCategory::NPC || creatureHunts(ctx.edmIndex)) {
        return false;
    }
    if (!civilianHomeIsScarce(*need, ctx.scarceAreas)) {
        return false;
    }
    if (combatOrFleeOwnsMotive(ctx) || hungerOwnsMotive(ctx)) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(ctx.edmIndex).type;
    return current == BehaviorType::Idle || current == BehaviorType::Wander;
}

bool scarcityOwnsMotive(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex));
    if (!need || !scarcityRelocationLive(*need)) {
        return false;
    }
    if (edm.getCharacterDataByIndex(edmIndex).category != CreatureCategory::NPC ||
        creatureHunts(edmIndex)) {
        return false;
    }
    return civilianHomeIsScarce(*need, AIManager::Instance().getPublishedScarceAreas());
}

bool tryActiveScarcityTravel(BehaviorContext& ctx) {
    refreshScarcityGoal(ctx);
    if (!scarcityTravelOwns(ctx)) {
        return false;
    }
    const NpcNeedData* need = ctx.needs.get(static_cast<uint32_t>(ctx.edmIndex));
    if (!need) {
        return false;
    }
    walkActiveTowardGoal(ctx, need->scarcityGoal);
    return true;
}

bool tryCoarseScarcityTravel(size_t index, Vector2D& outGoal) {
    auto& edm = EntityDataManager::Instance();
    NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(index));
    if (!need) {
        return false;
    }
    auto& ai = AIManager::Instance();
    const Vector2D position = edm.getTransformByIndex(index).position;
    refreshScarcityGoalWithViews(index, position, *need, ai.getPublishedScarceAreas(),
        ai.getPublishedSettlementCenters(), ai.getPublishedScarcityClusters());
    if (need->scarcityGoalActive == 0) {
        return false;
    }
    if (creatureHunts(index) ||
        edm.getCharacterDataByIndex(index).category != CreatureCategory::NPC) {
        return false;
    }
    if (!civilianHomeIsScarce(*need, ai.getPublishedScarceAreas())) {
        return false;
    }

    const BehaviorType current = edm.getBehaviorConfigRef(index).type;
    if (current == BehaviorType::Flee || current == BehaviorType::Chase ||
        current == BehaviorType::Attack || current == BehaviorType::Forage) {
        return false;
    }
    if (current != BehaviorType::Idle && current != BehaviorType::Wander) {
        return false;
    }
    if (huntReady(index)) {
        return false;
    }
    if (need->pressure >= FORAGE_ENTER_THRESHOLD && need->retryCooldown <= 0.0f) {
        const HarvestableSnapshotView harvestables = ai.getHarvestableSnapshotView();
        if (findForageTarget(harvestables, position, VoidLight::HarvestCommit::SCARCITY_RADIUS,
                EntityHandle{}, *need) != SIZE_MAX) {
            return false;
        }
    }
    if (edm.hasMemoryData(index)) {
        const NPCMemoryData& memory = edm.getMemoryData(index);
        if (memory.isValid() && memory.lastAttacker.isValid() &&
            memory.lastCombatTime < 2.0f) {
            return false;
        }
    }
    if (ai.isCoarsePlayerValid()) {
        const CharacterData& character = edm.getCharacterDataByIndex(index);
        const bool factionInRange = character.faction < AIManager::MAX_FACTIONS;
        const bool hostileTowardPlayer = factionInRange &&
            ai.isFactionHostileTowardPlayer(character.faction);
        const float range = HOSTILE_ENGAGE_RANGE * ai.getEnvironmentSnapshot().detectionScale;
        if (hostileTowardPlayer &&
            Vector2D::distanceSquared(position, ai.getCoarsePlayerPosition()) <= range * range) {
            return false;
        }
    }
    if (edm.getCharacterDataByIndex(index).faction < AIManager::MAX_FACTIONS &&
        ai.factionRowHasHostile(edm.getCharacterDataByIndex(index).faction)) {
        const float range = HOSTILE_ENGAGE_RANGE * ai.getEnvironmentSnapshot().detectionScale;
        const size_t hostile = ai.findNearestHostileIndex(
            edm.getCharacterDataByIndex(index).faction, position, true);
        Vector2D hostilePos{};
        if (hostile != SIZE_MAX && ai.getPublishedNpcPosition(hostile, hostilePos) &&
            Vector2D::distanceSquared(position, hostilePos) <= range * range) {
            return false;
        }
    }

    outGoal = need->scarcityGoal;
    return true;
}

bool visitorMayCoarseEncounter(size_t index) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const CharacterData& character = edm.getCharacterDataByIndex(index);
    const bool factionInRange = character.faction < AIManager::MAX_FACTIONS;
    if (factionInRange && ai.factionRowHasHostile(character.faction)) {
        return true;
    }
    if (huntReady(index)) {
        return true;
    }
    if (creatureHunts(index)) {
        return false;
    }
    const bool wildlife = character.category == CreatureCategory::Monster ||
        character.category == CreatureCategory::Animal;
    return wildlife && ai.isCreatureHostileTowardPlayer(index);
}

bool isCoarseNeedEncounter(size_t initiator, size_t partner) {
    return huntReady(initiator) && isPreyAnimal(partner);
}

bool dropNeedOnPreyHit(size_t attackerIdx, size_t victimIdx) {
    if (!creatureHunts(attackerIdx) || !isPreyAnimal(victimIdx)) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(attackerIdx));
    if (!need) {
        return false;
    }
    satisfyNeed(*need);
    return true;
}

} // namespace Behaviors
