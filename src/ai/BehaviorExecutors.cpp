/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/BehaviorExecutors.hpp"
#include "ai/AICommandBus.hpp"
#include "ai/KinFollow.hpp"
#include "ai/RoleSchedule.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/WorldManager.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>

namespace Behaviors {

void init(size_t edmIndex, const VoidLight::BehaviorConfigData& configData) {
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    switch (configData.type) {
        case BehaviorType::Idle:
            initIdle(edmIndex, configData.params.idle, edm.getIdleState(ref.index));
            break;
        case BehaviorType::Wander:
            initWander(edmIndex, configData.params.wander, edm.getWanderState(ref.index));
            break;
        case BehaviorType::Chase:
            initChase(edmIndex, configData.params.chase, edm.getChaseState(ref.index));
            break;
        case BehaviorType::Patrol:
            initPatrol(edmIndex, configData.params.patrol, edm.getPatrolState(ref.index));
            break;
        case BehaviorType::Guard:
            initGuard(edmIndex, configData.params.guard, edm.getGuardState(ref.index));
            break;
        case BehaviorType::Attack:
            initAttack(edmIndex, configData.params.attack, edm.getAttackState(ref.index));
            break;
        case BehaviorType::Flee:
            initFlee(edmIndex, configData.params.flee, edm.getFleeState(ref.index));
            break;
        case BehaviorType::Follow:
            initFollow(edmIndex, configData.params.follow, edm.getFollowState(ref.index));
            break;
        case BehaviorType::Forage:
            initForage(edmIndex, configData.params.forage, edm.getForageState(ref.index));
            break;
        case BehaviorType::Custom:
        case BehaviorType::COUNT:
        case BehaviorType::None:
        default:
            // No-op for unknown behavior types
            break;
    }
}

// ============================================================================
// BEHAVIOR SWITCHING
// ============================================================================

void switchBehavior(size_t edmIndex, BehaviorType newType) {
    auto config = getDefaultConfig(newType);
    switchBehavior(edmIndex, config);
}

void switchBehavior(size_t edmIndex, const VoidLight::BehaviorConfigData& config) {
    const auto& edm = EntityDataManager::Instance();
    VoidLight::AICommandBus::Instance().enqueueBehaviorTransition(
        edm.getHandle(edmIndex), edmIndex, config);
}

// ============================================================================
// DEFAULT CONFIGS
// ============================================================================

VoidLight::BehaviorConfigData getDefaultConfig(BehaviorType type) {
    using namespace VoidLight;

    switch (type) {
        case BehaviorType::Idle:
            return BehaviorConfigData::makeIdle(IdleBehaviorConfig::createSubtleSway());
        case BehaviorType::Wander:
            return BehaviorConfigData::makeWander();
        case BehaviorType::Chase:
            return BehaviorConfigData::makeChase();
        case BehaviorType::Patrol:
            return BehaviorConfigData::makePatrol();
        case BehaviorType::Guard:
            return BehaviorConfigData::makeGuard();
        case BehaviorType::Attack:
            return BehaviorConfigData::makeAttack();
        case BehaviorType::Flee:
            return BehaviorConfigData::makeFlee();
        case BehaviorType::Follow:
            return BehaviorConfigData::makeFollow();
        case BehaviorType::Forage:
            return BehaviorConfigData::makeForage();
        default:
            // Return an "empty" config for unknown types
            return BehaviorConfigData{};
    }
}

// ============================================================================
// UTILITY FUNCTIONS
// ============================================================================

bool isUnderRecentAttack(const BehaviorContext& ctx, float thresholdSeconds) {
    const auto& memory = ctx.memoryData;
    if (!memory.isValid() || !memory.lastAttacker.isValid()) return false;

    // Delta-based timing: lastCombatTime starts at 0 when combat occurs and
    // increments each frame via updateEmotionalDecay(). Combat is "recent"
    // if elapsed time is less than threshold.
    return memory.lastCombatTime < thresholdSeconds;
}

bool shouldFleeFromFear(const BehaviorContext& ctx) {
    if (!ctx.memoryData.isValid()) return false;
    float fear = ctx.memoryData.emotions.fear;
    float bravery = ctx.memoryData.personality.bravery;

    // Crowd courage: nearby allies boost effective bravery
    int nearbyCount = ctx.sharedState.cachedNearbyCount;
    float crowdBoost = std::min(0.3f, nearbyCount * 0.05f); // Up to +0.3 from 6+ allies
    bravery = std::min(1.0f, bravery + crowdBoost);

    return (fear > 0.7f && bravery < 0.3f);
}

bool isOnAlert(const BehaviorContext& ctx, float suspicionThreshold) {
    if (!ctx.memoryData.isValid()) return false;
    return ctx.memoryData.emotions.suspicion > suspicionThreshold;
}

bool shouldRetaliate(const BehaviorContext& ctx) {
    if (!ctx.memoryData.isValid()) return false;
    if (!ctx.memoryData.lastAttacker.isValid()) return false;

    // Verify attacker is still alive
    auto& edm = EntityDataManager::Instance();
    size_t attackerIdx = edm.getIndex(ctx.memoryData.lastAttacker);
    if (attackerIdx == SIZE_MAX) return false;
    if (!edm.getHotDataByIndex(attackerIdx).isAlive()) return false;

    float bravery = ctx.memoryData.personality.bravery;
    float aggression = ctx.memoryData.emotions.aggression + ctx.memoryData.personality.aggression;

    // Crowd courage: nearby allies boost effective bravery
    float crowdBoost = std::min(0.3f, ctx.sharedState.cachedNearbyCount * 0.05f);
    bravery = std::min(1.0f, bravery + crowdBoost);

    // Fight response: brave + aggressive NPCs retaliate
    return (bravery > 0.4f && aggression > 0.6f);
}

float getRelationshipLevel(EntityHandle npcHandle, EntityHandle subjectHandle) {
    if (!npcHandle.isValid()) {
        return 0.0f;
    }

    auto& edm = EntityDataManager::Instance();
    size_t idx = edm.getIndex(npcHandle);
    if (idx == SIZE_MAX) {
        return 0.0f;
    }

    if (!edm.hasMemoryData(idx)) {
        return 0.0f;
    }

    const auto& memoryData = edm.getMemoryData(idx);
    if (!memoryData.isValid()) {
        return 0.0f;
    }

    // Relationship from emotional state
    const auto& emotions = memoryData.emotions;
    float relationship = 0.0f;
    relationship -= emotions.suspicion * 0.4f;
    relationship -= emotions.fear * 0.3f;
    relationship -= emotions.aggression * 0.5f;

    // Sum interaction memory values with subject (inline memories only)
    if (subjectHandle.isValid()) {
        relationship += std::accumulate(
            std::begin(memoryData.memories),
            std::end(memoryData.memories),
            0.0f,
            [subjectHandle](float sum, const auto& mem) {
                if (mem.isValid() && mem.subject == subjectHandle &&
                    mem.type == MemoryType::Interaction) {
                    return sum + (mem.value * 0.1f);
                }
                return sum;
            });
    }

    return std::clamp(relationship, -1.0f, 1.0f);
}

EntityHandle getLastAttacker(const BehaviorContext& ctx) {
    return ctx.memoryData.lastAttacker;
}

bool isHostileTowardFaction(const BehaviorContext& ctx, uint8_t faction) {
    if (faction >= ctx.factionStanceRow.size()) {
        return false;
    }
    return ctx.factionStanceRow[faction] == FactionStance::Hostile;
}

bool isAlliedTowardFaction(const BehaviorContext& ctx, uint8_t faction) {
    if (faction >= ctx.factionStanceRow.size()) {
        return false;
    }
    return ctx.factionStanceRow[faction] == FactionStance::Allied;
}

bool isHostileTowardTarget(const BehaviorContext& ctx, size_t targetIdx, EntityHandle target) {
    if (ctx.playerValid && target == ctx.playerHandle) {
        return ctx.hostileTowardPlayer;
    }
    auto& edm = EntityDataManager::Instance();
    return isHostileTowardFaction(ctx, edm.getCharacterDataByIndex(targetIdx).faction);
}

bool shouldKeepCombatTarget(const BehaviorContext& ctx, size_t targetIdx, EntityHandle target) {
    return (target == ctx.memoryData.lastAttacker &&
               isUnderRecentAttack(ctx, RETALIATION_KEEP_SECONDS)) ||
        isHostileTowardTarget(ctx, targetIdx, target);
}

bool tryEngageHostileInRange(BehaviorContext& ctx) {
    if (!ctx.hasHostileInRow && !ctx.hostileTowardPlayer) {
        return false;
    }

    const float engageRange = HOSTILE_ENGAGE_RANGE * ctx.envSnapshot.detectionScale;
    const float rangeSq = engageRange * engageRange;
    auto& edm = EntityDataManager::Instance();
    // Civilian NPCs leave player engage to the selector (flee vs attack by score).
    // Monsters and animals keep the unconditional player Attack branch.
    const bool allowPlayerEngage =
        ctx.characterData.category != CreatureCategory::NPC;
    if (allowPlayerEngage && ctx.hostileTowardPlayer && ctx.playerHandle.isValid()) {
        const size_t playerIdx = edm.getIndex(ctx.playerHandle);
        const float distSq =
            Vector2D::distanceSquared(ctx.transform.position, ctx.playerPosition);
        if (playerIdx != SIZE_MAX && edm.getHotDataByIndex(playerIdx).isAlive() &&
            distSq <= rangeSq) {
            ctx.memoryData.lastTarget = ctx.playerHandle;
            switchBehavior(ctx.edmIndex, BehaviorType::Attack);
            return true;
        }
    }
    if (!ctx.hasHostileInRow) {
        return false;
    }

    // Hostile-faction members only (never self: the diagonal is Allied), alive,
    // within range. Takes the first hit in index order, not the nearest.
    thread_local std::vector<size_t> s_hostileScanBuffer;
    AIManager::Instance().scanHostileInRadius(
        ctx.characterData.faction, ctx.transform.position, engageRange, s_hostileScanBuffer);
    if (s_hostileScanBuffer.empty()) {
        return false;
    }

    ctx.memoryData.lastTarget = edm.getHandle(s_hostileScanBuffer.front());
    switchBehavior(ctx.edmIndex, BehaviorType::Attack);
    return true;
}

void tickSelectorCooldown(NPCMemoryData& memory, float dt) {
    if (memory.selectorCooldown > 0.0f) {
        memory.selectorCooldown = std::max(0.0f, memory.selectorCooldown - dt);
    }
}

void restoreHomeRole(size_t edmIndex) {
    if (kinFollowEligible(edmIndex)) {
        (void)bindKinFollow(edmIndex);
        return;
    }
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const auto& charData = edm.getCharacterDataByIndex(edmIndex);
    if (charData.homeRole != static_cast<uint8_t>(BehaviorType::None)) {
        const auto homeConfig =
            scheduledHomeConfig(edmIndex, ai.getEnvironmentSnapshot().period);
        if (homeConfig.type != BehaviorType::None &&
            homeConfig.type != BehaviorType::COUNT) {
            switchBehavior(edmIndex, homeConfig);
            return;
        }
    }
    if (auto* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex))) {
        switchBehavior(edmIndex, need->returnBehavior);
        return;
    }
    switchBehavior(edmIndex, BehaviorType::Idle);
}

namespace {

float clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

bool isScoredOverrideType(BehaviorType type) {
    return type == BehaviorType::Flee || type == BehaviorType::Attack ||
        type == BehaviorType::Forage;
}

BehaviorType argmaxOverride(float fleeScore, float attackScore, float forageScore) {
    // Ties: Flee > Attack > Forage
    BehaviorType best = BehaviorType::Flee;
    float bestScore = fleeScore;
    if (attackScore > bestScore) {
        best = BehaviorType::Attack;
        bestScore = attackScore;
    }
    if (forageScore > bestScore) {
        best = BehaviorType::Forage;
    }
    return best;
}

float scoreForOverrideType(BehaviorType type, float fleeScore, float attackScore,
    float forageScore) {
    switch (type) {
        case BehaviorType::Flee:
            return fleeScore;
        case BehaviorType::Attack:
            return attackScore;
        case BehaviorType::Forage:
            return forageScore;
        default:
            return 0.0f;
    }
}

} // namespace

bool coarseFleeBeatsAttack(const NPCMemoryData& memory,
    const CharacterData& character, float cautionScale) {
    const float maxHealth = std::max(character.maxHealth, 1e-3f);
    const float healthFrac = clamp01(character.health / maxHealth);
    const float caution = std::max(0.0f, cautionScale);
    const float fleeRaw = std::max(memory.emotions.fear, 1.0f - healthFrac);
    const float fleeScore =
        clamp01(fleeRaw * (1.0f - memory.personality.bravery) * caution);
    const float attackScore = clamp01(
        memory.personality.aggression * (0.5f + 0.5f * memory.emotions.aggression));
    return fleeScore > attackScore;
}

bool selectBehaviorIfNeeded(BehaviorContext& ctx) {
    refreshScarcityGoal(ctx);
    const bool kinEligible = kinFollowEligible(ctx.edmIndex);
    if (ctx.memoryData.selectorCooldown > 0.0f) {
        if (kinEligible &&
            EntityDataManager::Instance().getBehaviorConfigRef(ctx.edmIndex).type ==
                BehaviorType::Follow) {
            if (bindKinFollow(ctx.edmIndex)) {
                ctx.memoryData.selectorCooldown = SELECTOR_COOLDOWN_SECONDS;
            }
        }
        return false;
    }

    const auto& personality = ctx.memoryData.personality;
    const auto& emotions = ctx.memoryData.emotions;
    const float maxHealth = std::max(ctx.characterData.maxHealth, 1e-3f);
    const float healthFrac =
        clamp01(ctx.characterData.health / maxHealth);
    const float caution = std::max(0.0f, ctx.envSnapshot.cautionScale);

    const float fleeRaw = std::max(emotions.fear, 1.0f - healthFrac);
    float attackRaw = 0.0f;
    const float engageRange = HOSTILE_ENGAGE_RANGE * ctx.envSnapshot.detectionScale;
    const float rangeSq = engageRange * engageRange;
    auto& edm = EntityDataManager::Instance();
    if (ctx.hostileTowardPlayer && ctx.playerHandle.isValid()) {
        const size_t playerIdx = edm.getIndex(ctx.playerHandle);
        const float distSq =
            Vector2D::distanceSquared(ctx.transform.position, ctx.playerPosition);
        if (playerIdx != SIZE_MAX && edm.getHotDataByIndex(playerIdx).isAlive() &&
            distSq <= rangeSq) {
            attackRaw = 1.0f;
        }
    }
    if (attackRaw < 1.0f && ctx.hasHostileInRow) {
        thread_local std::vector<size_t> s_selectorHostileScan;
        AIManager::Instance().scanHostileInRadius(
            ctx.characterData.faction, ctx.transform.position, engageRange,
            s_selectorHostileScan);
        if (!s_selectorHostileScan.empty()) {
            attackRaw = 1.0f;
        }
    }

    const BehaviorType currentType = edm.getBehaviorConfigRef(ctx.edmIndex).type;
    const NeedMotiveScores motives = scoreNeedMotives(ctx);
    const float forageRaw = motives.forageRaw;
    const float huntRaw = motives.huntRaw;

    constexpr float homeRaw = 0.5f;
    const float fleeScore =
        clamp01(fleeRaw * (1.0f - personality.bravery) * caution);
    const float combatAttackScore = clamp01(
        attackRaw * personality.aggression * (0.5f + 0.5f * emotions.aggression));
    const float attackScore = std::max(combatAttackScore, huntRaw);
    const float forageScore = forageRaw;
    const float homeScore = clamp01(homeRaw + 0.5f * personality.loyalty);

    const float overrideScore = std::max({fleeScore, attackScore, forageScore});
    const BehaviorType overrideType =
        argmaxOverride(fleeScore, attackScore, forageScore);

    const BehaviorType homeRole =
        scheduledHomeRole(ctx.edmIndex, ctx.envSnapshot.period);
    const bool atHome = (currentType == homeRole);

    auto armCooldown = [&]() {
        ctx.memoryData.selectorCooldown = SELECTOR_COOLDOWN_SECONDS;
    };

    const bool huntOwns =
        huntRaw >= 1.0f && attackRaw < 1.0f && fleeScore < huntRaw;
    const bool liveCombatHold =
        attackRaw >= 1.0f || huntRaw >= 1.0f ||
        isUnderRecentAttack(ctx, RETALIATION_KEEP_SECONDS);
    const bool combatFleeHungerOwns = huntOwns || liveCombatHold ||
        overrideScore >= homeScore + SELECTOR_HYSTERESIS;

    bool kinFollowHandledHome = false;
    if (kinEligible && !combatFleeHungerOwns) {
        if (bindKinFollow(ctx.edmIndex)) {
            armCooldown();
            return true;
        }
        kinFollowHandledHome = true;
    }

    if (atHome) {
        if (huntOwns || overrideScore >= homeScore + SELECTOR_HYSTERESIS) {
            switchBehavior(ctx.edmIndex,
                huntOwns ? BehaviorType::Attack : overrideType);
            armCooldown();
            return true;
        }
        return false;
    }

    // Hold temporary combat while a live Hostile engage remains and/or while
    // inside the retaliation window (Allied standing still keeps Attack/Chase).
    if (isScoredOverrideType(currentType)) {
        // Keep Attack while engage/retaliation is live so tryEngage / selector
        // Attack is not undone by personality-scaled scores against the home
        // baseline on the next stagger tick.
        const bool holdCombat =
            (currentType == BehaviorType::Attack) && liveCombatHold;
        // A live Forage episode (motive still above 0) is not ended by loyalty.
        // Scarcity, rejection, inventory abandon, and a successful harvest own
        // that exit. Home may restore only after the motive has already dropped.
        const bool holdForageEpisode =
            (currentType == BehaviorType::Forage) && forageScore > 0.0f;
        if (!holdCombat && !holdForageEpisode &&
            homeScore >= overrideScore + SELECTOR_HYSTERESIS) {
            if (kinFollowHandledHome) {
                return false;
            }
            restoreHomeRole(ctx.edmIndex);
            armCooldown();
            return true;
        }
        const float currentOverrideEstimate =
            scoreForOverrideType(currentType, fleeScore, attackScore, forageScore);
        if (overrideType != currentType &&
            overrideScore >= currentOverrideEstimate + SELECTOR_HYSTERESIS) {
            switchBehavior(ctx.edmIndex, overrideType);
            armCooldown();
            return true;
        }
        return false;
    }

    // Chase/Guard/Patrol/Follow/etc. — away from the scored override set.
    // Treat temporary Chase like Attack for hold: do not home-restore under
    // live Hostile engage or within RETALIATION_KEEP_SECONDS.
    if (overrideScore >= homeScore + SELECTOR_HYSTERESIS) {
        switchBehavior(ctx.edmIndex, overrideType);
        armCooldown();
        return true;
    }
    if (!liveCombatHold && homeRole != BehaviorType::None &&
        homeRole != BehaviorType::COUNT &&
        homeScore >= overrideScore + SELECTOR_HYSTERESIS && currentType != homeRole) {
        if (scarcityTravelOwns(ctx)) {
            return false;
        }
        if (kinFollowHandledHome) {
            return false;
        }
        restoreHomeRole(ctx.edmIndex);
        armCooldown();
        return true;
    }
    return false;
}

Vector2D normalizeDirection(const Vector2D& vector) {
    float len = std::sqrt(vector.getX() * vector.getX() + vector.getY() * vector.getY());
    if (len < 0.0001f) return Vector2D{0.0f, 0.0f};
    return Vector2D{vector.getX() / len, vector.getY() / len};
}

float calculateAngleToTarget(const Vector2D& from, const Vector2D& to) {
    float dx = to.getX() - from.getX();
    float dy = to.getY() - from.getY();
    return std::atan2(dy, dx);
}

// ============================================================================
// COMBAT EVENT PROCESSING
// ============================================================================

// ============================================================================
// MESSAGE QUEUE FUNCTIONS
// ============================================================================

void queueBehaviorMessage(size_t edmIndex, uint8_t messageId, uint8_t param) {
    const auto& edm = EntityDataManager::Instance();
    VoidLight::AICommandBus::Instance().enqueueBehaviorMessage(
        edm.getHandle(edmIndex), edmIndex, messageId, param);
}

namespace {
thread_local std::vector<VoidLight::AICommandBus::BehaviorMessageCommand>
    t_deferredBehaviorMessages;
} // namespace

void clearPendingMessages(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    VoidLight::AICommandBus::Instance().clearBehaviorMessages(
        edm.getHandle(edmIndex), edmIndex);
    auto& data = edm.getBehaviorData(edmIndex);
    data.pendingMessageCount = 0;
}

// ============================================================================
// WORLD BOUNDS CACHE
// ============================================================================

// Updated from main thread before batch processing; read by worker threads.
// Sequential game loop ordering guarantees happens-before.
namespace {
struct CachedBounds {
    float minX{0.0f};
    float minY{0.0f};
    float maxX{0.0f};
    float maxY{0.0f};
    bool valid{false};
};
CachedBounds s_cachedBounds;
} // anonymous namespace

void cacheWorldBounds() {
    float minX, minY, maxX, maxY;
    if (WorldManager::Instance().getWorldBounds(minX, minY, maxX, maxY)) {
        s_cachedBounds.minX = minX;
        s_cachedBounds.minY = minY;
        s_cachedBounds.maxX = maxX;
        s_cachedBounds.maxY = maxY;
        s_cachedBounds.valid = true;
    }
}

bool getCachedWorldBounds(float& minX, float& minY, float& maxX, float& maxY) {
    if (!s_cachedBounds.valid) return false;
    minX = s_cachedBounds.minX;
    minY = s_cachedBounds.minY;
    maxX = s_cachedBounds.maxX;
    maxY = s_cachedBounds.maxY;
    return true;
}

// ============================================================================
// DEFERRED BEHAVIOR MESSAGE FUNCTIONS
// ============================================================================

void deferBehaviorMessage(size_t targetEdmIndex, uint8_t messageId, uint8_t param) {
    const auto& edm = EntityDataManager::Instance();
    t_deferredBehaviorMessages.push_back({edm.getHandle(targetEdmIndex), targetEdmIndex, messageId, param, 0});
}

void collectDeferredBehaviorMessages(
    std::vector<VoidLight::AICommandBus::BehaviorMessageCommand>& out) {
    out.insert(out.end(),
        std::make_move_iterator(t_deferredBehaviorMessages.begin()),
        std::make_move_iterator(t_deferredBehaviorMessages.end()));
    t_deferredBehaviorMessages.clear();
}

// ============================================================================
// EMOTION POLICY (Slice 14)
// ============================================================================

namespace {

[[nodiscard]] bool isAiRegisteredNpc(const EntityDataManager& edm, size_t edmIndex) {
    if (!edm.hasBehaviorData(edmIndex)) {
        return false;
    }
    const BehaviorConfigRef ref = edm.getBehaviorConfigRef(edmIndex);
    return ref.type != BehaviorType::None && ref.type != BehaviorType::COUNT;
}

[[nodiscard]] bool canWitnessFear(const EntityDataManager& edm, size_t edmIndex) {
    if (!AIManager::Instance().isInitialized()) {
        return false;
    }
    if (edmIndex >= edm.getHotDataArray().size() || !edm.getHotDataByIndex(edmIndex).isAlive()) {
        return false;
    }
    if (!edm.hasMemoryData(edmIndex) || !isAiRegisteredNpc(edm, edmIndex)) {
        return false;
    }
    return edm.getCharacterDataByIndex(edmIndex).faction < AIManager::MAX_FACTIONS;
}

void applyFearGap(EntityDataManager& edm, size_t receiverIdx, float neighborMax,
    float effectiveDt) {
    auto& memory = edm.getMemoryData(receiverIdx);
    const float selfFear = memory.emotions.fear;
    if (!(neighborMax > selfFear)) {
        return;
    }
    const float raw = FEAR_CONTAGION_RATE * (neighborMax - selfFear) * effectiveDt;
    const CharacterData& character = edm.getCharacterDataByIndex(receiverIdx);
    const float gain =
        scaleEmotionDelta(memory.personality, character.emotionalResilience, raw);
    edm.modifyEmotions(receiverIdx, 0.0f, gain, 0.0f, 0.0f);
}

} // namespace

float scaleEmotionDelta(const PersonalityTraits& personality, float classResilience,
    float rawDelta) {
    const float resilience = personality.getEffectiveResilience(classResilience);
    const float scale = 1.5f - resilience;
    return rawDelta * scale;
}

void rawSocialEmotionDeltas(uint8_t interactionType, float value, float& aggression,
    float& fear, float& curiosity, float& suspicion) {
    aggression = 0.0f;
    fear = 0.0f;
    curiosity = 0.0f;
    suspicion = 0.0f;

    switch (static_cast<AIManager::SocialInteractionType>(interactionType)) {
        case AIManager::SocialInteractionType::Trade:
            suspicion = -0.05f * (value > 0 ? 1.0f : -0.5f);
            break;
        case AIManager::SocialInteractionType::Gift:
            suspicion = -0.15f;
            aggression = -0.1f;
            fear = -0.05f;
            break;
        case AIManager::SocialInteractionType::Greeting:
            suspicion = -0.02f;
            break;
        case AIManager::SocialInteractionType::Help:
            suspicion = -0.2f;
            aggression = -0.15f;
            fear = -0.1f;
            break;
        case AIManager::SocialInteractionType::Theft:
            suspicion = 0.4f;
            aggression = 0.3f;
            fear = 0.1f;
            break;
        case AIManager::SocialInteractionType::Insult:
            aggression = 0.2f;
            suspicion = 0.15f;
            break;
        default:
            break;
    }
}

void applyFearContagion(size_t edmIndex, float effectiveDt) {
    auto& edm = EntityDataManager::Instance();
    if (!canWitnessFear(edm, edmIndex)) {
        return;
    }

    auto& ai = AIManager::Instance();
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    const Vector2D center = edm.getHotDataByIndex(edmIndex).transform.position;
    float neighborMax = edm.getMemoryData(edmIndex).emotions.fear;
    ai.walkAlliedInRadius(character.faction, center, HOSTILE_ENGAGE_RANGE, [&](const AISpatialGrid::Entry& entry) {
            if (entry.edmIndex == edmIndex || !entry.hasMemory) {
                return;
            }
            neighborMax = std::max(neighborMax, ai.getFearContagionSnapshot(entry.edmIndex)); }, true);
    applyFearGap(edm, edmIndex, neighborMax, effectiveDt);
}

void pushFearContagionToHibernated(std::span<const size_t> sources, float effectiveDt,
    uint64_t frameCounter, bool staggerActive) {
    auto& ai = AIManager::Instance();
    if (!ai.isInitialized() || sources.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t sourceCount = sources.size();
    if (ai.m_hibernatedContagionReceivers.size() < sourceCount) {
        ai.m_hibernatedContagionReceivers.resize(sourceCount);
    }
    for (size_t i = 0; i < sourceCount; ++i) {
        ai.m_hibernatedContagionReceivers[i].clear();
    }

    auto gatherSource = [&](size_t sourceSlot) {
        const size_t sourceIdx = sources[sourceSlot];
        if (staggerActive &&
            (sourceIdx % SELECTOR_STAGGER_MOD) != (frameCounter % SELECTOR_STAGGER_MOD)) {
            return;
        }
        if (!canWitnessFear(edm, sourceIdx)) {
            return;
        }

        const CharacterData& sourceCharacter = edm.getCharacterDataByIndex(sourceIdx);
        const Vector2D center = edm.getHotDataByIndex(sourceIdx).transform.position;
        auto& receivers = ai.m_hibernatedContagionReceivers[sourceSlot];
        ai.walkAlliedInRadius(sourceCharacter.faction, center, HOSTILE_ENGAGE_RANGE, [&](const AISpatialGrid::Entry& entry) {
                if (entry.edmIndex == sourceIdx || !entry.hasMemory) {
                    return;
                }
                if (entry.tier != static_cast<uint8_t>(SimulationTier::Hibernated)) {
                    return;
                }
                if (entry.tracked || ai.isCoarseVisitSource(entry.edmIndex)) {
                    return;
                }
                receivers.push_back(entry.edmIndex); }, true);
    };

    // Gather may thread. Do not learn, reset, or hill-climb
    // SystemType::BackgroundSim: BSM visits own that state, and a smaller
    // Active source count would drop the visit threshold back into learning.
    constexpr size_t GATHER_THREAD_MIN_SOURCES = 100;
    constexpr size_t GATHER_MIN_ITEMS_PER_BATCH = 8;
    auto& threadSystem = VoidLight::ThreadSystem::Instance();
    const size_t optimalWorkerCount =
        VoidLight::WorkerBudgetManager::Instance().getOptimalWorkers(
            VoidLight::SystemType::AI, sourceCount);
    const bool useThreading = VoidLight::ThreadSystem::Exists() &&
        threadSystem.getThreadCount() > 1 &&
        sourceCount >= GATHER_THREAD_MIN_SOURCES &&
        optimalWorkerCount > 1;

    if (useThreading) {
        size_t batchCount = optimalWorkerCount;
        const size_t maxBatches =
            std::max(size_t{1}, sourceCount / GATHER_MIN_ITEMS_PER_BATCH);
        batchCount = std::min(batchCount, maxBatches);
        if (optimalWorkerCount >= 2 &&
            sourceCount >= GATHER_MIN_ITEMS_PER_BATCH * 2) {
            batchCount = std::max(batchCount, size_t{2});
        } else {
            batchCount = std::max(batchCount, size_t{1});
        }
        const size_t batchSize = (sourceCount + batchCount - 1) / batchCount;
        ai.m_hibernatedContagionFutures.clear();
        ai.m_hibernatedContagionFutures.reserve(batchCount);
        const size_t remaining = sourceCount % batchCount;
        for (size_t batch = 0; batch < batchCount; ++batch) {
            size_t startIdx = batch * batchSize;
            size_t endIdx = startIdx + batchSize;
            if (batch == batchCount - 1) {
                endIdx += remaining;
            }
            if (startIdx >= endIdx || startIdx >= sourceCount) {
                continue;
            }
            endIdx = std::min(endIdx, sourceCount);
            ai.m_hibernatedContagionFutures.push_back(threadSystem.enqueueTaskWithResult(
                [gatherSource, startIdx, endIdx]() {
                    for (size_t sourceSlot = startIdx; sourceSlot < endIdx; ++sourceSlot) {
                        gatherSource(sourceSlot);
                    }
                },
                VoidLight::TaskPriority::Low, "FearContagion_Gather"));
        }
        for (auto& future : ai.m_hibernatedContagionFutures) {
            if (future.valid()) {
                future.get();
            }
        }
        ai.m_hibernatedContagionFutures.clear();
    } else {
        for (size_t sourceSlot = 0; sourceSlot < sourceCount; ++sourceSlot) {
            gatherSource(sourceSlot);
        }
    }

    for (size_t sourceSlot = 0; sourceSlot < sourceCount; ++sourceSlot) {
        const size_t sourceIdx = sources[sourceSlot];
        if (staggerActive &&
            (sourceIdx % SELECTOR_STAGGER_MOD) != (frameCounter % SELECTOR_STAGGER_MOD)) {
            continue;
        }
        if (!canWitnessFear(edm, sourceIdx)) {
            continue;
        }
        const float sourceFear = edm.getMemoryData(sourceIdx).emotions.fear;
        for (size_t receiverIdx : ai.m_hibernatedContagionReceivers[sourceSlot]) {
            applyFearGap(edm, receiverIdx, sourceFear, effectiveDt);
        }
    }
}

} // namespace Behaviors
