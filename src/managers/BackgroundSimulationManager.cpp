/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "managers/BackgroundSimulationManager.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/BehaviorStateData.hpp"
#include "ai/EnvironmentModifiers.hpp"
#include "ai/FactionStance.hpp"
#include "core/Logger.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/PathfinderManager.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace {

// Same axis clamp as AIManager::update movement. A clamped axis zeroes that
// velocity component. Coarse forage travel is clamped.
void clampBackgroundPosition(TransformData& transform, const EntityHotData& hot,
    float worldWidth, float worldHeight) {
    const float halfW = hot.halfWidth;
    const float halfH = hot.halfHeight;
    float minX = halfW;
    float maxX = worldWidth - halfW;
    float minY = halfH;
    float maxY = worldHeight - halfH;
    if (maxX < minX) {
        minX = worldWidth * 0.5f;
        maxX = minX;
    }
    if (maxY < minY) {
        minY = worldHeight * 0.5f;
        maxY = minY;
    }

    const float x = transform.position.getX();
    const float y = transform.position.getY();
    const float clampedX = std::clamp(x, minX, maxX);
    const float clampedY = std::clamp(y, minY, maxY);
    transform.position.setX(clampedX);
    transform.position.setY(clampedY);
    if (clampedX != x) {
        transform.velocity.setX(0.0f);
    }
    if (clampedY != y) {
        transform.velocity.setY(0.0f);
    }
}

float coarseMoveSpeed(EntityDataManager& edm, size_t index, float moveSpeedScale) {
    float moveSpeed = edm.getBehaviorData(index).moveSpeed;
    if (moveSpeed == 0.0f) {
        moveSpeed = edm.getCharacterDataByIndex(index).moveSpeed;
    }
    return moveSpeed * moveSpeedScale;
}

bool integrateToward(TransformData& transform, const Vector2D& goal, float speed,
    float deltaTime, float arrivalRadius) {
    const Vector2D offset = goal - transform.position;
    const float distance = offset.length();
    if (distance <= arrivalRadius || distance <= 0.001f) {
        transform.velocity = Vector2D(0.0f, 0.0f);
        return true;
    }
    transform.velocity = offset.normalized() * speed;
    transform.position = transform.position + (transform.velocity * deltaTime);
    return false;
}

void coastVelocity(TransformData& transform, float deltaTime) {
    constexpr float VELOCITY_DECAY = 0.98f;
    constexpr float MIN_VELOCITY_SQ = 0.1f;
    const float velX = transform.velocity.getX();
    const float velY = transform.velocity.getY();
    const float velMagSq = velX * velX + velY * velY;
    if (velMagSq > MIN_VELOCITY_SQ) {
        transform.position = transform.position + (transform.velocity * deltaTime);
        transform.velocity = transform.velocity * VELOCITY_DECAY;
    } else {
        transform.velocity = Vector2D(0.0f, 0.0f);
    }
}

} // namespace


// ============================================================================
// LIFECYCLE
// ============================================================================

bool BackgroundSimulationManager::init() {
    if (m_initialized.load(std::memory_order_acquire)) {
        BGSIM_WARN("BackgroundSimulationManager already initialized");
        return true;
    }

    // Verify dependencies
    if (!EntityDataManager::Instance().isInitialized()) {
        BGSIM_ERROR("EntityDataManager must be initialized before BackgroundSimulationManager");
        return false;
    }

    // Reset state (clean() sets m_isShutdown=true, must reset here)
    m_isShutdown.store(false, std::memory_order_release);
    m_tiersDirty.store(true, std::memory_order_release);
    m_referencePointSet = false;
    m_framesSinceTierUpdate = 0;
    m_moveSpeedScale = 1.0f;
    m_cautionScale = 1.0f;
    m_worldWidth = 32000.0f;
    m_worldHeight = 32000.0f;
    m_hasCoarseWork.store(false, std::memory_order_release);
    m_globallyPaused.store(false, std::memory_order_release);
    m_middleCursor = 0;
    m_middleVisitCarry = 0.0f;
    m_farCursor = 0;
    m_farVisitCarry = 0.0f;
    m_seenIdentityEpoch = 0;
    m_farListDirty = true;
    m_aiCachesReady = false;

    // Reserve buffers
    m_backgroundIndices.reserve(10000); // Expect up to 10K background entities
    m_middleVisitIndices.reserve(10000);
    m_farTrackedIndices.reserve(10000);
    m_farVisitIndices.reserve(10000);
    m_batchFutures.reserve(16); // Reasonable batch count

    m_initialized.store(true, std::memory_order_release);
    BGSIM_INFO("BackgroundSimulationManager initialized successfully");
    return true;
}

void BackgroundSimulationManager::clean() {
    if (!m_initialized.load(std::memory_order_acquire)) {
        return;
    }

    BGSIM_INFO("Cleaning up BackgroundSimulationManager...");

    // Mark as shutdown to prevent new work
    m_isShutdown.store(true, std::memory_order_release);

    // Wait for any pending async work
    waitForAsyncCompletion();

    // Clear buffers
    m_backgroundIndices.clear();
    m_backgroundIndices.shrink_to_fit();
    m_middleVisitIndices.clear();
    m_middleVisitIndices.shrink_to_fit();
    m_middleCursor = 0;
    m_middleVisitCarry = 0.0f;
    m_farTrackedIndices.clear();
    m_farTrackedIndices.shrink_to_fit();
    m_farVisitIndices.clear();
    m_farVisitIndices.shrink_to_fit();
    m_farCursor = 0;
    m_farVisitCarry = 0.0f;
    m_farListDirty = true;
    m_aiCachesReady = false;

    m_moveSpeedScale = 1.0f;
    m_cautionScale = 1.0f;
    m_worldWidth = 32000.0f;
    m_worldHeight = 32000.0f;

    m_initialized.store(false, std::memory_order_release);
    BGSIM_INFO("BackgroundSimulationManager cleaned up");
}

void BackgroundSimulationManager::prepareForStateTransition() {
    BGSIM_INFO("Preparing for state transition...");
    waitForAsyncCompletion();
    m_backgroundIndices.clear();
    m_middleVisitIndices.clear();
    m_middleCursor = 0;
    m_middleVisitCarry = 0.0f;
    m_farTrackedIndices.clear();
    m_farVisitIndices.clear();
    m_farCursor = 0;
    m_farVisitCarry = 0.0f;
    m_farListDirty = true;
    m_aiCachesReady = false;
    m_tiersDirty.store(true, std::memory_order_release);
    m_framesSinceTierUpdate = 0;
    m_referencePointSet = false; // Force reference point update on next state
    m_moveSpeedScale = 1.0f;
    m_cautionScale = 1.0f;
    m_worldWidth = 32000.0f;
    m_worldHeight = 32000.0f;
    BGSIM_INFO("State transition preparation complete");
}

// ============================================================================
// MAIN UPDATE - Unified tier recalc + background entity processing
// ============================================================================

void BackgroundSimulationManager::update(const Vector2D& referencePoint, float deltaTime) {
    // === CRITICAL: Early exit checks FIRST - match all other managers ===
    // When paused: NO work at all (no frame counter, no tier check, nothing)
    if (!m_initialized.load(std::memory_order_acquire) ||
        m_isShutdown.load(std::memory_order_acquire) ||
        m_globallyPaused.load(std::memory_order_acquire)) {
        return; // Complete skip - zero CPU cycles when paused
    }

    // === PHASE 1: Periodic tier recalculation (every 120 frames) ===
    m_framesSinceTierUpdate++;
    bool needsTierUpdate = m_tiersDirty.load(std::memory_order_acquire) ||
        m_framesSinceTierUpdate >= TIER_UPDATE_INTERVAL;

    if (needsTierUpdate) {
        setReferencePoint(referencePoint);
        updateTiers();
        m_framesSinceTierUpdate = 0;
        m_tiersDirty.store(false, std::memory_order_release);
        m_farListDirty = true;
    }

    auto& edm = EntityDataManager::Instance();
    if (m_farListDirty || edm.actorIdentityEpoch() != m_seenIdentityEpoch) {
        rebuildFarTrackedIndices();
    }

    const auto backgroundSpan = edm.getBackgroundIndices();
    m_hasCoarseWork.store(!backgroundSpan.empty() || !m_farTrackedIndices.empty(),
        std::memory_order_release);

    // === PHASE 2: Coarse step (middle 10 Hz, far ~1 Hz) ===
    if (!m_hasCoarseWork.load(std::memory_order_acquire)) {
        return;
    }

    m_aiCachesReady = false;
    if (AIManager::Instance().isInitialized()) {
        AIManager::Instance().publishCoarseFrameCaches();
        m_aiCachesReady = true;
    }
    publishBackgroundFrameCaches();

    if (deltaTime > 0.0f) {
        processMiddleBand(deltaTime);
        processFarTracked(deltaTime);
    }

    commitCoarseCommandBus();
}

void BackgroundSimulationManager::publishBackgroundFrameCaches() {
    m_moveSpeedScale = 1.0f;
    m_cautionScale = 1.0f;
    if (AIManager::Instance().isInitialized()) {
        const EnvironmentSnapshot& snapshot = AIManager::Instance().getEnvironmentSnapshot();
        m_moveSpeedScale = snapshot.moveSpeedScale;
        m_cautionScale = snapshot.cautionScale;
    }

    m_worldWidth = 32000.0f;
    m_worldHeight = 32000.0f;
    PathfinderManager& pathfinder = PathfinderManager::Instance();
    if (pathfinder.isInitialized()) {
        float width = 0.0f;
        float height = 0.0f;
        if (pathfinder.getCachedWorldBounds(width, height) && width > 0.0f && height > 0.0f) {
            m_worldWidth = width;
            m_worldHeight = height;
        }
    }
}

void BackgroundSimulationManager::rebuildFarTrackedIndices() {
    auto& edm = EntityDataManager::Instance();
    const auto hibernated = edm.getHibernatedIndices();
    m_farTrackedIndices.clear();
    for (size_t index : hibernated) {
        const auto& hot = edm.getHotDataByIndex(index);
        if (!hot.isAlive() || hot.kind != EntityKind::NPC) {
            continue;
        }
        if (edm.isTrackedActor(index)) {
            m_farTrackedIndices.push_back(index);
        }
    }
    if (m_farCursor >= m_farTrackedIndices.size()) {
        m_farCursor = 0;
    }
    m_seenIdentityEpoch = edm.actorIdentityEpoch();
    m_farListDirty = false;
}

void BackgroundSimulationManager::processIndexList(float deltaTime,
    std::vector<size_t>& indices) {
    auto t0 = std::chrono::steady_clock::now();
    const size_t entityCount = indices.size();
    if (entityCount == 0) {
        m_perf.lastEntitiesProcessed = 0;
        m_perf.lastUpdateMs = 0.0;
        return;
    }

    auto& budgetMgr = VoidLight::WorkerBudgetManager::Instance();
    auto decision = budgetMgr.shouldUseThreading(
        VoidLight::SystemType::BackgroundSim, entityCount);
    bool useThreading = decision.shouldThread;
    size_t actualBatchCount = 1;
    std::chrono::steady_clock::time_point batchStart;
    std::chrono::steady_clock::time_point batchEnd;

    if (useThreading) {
        size_t optimalWorkerCount = budgetMgr.getOptimalWorkers(
            VoidLight::SystemType::BackgroundSim, entityCount);
        auto [batchCount, batchSize] = budgetMgr.getBatchStrategy(
            VoidLight::SystemType::BackgroundSim, entityCount, optimalWorkerCount);
        batchStart = std::chrono::steady_clock::now();
        processMultiThreaded(deltaTime, indices, batchCount, batchSize);
        batchEnd = std::chrono::steady_clock::now();
        m_perf.lastWasThreaded = true;
        m_perf.lastBatchCount = batchCount;
        actualBatchCount = batchCount;
    } else {
        batchStart = std::chrono::steady_clock::now();
        processSingleThreaded(deltaTime, indices);
        batchEnd = std::chrono::steady_clock::now();
        m_perf.lastWasThreaded = false;
        m_perf.lastBatchCount = 1;
    }

    auto t1 = std::chrono::steady_clock::now();
    double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double batchMs = std::chrono::duration<double, std::milli>(batchEnd - batchStart).count();
    m_perf.lastEntitiesProcessed = entityCount;
    m_perf.lastUpdateMs = elapsedMs;
    m_perf.updateAverage(elapsedMs);
    budgetMgr.reportExecution(VoidLight::SystemType::BackgroundSim,
        entityCount, useThreading, actualBatchCount, batchMs);
}

void BackgroundSimulationManager::processMiddleBand(float deltaTime) {
    auto& edm = EntityDataManager::Instance();
    const auto backgroundSpan = edm.getBackgroundIndices();
    m_backgroundIndices.clear();
    m_backgroundIndices.insert(m_backgroundIndices.end(),
        backgroundSpan.begin(), backgroundSpan.end());

    const size_t middleCount = m_backgroundIndices.size();
    if (middleCount == 0) {
        m_middleCursor = 0;
        m_middleVisitCarry = 0.0f;
        return;
    }
    if (m_middleCursor >= middleCount) {
        m_middleCursor = 0;
    }

    m_middleVisitCarry += deltaTime * static_cast<float>(middleCount) / m_updateInterval;
    const size_t visit = static_cast<size_t>(std::floor(m_middleVisitCarry));
    m_middleVisitCarry -= static_cast<float>(visit);
    if (visit == 0) {
        return;
    }

    m_middleVisitIndices.clear();
    for (size_t i = 0; i < visit; ++i) {
        m_middleVisitIndices.push_back(m_backgroundIndices[m_middleCursor]);
        m_middleCursor = (m_middleCursor + 1) % middleCount;
    }
    if (m_aiCachesReady) {
        AIManager::Instance().publishFearContagionSnapshot(
            m_middleVisitIndices, m_updateInterval);
        AIManager::Instance().publishCoarseVisitSources(m_middleVisitIndices);
    }
    processIndexList(m_updateInterval, m_middleVisitIndices);
    if (m_aiCachesReady) {
        Behaviors::pushFearContagionToHibernated(
            m_middleVisitIndices, m_updateInterval, 0, false);
    }
}

void BackgroundSimulationManager::processFarTracked(float deltaTime) {
    const size_t farCount = m_farTrackedIndices.size();
    if (farCount == 0) {
        return;
    }

    m_farVisitCarry += deltaTime * static_cast<float>(farCount) / FAR_INTERVAL_SECONDS;
    const size_t visit = static_cast<size_t>(std::floor(m_farVisitCarry));
    m_farVisitCarry -= static_cast<float>(visit);
    if (visit == 0) {
        return;
    }

    m_farVisitIndices.clear();
    for (size_t i = 0; i < visit; ++i) {
        m_farVisitIndices.push_back(m_farTrackedIndices[m_farCursor]);
        m_farCursor = (m_farCursor + 1) % farCount;
    }
    if (m_aiCachesReady) {
        AIManager::Instance().publishFearContagionSnapshot(
            m_farVisitIndices, FAR_INTERVAL_SECONDS);
        AIManager::Instance().publishCoarseVisitSources(m_farVisitIndices);
    }
    processIndexList(FAR_INTERVAL_SECONDS, m_farVisitIndices);
    if (m_aiCachesReady) {
        Behaviors::pushFearContagionToHibernated(
            m_farVisitIndices, FAR_INTERVAL_SECONDS, 0, false);
    }
}

void BackgroundSimulationManager::commitCoarseCommandBus() {
    if (!AIManager::Instance().isInitialized()) {
        return;
    }
    AIManager::Instance().commitQueuedHarvests();
    AIManager::Instance().commitQueuedBehaviorTransitions();
}

void BackgroundSimulationManager::waitForAsyncCompletion() {
    std::lock_guard<std::mutex> lock(m_futuresMutex);
    for (auto& future : m_batchFutures) {
        if (future.valid()) {
            future.wait();
        }
    }
    m_batchFutures.clear();
}

// ============================================================================
// TIER MANAGEMENT
// ============================================================================

void BackgroundSimulationManager::setReferencePoint(const Vector2D& position) {
    // First call: always set reference point (m_referencePointSet starts false)
    if (!m_referencePointSet) {
        m_referencePoint = position;
        m_referencePointSet = true;
        m_tiersDirty.store(true, std::memory_order_release);
        return;
    }

    // Subsequent calls: only update if moved significantly (avoid excessive tier recalcs)
    float dx = position.getX() - m_referencePoint.getX();
    float dy = position.getY() - m_referencePoint.getY();
    float distSq = dx * dx + dy * dy;

    // Threshold: 32 units movement triggers tier recalculation (1-2 tiles)
    constexpr float MOVEMENT_THRESHOLD_SQ = 32.0f * 32.0f;

    if (distSq > MOVEMENT_THRESHOLD_SQ) {
        m_referencePoint = position;
        m_tiersDirty.store(true, std::memory_order_release);
    }
}

void BackgroundSimulationManager::updateTiers() {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        return;
    }

    // Delegate to EntityDataManager
    edm.updateSimulationTiers(m_referencePoint, m_activeRadius, m_backgroundRadius);
}

// ============================================================================
// BATCH PROCESSING (follows AIManager pattern)
// ============================================================================

void BackgroundSimulationManager::processSingleThreaded(float deltaTime,
    const std::vector<size_t>& indices) {
    processBatch(deltaTime, indices, 0, indices.size());
}

void BackgroundSimulationManager::processMultiThreaded(float deltaTime,
    const std::vector<size_t>& indices,
    size_t batchCount,
    size_t batchSize) {
    auto& threadSystem = VoidLight::ThreadSystem::Instance();

    // Clear previous futures (reuse capacity)
    {
        std::lock_guard<std::mutex> lock(m_futuresMutex);
        m_batchFutures.clear();
        m_batchFutures.reserve(batchCount);
    }

    const size_t totalCount = indices.size();
    size_t remainingEntities = totalCount % batchCount;

    for (size_t batch = 0; batch < batchCount; ++batch) {
        size_t startIdx = batch * batchSize;
        size_t endIdx = startIdx + batchSize;

        // Add remaining entities to last batch
        if (batch == batchCount - 1) {
            endIdx += remainingEntities;
        }

        if (startIdx >= endIdx || startIdx >= totalCount) continue;
        endIdx = std::min(endIdx, totalCount);

        // Submit task with future for completion tracking (follows AIManager pattern)
        auto future = threadSystem.enqueueTaskWithResult(
            [this, deltaTime, &indices, startIdx, endIdx]() -> void {
                try {
                    processBatch(deltaTime, indices, startIdx, endIdx);
                } catch (const std::exception& e) {
                    BGSIM_ERROR(std::format("Exception in background sim batch: {}", e.what()));
                } catch (...) {
                    BGSIM_ERROR("Unknown exception in background sim batch");
                }
            },
            VoidLight::TaskPriority::Low, // Background sim is low priority
            "BGSim_Batch");

        {
            std::lock_guard<std::mutex> lock(m_futuresMutex);
            m_batchFutures.push_back(std::move(future));
        }
    }

    // Wait for all batches to complete
    waitForAsyncCompletion();
}

void BackgroundSimulationManager::processBatch(float deltaTime,
    const std::vector<size_t>& indices,
    size_t startIdx,
    size_t endIdx) {
    auto& edm = EntityDataManager::Instance();

    for (size_t i = startIdx; i < endIdx; ++i) {
        size_t index = indices[i];

        // Get entity kind to determine simulation type
        const auto& hot = edm.getHotDataByIndex(index);

        if (!hot.isAlive()) continue;

        switch (hot.kind) {
            case EntityKind::NPC:
                simulateCoarseNPC(deltaTime, index);
                break;
            case EntityKind::DroppedItem:
                simulateItem(deltaTime, index);
                break;
            // Projectiles and AreaEffects should always be Active tier
            // Containers, Harvestables, Props, Triggers don't need background sim
            default:
                break;
        }
    }
}

// ============================================================================
// TYPE-SPECIFIC SIMPLIFIED SIMULATION
// ============================================================================

void BackgroundSimulationManager::simulateCoarseNPC(float deltaTime, size_t index) {
    auto& edm = EntityDataManager::Instance();
    auto& hot = edm.getHotDataByIndex(index);
    auto& transform = hot.transform;

    transform.previousPosition = transform.position;

    const bool memoryValid = edm.hasMemoryData(index);
    if (memoryValid) {
        edm.updateEmotionalDecay(index, deltaTime);
    }

    const bool aiReady = m_aiCachesReady && AIManager::Instance().isInitialized();
    const BehaviorConfigRef configRef = edm.getBehaviorConfigRef(index);
    const bool registered = edm.hasBehaviorData(index) &&
        configRef.type != BehaviorType::None && configRef.type != BehaviorType::COUNT;

    if (aiReady && registered && memoryValid) {
        Behaviors::applyFearContagion(index, deltaTime);

        auto& ai = AIManager::Instance();
        auto& behaviorData = edm.getBehaviorData(index);
        PathData* pathData = &edm.getPathData(index);
        auto& memoryData = edm.getMemoryData(index);
        const CharacterData& characterData = edm.getCharacterDataByIndex(index);
        const bool factionInRange = characterData.faction < AIManager::MAX_FACTIONS;
        const auto& stanceRow = factionInRange
            ? ai.getFactionStanceRow(characterData.faction)
            : kNeutralFactionStanceRow;
        const bool hasHostileInRow = factionInRange && ai.factionRowHasHostile(characterData.faction);
        const bool wildlife = characterData.category == CreatureCategory::Monster ||
            characterData.category == CreatureCategory::Animal;
        const bool hostileTowardPlayer = ai.isCoarsePlayerValid() && (wildlife ? ai.isCreatureHostileTowardPlayer(index) : (factionInRange && ai.isFactionHostileTowardPlayer(characterData.faction)));

        BehaviorContext ctx(
            transform, hot, edm.getHandle(index).getId(), index, deltaTime,
            ai.getCoarsePlayerHandle(), ai.getCoarsePlayerPosition(),
            ai.getCoarsePlayerVelocity(), ai.isCoarsePlayerValid(),
            behaviorData, pathData, memoryData, characterData,
            0.0f, 0.0f, m_worldWidth, m_worldHeight, true, ai.getCoarseGameTime(),
            stanceRow, hostileTowardPlayer, hasHostileInRow,
            edm.knockbackSidecar(), edm.npcNeedSidecar(),
            ai.getEnvironmentSnapshot(), ai.getHarvestableSnapshotView());

        Behaviors::tickSelectorCooldown(memoryData, deltaTime);
        (void)Behaviors::selectBehaviorIfNeeded(ctx);
    }

    if (NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(index))) {
        Behaviors::tickNeed(*need, deltaTime);
    }

    const float speed = coarseMoveSpeed(edm, index, m_moveSpeedScale);
    bool integrated = false;

    switch (configRef.type) {
        case BehaviorType::Patrol: {
            VoidLight::PatrolStateData& patrol = edm.getPatrolState(configRef.index);
            const VoidLight::PatrolBehaviorConfig& config = edm.getPatrolConfig(configRef.index);
            const Vector2D target = patrol.patrolTargets[patrol.currentPatrolIndex % 4];
            const float dwell = applyCautionScale(config.waypointCooldown, m_cautionScale);
            if (integrateToward(transform, target, speed, deltaTime, config.waypointReachedRadius)) {
                patrol.patrolMoveTimer += deltaTime;
                if (patrol.patrolMoveTimer >= dwell) {
                    patrol.currentPatrolIndex = (patrol.currentPatrolIndex + 1) % 4;
                    patrol.patrolMoveTimer = 0.0f;
                    patrol.currentPatrolTarget = patrol.patrolTargets[patrol.currentPatrolIndex];
                }
            } else {
                integrated = true;
            }
            break;
        }
        case BehaviorType::Forage: {
            auto& behaviorData = edm.getBehaviorData(index);
            auto& memoryData = edm.getMemoryData(index);
            const CharacterData& characterData = edm.getCharacterDataByIndex(index);
            PathData* pathData = &edm.getPathData(index);
            const bool factionInRange = characterData.faction < AIManager::MAX_FACTIONS;
            const auto& stanceRow = (aiReady && factionInRange)
                ? AIManager::Instance().getFactionStanceRow(characterData.faction)
                : kNeutralFactionStanceRow;
            EnvironmentSnapshot env{};
            HarvestableSnapshotView harvestables{};
            EntityHandle playerHandle{};
            Vector2D playerPos{};
            Vector2D playerVel{};
            bool playerValid = false;
            float gameTime = 0.0f;
            bool hostileTowardPlayer = false;
            bool hasHostileInRow = false;
            if (aiReady) {
                auto& ai = AIManager::Instance();
                env = ai.getEnvironmentSnapshot();
                harvestables = ai.getHarvestableSnapshotView();
                playerHandle = ai.getCoarsePlayerHandle();
                playerPos = ai.getCoarsePlayerPosition();
                playerVel = ai.getCoarsePlayerVelocity();
                playerValid = ai.isCoarsePlayerValid();
                gameTime = ai.getCoarseGameTime();
                const bool wildlife = characterData.category == CreatureCategory::Monster ||
                    characterData.category == CreatureCategory::Animal;
                hostileTowardPlayer = playerValid && (wildlife ? ai.isCreatureHostileTowardPlayer(index) : (factionInRange && ai.isFactionHostileTowardPlayer(characterData.faction)));
                hasHostileInRow = factionInRange && ai.factionRowHasHostile(characterData.faction);
            }
            env.moveSpeedScale = m_moveSpeedScale;
            BehaviorContext ctx(
                transform, hot, edm.getHandle(index).getId(), index, deltaTime,
                playerHandle, playerPos, playerVel, playerValid,
                behaviorData, pathData, memoryData, characterData,
                0.0f, 0.0f, m_worldWidth, m_worldHeight, true, gameTime,
                stanceRow, hostileTowardPlayer, hasHostileInRow,
                edm.knockbackSidecar(), edm.npcNeedSidecar(), env, harvestables);
            Behaviors::advanceCoarseForage(ctx, edm.getForageConfig(configRef.index),
                edm.getForageState(configRef.index));
            if (transform.velocity.lengthSquared() > 0.0f) {
                transform.position = transform.position + (transform.velocity * deltaTime);
                integrated = true;
            }
            break;
        }
        case BehaviorType::Guard: {
            const Vector2D goal = edm.getGuardState(configRef.index).assignedPosition;
            integrated = !integrateToward(transform, goal, speed, deltaTime, GUARD_ARRIVAL_RADIUS);
            break;
        }
        case BehaviorType::Idle: {
            const VoidLight::IdleStateData& idle = edm.getIdleState(configRef.index);
            if (idle.initialized) {
                integrated = !integrateToward(transform, idle.originalPosition, speed, deltaTime, 0.001f);
            } else {
                transform.velocity = Vector2D(0.0f, 0.0f);
            }
            break;
        }
        case BehaviorType::Wander: {
            if (const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(index))) {
                integrated = !integrateToward(transform, need->home, speed, deltaTime, 0.001f);
            } else {
                coastVelocity(transform, deltaTime);
                integrated = true;
            }
            break;
        }
        case BehaviorType::Chase: {
            const VoidLight::ChaseStateData& chase = edm.getChaseState(configRef.index);
            bool haveGoal = false;
            Vector2D goal{};
            if (chase.isChasing) {
                goal = chase.lastKnownTargetPos;
                haveGoal = true;
            } else if (aiReady && AIManager::Instance().isCoarsePlayerValid()) {
                goal = AIManager::Instance().getCoarsePlayerPosition();
                haveGoal = true;
            }
            if (haveGoal) {
                integrated = !integrateToward(transform, goal, speed, deltaTime, 0.001f);
            } else {
                transform.velocity = Vector2D(0.0f, 0.0f);
            }
            break;
        }
        case BehaviorType::Attack: {
            const VoidLight::AttackStateData& attack = edm.getAttackState(configRef.index);
            Vector2D goal{};
            bool haveGoal = false;
            if (attack.hasTarget) {
                goal = attack.lastTargetPosition;
                haveGoal = true;
            } else if (aiReady && AIManager::Instance().isCoarsePlayerValid()) {
                goal = AIManager::Instance().getCoarsePlayerPosition();
                haveGoal = true;
            }
            if (haveGoal) {
                integrated = !integrateToward(transform, goal, speed, deltaTime, 0.001f);
            } else {
                transform.velocity = Vector2D(0.0f, 0.0f);
            }
            break;
        }
        case BehaviorType::Flee: {
            const VoidLight::FleeStateData& flee = edm.getFleeState(configRef.index);
            bool haveThreat = false;
            Vector2D threat{};
            if (flee.hasValidThreat) {
                threat = flee.lastThreatPosition;
                haveThreat = true;
            } else if (aiReady && AIManager::Instance().isCoarsePlayerValid()) {
                threat = AIManager::Instance().getCoarsePlayerPosition();
                haveThreat = true;
            }
            if (haveThreat) {
                Vector2D away = transform.position - threat;
                if (away.lengthSquared() <= 0.0001f) {
                    away = Vector2D(1.0f, 0.0f);
                }
                const float step = std::max(speed * deltaTime, 1.0f);
                const Vector2D goal = transform.position + away.normalized() * step;
                integrated = !integrateToward(transform, goal, speed, deltaTime, 0.001f);
            } else {
                transform.velocity = Vector2D(0.0f, 0.0f);
            }
            break;
        }
        case BehaviorType::Follow: {
            const VoidLight::FollowStateData& follow = edm.getFollowState(configRef.index);
            if (follow.isFollowing) {
                integrated = !integrateToward(
                    transform, follow.lastTargetPosition, speed, deltaTime, 0.001f);
            } else {
                transform.velocity = Vector2D(0.0f, 0.0f);
            }
            break;
        }
        default:
            coastVelocity(transform, deltaTime);
            integrated = true;
            break;
    }

    if (integrated) {
        clampBackgroundPosition(transform, hot, m_worldWidth, m_worldHeight);
    }
}

void BackgroundSimulationManager::simulateItem(float, size_t) {
    // Items in background tier:
    // - Update pickup timer if still counting down
    // - Could implement despawn timer for dropped items
    //
    // processBatch already validated aliveness and routed only DroppedItem
    // entities here, so no re-fetch or kind re-check is needed.

    // Items don't need position simulation - they stay where dropped
    // The main purpose of background item simulation is:
    // 1. Despawn after long time
    // 2. Keep timers updated

    // Note: Actual despawn logic would use ItemData from EntityDataManager
    // For now, items in background tier are just preserved
}
