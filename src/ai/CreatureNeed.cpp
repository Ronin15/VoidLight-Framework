/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/CreatureNeed.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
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

} // namespace

namespace Behaviors {

void tickNeed(NpcNeedData& need, float deltaTime) {
    need.pressure = std::min(1.0f, need.pressure + NEED_PRESSURE_PER_SECOND * deltaTime);
    if (need.retryCooldown > 0.0f) {
        need.retryCooldown = std::max(0.0f, need.retryCooldown - deltaTime);
    }
}

bool hasForageCandidate(const BehaviorContext& ctx) {
    const NpcNeedData* need = ctx.needs.get(static_cast<uint32_t>(ctx.edmIndex));
    if (!need) {
        return false;
    }
    return findForageTarget(ctx.harvestables, ctx.transform.position,
               VoidLight::HarvestCommit::SCARCITY_RADIUS, EntityHandle{}, *need) !=
        SIZE_MAX;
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
    NeedMotiveScores scores;
    auto& edm = EntityDataManager::Instance();
    const BehaviorType currentType = edm.getBehaviorConfigRef(ctx.edmIndex).type;

    if (!creatureHunts(ctx.edmIndex) &&
        ctx.characterData.category == CreatureCategory::NPC) {
        if (const NpcNeedData* need =
                ctx.needs.get(static_cast<uint32_t>(ctx.edmIndex))) {
            if (need->pressure >= FORAGE_ENTER_THRESHOLD && need->retryCooldown <= 0.0f) {
                if (hasForageCandidate(ctx)) {
                    scores.forageRaw = need->pressure;
                } else if (currentType == BehaviorType::Forage) {
                    scores.forageRaw = need->pressure;
                }
            }
        }
    }

    if (!huntReady(ctx.edmIndex)) {
        return scores;
    }

    const float range = HOSTILE_ENGAGE_RANGE * ctx.envSnapshot.detectionScale;
    if (findNearestPreyIndex(ctx.edmIndex, ctx.transform.position, range) != SIZE_MAX) {
        scores.huntRaw = 1.0f;
    }
    return scores;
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
    if (preyIdx == SIZE_MAX) {
        return false;
    }
    return ai.getPublishedNpcPosition(preyIdx, outPreyPos);
}

bool coarseWanderUsesNeedHome(size_t index) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.hasNpcNeed(index) || creatureHunts(index)) {
        return false;
    }
    return edm.getCharacterDataByIndex(index).category == CreatureCategory::NPC;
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
