/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/BehaviorExecutors.hpp"
#include "ai/RoleSchedule.hpp"
#include "ai/SeasonHerd.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include <cmath>
#include <random>

// Static thread-local RNG pool for memory optimization and thread safety
namespace {
thread_local std::mt19937 s_rng{std::random_device{}()};
thread_local std::uniform_real_distribution<float> s_angleDistribution{0.0f, 2.0f * static_cast<float>(M_PI)};
thread_local std::uniform_real_distribution<float> s_radiusDistribution{0.0f, 1.0f};
thread_local std::uniform_real_distribution<float> s_frequencyVariation{0.5f, 1.5f};

Vector2D generateRandomOffset(float idleRadius) {
    float angle = s_angleDistribution(s_rng);
    float radius = s_radiusDistribution(s_rng) * idleRadius;
    return Vector2D(radius * std::cos(angle), radius * std::sin(angle));
}

float getRandomMovementInterval(float movementFrequency) {
    if (movementFrequency <= 0.0f)
        return std::numeric_limits<float>::max();
    float baseInterval = 1.0f / movementFrequency;
    return baseInterval * s_frequencyVariation(s_rng);
}

float getRandomTurnInterval(float turnFrequency) {
    if (turnFrequency <= 0.0f)
        return std::numeric_limits<float>::max();
    float baseInterval = 1.0f / turnFrequency;
    return baseInterval * s_frequencyVariation(s_rng);
}

void initializeIdleState(const Vector2D& position, VoidLight::IdleStateData& idle,
    const VoidLight::IdleBehaviorConfig& config) {
    idle.originalPosition = position;
    idle.currentOffset = Vector2D(0, 0);
    idle.movementTimer = 0.0f;
    idle.turnTimer = 0.0f;
    idle.movementInterval = getRandomMovementInterval(config.movementFrequency);
    idle.turnInterval = getRandomTurnInterval(config.turnFrequency);
    idle.currentAngle = 0.0f;
    idle.initialized = true;
}

void updateStationary(BehaviorContext& ctx) {
    ctx.transform.velocity = Vector2D(0, 0);
}

void updateIdleBurstMotion(BehaviorContext& ctx, VoidLight::IdleStateData& idle,
    float movementFrequency, float idleRadius, float moveSpeed, const Vector2D& origin) {
    // Drive toward a random offset inside idleRadius, then stop until the next interval.
    // Uses IdleStateData::currentOffset as the active target relative to origin.
    // origin is originalPosition unless SeasonHerd owns a live herd home.
    constexpr float kArrivalRadius = 2.0f;
    constexpr float kArrivalRadiusSq = kArrivalRadius * kArrivalRadius;

    const Vector2D target = origin + idle.currentOffset;
    const Vector2D toTarget = target - ctx.transform.position;
    const float distSq = toTarget.lengthSquared();
    const bool hasTarget = idle.currentOffset.lengthSquared() > 0.0001f;

    if (hasTarget && distSq > kArrivalRadiusSq) {
        const float dist = std::sqrt(distSq);
        ctx.transform.velocity = toTarget * (moveSpeed / dist);
        return;
    }

    // Arrived or no target: stop and wait for the next burst.
    ctx.transform.velocity = Vector2D(0, 0);
    if (hasTarget) {
        idle.currentOffset = Vector2D(0, 0);
    }

    idle.movementTimer += ctx.deltaTime;
    if (movementFrequency <= 0.0f || idle.movementTimer < idle.movementInterval) {
        return;
    }

    idle.currentOffset = generateRandomOffset(idleRadius);
    idle.movementTimer = 0.0f;
    idle.movementInterval = getRandomMovementInterval(movementFrequency);

    const Vector2D newTarget = origin + idle.currentOffset;
    const Vector2D toNew = newTarget - ctx.transform.position;
    const float newDistSq = toNew.lengthSquared();
    if (newDistSq > kArrivalRadiusSq) {
        const float newDist = std::sqrt(newDistSq);
        ctx.transform.velocity = toNew * (moveSpeed / newDist);
    } else {
        idle.currentOffset = Vector2D(0, 0);
    }
}

void updateSubtleSway(BehaviorContext& ctx, const VoidLight::IdleBehaviorConfig& config,
    VoidLight::IdleStateData& idle, const Vector2D& origin) {
    updateIdleBurstMotion(ctx, idle, config.movementFrequency, config.idleRadius, config.swaySpeed,
        origin);
}

void updateOccasionalTurn(BehaviorContext& ctx, const VoidLight::IdleBehaviorConfig& config,
    VoidLight::IdleStateData& idle) {
    idle.turnTimer += ctx.deltaTime;

    if (config.turnFrequency > 0.0f && idle.turnTimer >= idle.turnInterval) {
        idle.currentAngle = s_angleDistribution(s_rng);
        idle.turnTimer = 0.0f;
        idle.turnInterval = getRandomTurnInterval(config.turnFrequency);
    }

    ctx.transform.velocity = Vector2D(0, 0);
}

void updateLightFidget(BehaviorContext& ctx, const VoidLight::IdleBehaviorConfig& config,
    VoidLight::IdleStateData& idle, const Vector2D& origin) {
    updateIdleBurstMotion(ctx, idle, config.movementFrequency, config.idleRadius, config.fidgetSpeed,
        origin);

    idle.turnTimer += ctx.deltaTime;
    if (config.turnFrequency > 0.0f && idle.turnTimer >= idle.turnInterval) {
        idle.currentAngle = s_angleDistribution(s_rng);
        idle.turnTimer = 0.0f;
        idle.turnInterval = getRandomTurnInterval(config.turnFrequency);
    }
}

} // anonymous namespace

namespace Behaviors {

void initIdle(size_t edmIndex, const VoidLight::IdleBehaviorConfig& config, VoidLight::IdleStateData& state) {
    auto& edm = EntityDataManager::Instance();
    edm.initBehaviorData(edmIndex, BehaviorType::Idle);
    auto& sharedState = edm.getBehaviorData(edmIndex);
    const auto& charData = edm.getCharacterDataByIndex(edmIndex);

    // Cache moveSpeed from CharacterData (one-time cost)
    sharedState.moveSpeed = charData.moveSpeed;

    Vector2D anchor = Behaviors::seasonHerdInitAnchor(edmIndex);
    // Merchant return-to-post: after home restore, walk Idle burst motion toward
    // need.home when leashed (Slice 7). After scarcity arrival, keep the current
    // position so the merchant does not walk back into a still-scarce home.
    // Shelter keeps the current position so a storm does not snap Idle back home.
    if (charData.isMerchant() &&
        !scheduleShelterOwns(edmIndex, AIManager::Instance().getPublishedWeather())) {
        if (const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(edmIndex))) {
            if (Behaviors::merchantIdleAnchorsToHome(*need)) {
                anchor = need->home;
            }
        }
    }
    initializeIdleState(anchor, state, config);
    sharedState.setInitialized(true);
}

void executeIdle(BehaviorContext& ctx, const VoidLight::IdleBehaviorConfig& config,
    VoidLight::IdleStateData& state) {
    auto& shared = ctx.sharedState;
    if (!shared.isValid()) return;

    if (!shared.isInitialized()) {
        initializeIdleState(Behaviors::seasonHerdInitAnchor(ctx.edmIndex), state, config);
        shared.setInitialized(true);
    }

    // Process pending behavior messages
    for (uint8_t i = 0; i < shared.pendingMessageCount; ++i) {
        switch (shared.pendingMessages[i].messageId) {
            case BehaviorMessage::PANIC:
                // Panic overrides everything — flee regardless of bravery
                shared.pendingMessageCount = 0;
                switchBehavior(ctx.edmIndex, BehaviorType::Flee);
                return;
            case BehaviorMessage::CALM_DOWN:
                // Clear fear so NPC doesn't re-trigger flee from residual emotion
                if (ctx.memoryData.isValid()) {
                    ctx.memoryData.emotions.fear = std::max(0.0f, ctx.memoryData.emotions.fear - 0.5f);
                }
                break;
            case BehaviorMessage::RAISE_ALERT:
                if (ctx.memoryData.personality.bravery < 0.4f) {
                    shared.pendingMessageCount = 0;
                    switchBehavior(ctx.edmIndex, BehaviorType::Flee);
                    return;
                }
                break;
            default: break;
        }
    }
    shared.pendingMessageCount = 0;

    // Combat reaction: recent combat memory drives self-preservation/retaliation.
    if (isUnderRecentAttack(ctx, 2.0f)) {
        if (shouldRetaliate(ctx)) {
            switchBehavior(ctx.edmIndex, BehaviorType::Chase);
        } else {
            switchBehavior(ctx.edmIndex, BehaviorType::Flee);
        }
        return;
    }
    if (shouldFleeFromFear(ctx)) {
        switchBehavior(ctx.edmIndex, BehaviorType::Flee);
        return;
    }
    if (tryEngageHostileInRange(ctx)) {
        return;
    }
    if (shouldStartForage(ctx, BehaviorType::Idle)) {
        return;
    }
    if (tryActiveScarcityTravel(ctx)) {
        return;
    }
    if (tryActiveShelterTravel(ctx)) {
        return;
    }
    releaseShelterAnchor(ctx.edmIndex);

    Vector2D burstOrigin = state.originalPosition;
    Vector2D seasonHome{};
    if (Behaviors::trySeasonHerdHome(ctx.edmIndex, ctx.publishedSeason, seasonHome)) {
        burstOrigin = seasonHome;
    }

    // Execute behavior based on current mode
    switch (static_cast<VoidLight::IdleBehaviorConfig::IdleMode>(config.mode)) {
        case VoidLight::IdleBehaviorConfig::IdleMode::STATIONARY:
            updateStationary(ctx);
            break;
        case VoidLight::IdleBehaviorConfig::IdleMode::SUBTLE_SWAY:
            updateSubtleSway(ctx, config, state, burstOrigin);
            break;
        case VoidLight::IdleBehaviorConfig::IdleMode::OCCASIONAL_TURN:
            updateOccasionalTurn(ctx, config, state);
            break;
        case VoidLight::IdleBehaviorConfig::IdleMode::LIGHT_FIDGET:
            updateLightFidget(ctx, config, state, burstOrigin);
            break;
    }
}

} // namespace Behaviors
