/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "managers/AIManager.hpp"
#include "ai/AICommandBus.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/Breeding.hpp"
#include "ai/KinFollow.hpp"
#include "ai/RoleSchedule.hpp"
#include "ai/SeasonHerd.hpp"
#include "ai/internal/Crowd.hpp"
#include "core/Logger.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "entities/resources/EquipmentResources.hpp"
#include "events/EntityEvents.hpp"
#include "events/StanceChangedEvent.hpp"
#include "events/TimeEvent.hpp"
#include "events/WeatherEvent.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/SaveGameManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/HarvestCommit.hpp"
#include "world/HarvestRespawn.hpp"
#include "utils/SIMDMath.hpp"
#include <array>
#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <unordered_map>

static_assert(AIManager::MAX_FACTIONS == kFactionStanceRowSize,
    "BehaviorContext factionStanceRow size must match AIManager::MAX_FACTIONS");

// Use SIMD abstraction layer
using namespace VoidLight::SIMD;

namespace {

constexpr size_t MAX_PENDING_BEHAVIOR_MESSAGES = 4;

// Player relation policy: standing thresholds derive Hostile/Neutral/Allied.
[[nodiscard]] FactionStance relationFromStanding(int8_t standing) {
    if (standing <= AIManager::PLAYER_STANDING_HOSTILE_AT) {
        return FactionStance::Hostile;
    }
    if (standing >= AIManager::PLAYER_STANDING_ALLIED_AT) {
        return FactionStance::Allied;
    }
    return FactionStance::Neutral;
}

struct PendingBehaviorMessageCandidate {
    uint8_t messageId{0};
    uint8_t param{0};
    uint64_t sequence{0};
};

constexpr size_t MAX_COMPACTED_BEHAVIOR_MESSAGES = 16;
constexpr float NPC_PROJECTILE_SPAWN_OFFSET = 20.0f;

void sortPendingBehaviorCandidates(
    std::array<PendingBehaviorMessageCandidate,
        MAX_COMPACTED_BEHAVIOR_MESSAGES>& candidates,
    size_t count) {
    for (size_t i = 1; i < count; ++i) {
        PendingBehaviorMessageCandidate value = candidates[i];
        size_t insertIdx = i;
        while (insertIdx > 0 &&
            candidates[insertIdx - 1].sequence > value.sequence) {
            candidates[insertIdx] = candidates[insertIdx - 1];
            --insertIdx;
        }
        candidates[insertIdx] = value;
    }
}

void upsertPendingBehaviorCandidate(
    std::array<PendingBehaviorMessageCandidate,
        MAX_COMPACTED_BEHAVIOR_MESSAGES>& candidates,
    size_t& count,
    const PendingBehaviorMessageCandidate& candidate) {
    auto begin = candidates.begin();
    auto end = begin + static_cast<std::ptrdiff_t>(count);
    auto existing = std::find_if(begin, end, [&](const auto& currentCandidate) {
        return currentCandidate.messageId == candidate.messageId;
    });
    if (existing != end) {
        *existing = candidate;
        return;
    }

    if (count < candidates.size()) {
        candidates[count++] = candidate;
    }
}

bool equipFirstAvailableMeleeWeapon(EntityDataManager& edm, EntityHandle handle) {
    if (!handle.isValid() || !handle.hasHealth()) {
        return false;
    }

    const size_t idx = edm.getIndex(handle);
    if (idx == SIZE_MAX) {
        return false;
    }

    const auto& charData = edm.getCharacterDataByIndex(idx);
    if (!charData.hasInventory()) {
        return false;
    }

    const size_t maxSlots = edm.getInventoryData(charData.inventoryIndex).maxSlots;
    const auto& resourceManager = ResourceTemplateManager::Instance();
    for (size_t slot = 0; slot < maxSlots; ++slot) {
        const InventorySlotData inventorySlot =
            edm.getInventorySlot(charData.inventoryIndex, slot);
        if (inventorySlot.isEmpty()) {
            continue;
        }

        auto resourceTemplate =
            resourceManager.getResourceTemplate(inventorySlot.resourceHandle);
        const auto equipment =
            std::dynamic_pointer_cast<Equipment>(resourceTemplate);
        if (!equipment ||
            equipment->getEquipmentSlot() != Equipment::EquipmentSlot::Weapon ||
            equipment->getWeaponMode() != Equipment::WeaponMode::Melee) {
            continue;
        }

        return edm.equipCharacterItem(handle, inventorySlot.resourceHandle);
    }

    return false;
}

void dispatchResourceChange(EntityHandle ownerHandle,
    const InventoryResourceChange& change,
    const std::string& reason) {
    if (!change.isValid()) {
        return;
    }

    EventManager::Instance().triggerResourceChange(
        ownerHandle, change.resourceHandle, change.oldQuantity,
        change.newQuantity, reason);
}

} // namespace

bool AIManager::init() {
    if (m_initialized.load(std::memory_order_acquire)) {
        AI_INFO("AIManager already initialized");
        return true;
    }

    try {
        // Validate dependency initialization order
        // AIManager requires these managers to be initialized first to avoid
        // null pointer dereferences and initialization races
        if (!PathfinderManager::Instance().isInitialized()) {
            AI_ERROR("PathfinderManager must be initialized before AIManager");
            return false;
        }
        if (!CollisionManager::Instance().isInitialized()) {
            AI_ERROR("CollisionManager must be initialized before AIManager");
            return false;
        }
        if (!EntityDataManager::Instance().isInitialized()) {
            AI_ERROR("EntityDataManager must be initialized before AIManager");
            return false;
        }

        // Cache manager references for hot path usage (avoid singleton lookups)
        mp_pathfinderManager = &PathfinderManager::Instance();

        // Pre-allocate storage for better performance
        constexpr size_t INITIAL_CAPACITY = 1000;
        m_storage.reserve(INITIAL_CAPACITY);
        m_handleToIndex.reserve(INITIAL_CAPACITY);

        // Reserve EDM-to-storage reverse mapping (grows dynamically based on EDM
        // indices)
        m_edmToStorageIndex.reserve(INITIAL_CAPACITY);

        m_activeIndicesBuffer.reserve(INITIAL_CAPACITY);
        m_fearContagionSnapshot.reserve(INITIAL_CAPACITY);
        m_coarseVisitSourceStamp.reserve(INITIAL_CAPACITY);
        m_spatialIndexBuffer.reserve(INITIAL_CAPACITY);
        m_spatialScanRank.reserve(INITIAL_CAPACITY);
        m_publishedNpcPositions.reserve(INITIAL_CAPACITY);
        m_publishedNpcValid.reserve(INITIAL_CAPACITY);
        m_consumptionChanges.reserve(8);
        m_scarceAreas.reserve(64);
        m_settlementCenters.reserve(32);
        m_scarcityClusters.reserve(64);
        m_settlementScratch.reserve(32);
        m_shelterWalkables.reserve(256);

        resetFactionStances();

        auto& eventMgr = EventManager::Instance();
        if (eventMgr.isInitialized() && !m_combatHandlerRegistered) {
            m_combatHandlerToken = eventMgr.registerPersistentHandlerWithToken(
                EventTypeId::Combat, [this](const EventData& data) {
                    if (!data.isActive() || !data.event) {
                        return;
                    }
                    const auto damageEvent = std::dynamic_pointer_cast<DamageEvent>(data.event);
                    if (!damageEvent || damageEvent->getDamage() <= 0.0f) {
                        return;
                    }

                    const EntityHandle attackerHandle = damageEvent->getSource();
                    const EntityHandle victimHandle = damageEvent->getTarget();
                    if (!attackerHandle.isValid() || !victimHandle.isValid()) {
                        return;
                    }

                    auto& edm = EntityDataManager::Instance();
                    const size_t attackerIdx = edm.getIndex(attackerHandle);
                    const size_t victimIdx = edm.getIndex(victimHandle);
                    if (attackerIdx == SIZE_MAX || victimIdx == SIZE_MAX) {
                        return;
                    }

                    (void)Behaviors::dropNeedOnPreyHit(attackerIdx, victimIdx);

                    // Player incidents adjust standing only; the stance
                    // table stays NPC-faction <-> NPC-faction.
                    const EntityKind attackerKind = edm.getHotDataByIndex(attackerIdx).kind;
                    const EntityKind victimKind = edm.getHotDataByIndex(victimIdx).kind;
                    if (attackerKind == EntityKind::Player) {
                        recordPlayerIncident(damageEvent->wasLethal()
                                ? PlayerIncident::Kill
                                : PlayerIncident::Assault,
                            attackerHandle, victimHandle);
                        return;
                    }
                    if (victimKind == EntityKind::Player) {
                        return;
                    }

                    const uint8_t attackerFaction =
                        edm.getCharacterDataByIndex(attackerIdx).faction;
                    const uint8_t victimFaction =
                        edm.getCharacterDataByIndex(victimIdx).faction;
                    if (attackerFaction == victimFaction ||
                        attackerFaction >= MAX_FACTIONS ||
                        victimFaction >= MAX_FACTIONS) {
                        return;
                    }

                    // Restart both directed quiet clocks before the already-Hostile
                    // return so a fresh hit, including Slice 18, keeps the pair Hostile.
                    restartStanceRecovery(victimFaction, attackerFaction);
                    restartStanceRecovery(attackerFaction, victimFaction);

                    const bool victimTowardAttackerChanged =
                        getStance(victimFaction, attackerFaction) != FactionStance::Hostile;
                    const bool attackerTowardVictimChanged =
                        getStance(attackerFaction, victimFaction) != FactionStance::Hostile;
                    if (!victimTowardAttackerChanged && !attackerTowardVictimChanged) {
                        return;
                    }

                    const Vector2D& victimPos = edm.getHotDataByIndex(victimIdx).transform.position;
                    const auto territory =
                        queryTerritoryAtPixel(victimPos.getX(), victimPos.getY());
                    const uint32_t settlementId = territory ? territory->settlementId : 0;
                    if (victimTowardAttackerChanged) {
                        commitDirectedStance(victimFaction, attackerFaction,
                            FactionStance::Hostile, settlementId);
                    }
                    if (attackerTowardVictimChanged) {
                        commitDirectedStance(attackerFaction, victimFaction,
                            FactionStance::Hostile, settlementId);
                    }
                });
            m_combatHandlerRegistered = true;
        } else {
            AI_WARN("EventManager not initialized, skipping combat stance handler");
        }

        if (eventMgr.isInitialized() && !m_weatherHandlerRegistered) {
            m_weatherHandlerToken = eventMgr.registerPersistentHandlerWithToken(
                EventTypeId::Weather, [this](const EventData& data) {
                    if (!data.isActive() || !data.event) {
                        return;
                    }
                    const auto* weatherEvent =
                        static_cast<const WeatherEvent*>(data.event.get());
                    m_lastWeatherType = static_cast<uint8_t>(weatherEvent->getWeatherType());
                });
            m_weatherHandlerRegistered = true;
        } else if (!eventMgr.isInitialized()) {
            AI_WARN("EventManager not initialized, skipping weather environment handler");
        }

        m_initialized.store(true, std::memory_order_release);
        m_globallyPaused.store(false, std::memory_order_release);
        m_isShutdown = false;

        // Register default behaviors (Idle, Wander, Chase, Guard, Attack, Flee, Follow)
        registerDefaultBehaviors();
        Behaviors::rebuildRoleScheduleTables();
        Behaviors::rebuildKinFollowRoleTables();
        Behaviors::rebuildSeasonHerdRoleTables();
        Behaviors::rebuildBreedingSpeciesTables();

        AI_INFO("AIManager initialized successfully");
        return true;

    } catch (const std::exception& e) {
        AI_ERROR(std::format("Failed to initialize AIManager: {}", e.what()));
        return false;
    }
}

void AIManager::clean() {
    if (!m_initialized.load(std::memory_order_acquire) || m_isShutdown) {
        return;
    }

    AI_INFO("AIManager shutting down...");

    // Mark as shutting down
    m_isShutdown = true;
    m_initialized.store(false, std::memory_order_release);

    // Stop accepting new tasks
    m_globallyPaused.store(true, std::memory_order_release);
    VoidLight::AICommandBus::Instance().clearAll();
    m_pendingFactionChanges.clear();
    m_pendingBehaviorTransitions.clear();
    m_pendingBehaviorMessages.clear();
    m_pendingMeleeFallbackEquips.clear();
    m_pendingRangedAttacks.clear();
    m_pendingHarvests.clear();
    m_consumptionChanges.clear();
    EntityDataManager::Instance().clearRestockPending();
    clearHarvestableSnapshot();
    m_harvestableSnapshotRebuilds = 0;

    if (m_combatHandlerRegistered && EventManager::Instance().isInitialized()) {
        EventManager::Instance().removeHandler(m_combatHandlerToken);
    }
    m_combatHandlerRegistered = false;
    m_combatHandlerToken = {};
    if (m_weatherHandlerRegistered && EventManager::Instance().isInitialized()) {
        EventManager::Instance().removeHandler(m_weatherHandlerToken);
    }
    m_weatherHandlerRegistered = false;
    m_weatherHandlerToken = {};
    m_lastWeatherType = 0;
    m_environmentSnapshot = {};
    resetFactionStances();
    m_playerHostileByFaction.fill(false);
    m_creatureHostileTowardPlayer.clear();

    {
        std::unique_lock<std::shared_mutex> entitiesLock(m_entitiesMutex);

        // Clear all storage (behaviors are data in EDM, no cleanup needed)
        m_storage.handles.clear();
        m_storage.lastUpdateTimes.clear();
        m_storage.edmIndices.clear();
        m_storage.homeConfigs.clear();
        m_storage.homeDefaultConfig.clear();

        m_handleToIndex.clear();
        m_edmToStorageIndex.clear();
        m_guardEdmIndices.clear();
        for (auto& fv : m_factionEdmIndices) fv.clear();
        m_fearContagionSnapshot.clear();
        m_hibernatedContagionReceivers.clear();
        m_hibernatedContagionFutures.clear();
        m_npcSpatialGrid.clear();
        m_spatialIndexBuffer.clear();
        m_spatialScanRank.clear();
        m_publishedNpcPositions.clear();
        m_publishedNpcValid.clear();
        clearCoarseVisitSources();
    }

    // Clear cached manager references
    mp_pathfinderManager = nullptr;

    // Reset all counters
    m_totalBehaviorExecutions.store(0, std::memory_order_relaxed);
    m_totalAssignmentCount.store(0, std::memory_order_relaxed);
    m_frameCounter.store(0, std::memory_order_relaxed);

    AI_INFO("AIManager shutdown complete");
}

void AIManager::prepareForStateTransition() {
    AI_INFO("Preparing AIManager for state transition...");

    // Pause AI processing to prevent new tasks
    m_globallyPaused.store(true, std::memory_order_release);
    VoidLight::AICommandBus::Instance().clearAll();
    m_pendingFactionChanges.clear();
    m_pendingBehaviorTransitions.clear();
    m_pendingBehaviorMessages.clear();
    m_pendingMeleeFallbackEquips.clear();
    m_pendingRangedAttacks.clear();
    m_pendingHarvests.clear();
    m_consumptionChanges.clear();
    EntityDataManager::Instance().clearRestockPending();
    clearHarvestableSnapshot();

    // Batches always complete within update() — no pending futures to wait for.

    // Clean up all entities safely (behaviors are data in EDM, no cleanup needed)
    {
        std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

        size_t entityCount = m_storage.size();

        // Clear all storage completely
        m_storage.handles.clear();
        m_storage.lastUpdateTimes.clear();
        m_storage.edmIndices.clear();
        m_storage.homeConfigs.clear();
        m_storage.homeDefaultConfig.clear();
        m_handleToIndex.clear();
        m_edmToStorageIndex.clear();
        m_activeIndicesBuffer.clear();
        m_fearContagionSnapshot.clear();
        m_hibernatedContagionReceivers.clear();
        m_hibernatedContagionFutures.clear();
        m_guardEdmIndices.clear();
        for (auto& fv : m_factionEdmIndices) fv.clear();
        m_npcSpatialGrid.clear();
        m_spatialIndexBuffer.clear();
        m_spatialScanRank.clear();
        m_publishedNpcPositions.clear();
        m_publishedNpcValid.clear();
        clearCoarseVisitSources();

        AI_INFO_IF(entityCount > 0,
            std::format("Cleaned {} AI entities", entityCount));
        AI_DEBUG("Cleaned up all entities for state transition");
    }

    resetFactionStances();
    m_playerHostileByFaction.fill(false);
    m_creatureHostileTowardPlayer.clear();
    m_lastWeatherType = 0;
    m_environmentSnapshot = {};

    // Reset all counters and stats
    m_totalBehaviorExecutions.store(0, std::memory_order_relaxed);
    m_totalAssignmentCount.store(0, std::memory_order_relaxed);
    m_frameCounter.store(0, std::memory_order_relaxed);

    // Clear player reference completely
    {
        std::lock_guard<std::shared_mutex> lock(m_entitiesMutex);
        m_playerHandle = EntityHandle{};
    }

    // Reset pause state to false so next state starts unpaused
    m_globallyPaused.store(false, std::memory_order_release);

    AI_INFO("AIManager state transition complete - all state cleared and reset");
}

void AIManager::update(float deltaTime) {
    if (!m_initialized.load(std::memory_order_acquire) ||
        m_globallyPaused.load(std::memory_order_acquire)) {
        return;
    }

    tickFactionStanceRecovery();

    EntityDataManager::Instance().tickDeathRecords(
        GameTimeManager::Instance().getTotalGameTimeSeconds());

    // Early exit if no AI-managed entities (e.g., just player with no NPCs)
    // This avoids all setup overhead when there's no behavior work to do
    if (m_storage.edmIndices.empty()) {
        return;
    }

    try {
        // Apply worker-computed path completions before behavior reads PathData.
        PathfinderManager::Instance().commitCompletedPaths();

        // Commit queued cross-thread commands before reading per-entity behavior state.
        // Order matters: faction changes keep indices coherent before scans;
        // equipment swaps update current combat stats before attack configs are read;
        // transitions first, then messages, so messages target current behavior.
        commitQueuedFactionChanges();
        commitQueuedMeleeFallbackEquips();
        commitQueuedBehaviorTransitions();
        commitQueuedBehaviorMessages();

        // Use getActiveIndices() to iterate only Active tier entities
        // This reduces iteration from 50K to ~468 (entities within active radius)
        auto& edm = EntityDataManager::Instance();
        auto activeSpan = edm.getActiveIndices();

        if (activeSpan.empty()) {
            return;
        }

        // Copy to local buffer (span may be invalidated during processing)
        // Reuse buffer to avoid per-frame allocation
        m_activeIndicesBuffer.clear();
        m_activeIndicesBuffer.insert(m_activeIndicesBuffer.end(),
            activeSpan.begin(), activeSpan.end());

        const size_t entityCount = m_activeIndicesBuffer.size();

        // Start a new crowd-cache frame so worker thread_local caches drop
        // entries from earlier frames (and earlier states).
        AIInternal::InvalidateSpatialCache();
        VOIDLIGHT_DEBUG_ONLY(AIInternal::ResetCrowdStats();)

        // Query world bounds ONCE per frame (not per batch)
        float worldWidth = 32000.0f;
        float worldHeight = 32000.0f;
        if (mp_pathfinderManager) {
            float w, h;
            if (mp_pathfinderManager->getCachedWorldBounds(w, h) && w > 0 && h > 0) {
                worldWidth = w;
                worldHeight = h;
            }
        }

        // Cache world bounds for behaviors that need them during batch processing
        // (e.g., PatrolBehavior waypoint generation). Avoids WorldManager::Instance()
        // calls from worker threads.
        Behaviors::cacheWorldBounds();

        publishCoarseFrameCaches();
        const EntityHandle cachedPlayerHandle = m_coarsePlayerHandle;
        const Vector2D cachedPlayerPosition = m_coarsePlayerPosition;
        const Vector2D cachedPlayerVelocity = m_coarsePlayerVelocity;
        const bool cachedPlayerValid = m_coarsePlayerValid;
        const float cachedGameTime = m_coarseGameTime;
        const EnvironmentSnapshot cachedEnvSnapshot = m_environmentSnapshot;
        const HarvestableSnapshotView cachedHarvestables = harvestableSnapshotView();
        const auto cachedScarceAreas = getPublishedScarceAreas();
        const auto cachedSettlementCenters = getPublishedSettlementCenters();
        const auto cachedScarcityClusters = getPublishedScarcityClusters();
        const WeatherType cachedPublishedWeather = getPublishedWeather();
        const auto cachedShelterWalkables = getPublishedShelterWalkables();
        const Season cachedPublishedSeason = getPublishedSeason();

        // WorkerBudget manager — used per-type bucket below.
        auto& budgetMgr = VoidLight::WorkerBudgetManager::Instance();
        auto& threadSystem = VoidLight::ThreadSystem::Instance();

        // Collect all deferred events across batches.
        m_allDamageEvents.clear();

        // Frame-level threading decision. WorkerBudget is the authoritative source:
        // one decision per frame so EMA / threshold learning sees the full workload.
        const auto frameDecision = budgetMgr.shouldUseThreading(
            VoidLight::SystemType::AI, entityCount);
        bool frameShouldThread = frameDecision.shouldThread;
        VOIDLIGHT_DEBUG_ONLY(
            if (!m_useThreading.load(std::memory_order_acquire)) {
                frameShouldThread = false;
            })

        const size_t optimalWorkerCount = frameShouldThread
            ? budgetMgr.getOptimalWorkers(VoidLight::SystemType::AI, entityCount)
            : 0;

        // Frame-level batch execution timing.
        auto frameBatchStart = std::chrono::steady_clock::now();

        size_t totalBatchCount = 0;
        VOIDLIGHT_DEBUG_ONLY(
            bool logWasThreaded = false;)

        const uint64_t frameCounter =
            m_frameCounter.load(std::memory_order_relaxed);

        publishFearContagionSnapshot(m_activeIndicesBuffer, deltaTime);
        publishCoarseVisitSources(m_activeIndicesBuffer);

        if (!frameShouldThread) {
            // Unified single-pass: one call covering all entities. Emotional decay
            // + behavior dispatch fused into the same loop inside processBatch.
            m_singleBatchEvents.clear();
            m_singleBatchKnockbackClears.clear();
            m_singleBatchMessages.clear();
            processBatch(m_activeIndicesBuffer, 0, entityCount, deltaTime,
                worldWidth, worldHeight, cachedPlayerHandle,
                cachedPlayerPosition, cachedPlayerVelocity,
                cachedPlayerValid, cachedGameTime, cachedEnvSnapshot,
                cachedHarvestables, cachedScarceAreas, cachedSettlementCenters,
                cachedScarcityClusters, cachedPublishedWeather, cachedShelterWalkables,
                cachedPublishedSeason, frameCounter,
                m_singleBatchEvents,
                m_singleBatchKnockbackClears,
                m_singleBatchMessages);
            if (!m_singleBatchEvents.empty()) {
                m_allDamageEvents.insert(m_allDamageEvents.end(),
                    std::make_move_iterator(m_singleBatchEvents.begin()),
                    std::make_move_iterator(m_singleBatchEvents.end()));
            }
            for (const auto& msg : m_singleBatchMessages) {
                VoidLight::AICommandBus::Instance().enqueueBehaviorMessage(
                    msg.targetHandle, msg.targetEdmIndex, msg.messageId, msg.param);
            }
            totalBatchCount = 1;
        } else {
            VOIDLIGHT_DEBUG_ONLY(logWasThreaded = true;)

            // Single global batch strategy against the full workload.
            auto [batchCount, batchSize] = budgetMgr.getBatchStrategy(
                VoidLight::SystemType::AI, entityCount, optimalWorkerCount);
            if (batchCount == 0) batchCount = 1;
            if (batchSize == 0) batchSize = 1;

            const size_t entitiesPerBatch = entityCount / batchCount;
            const size_t remainder = entityCount % batchCount;
            totalBatchCount = batchCount;

            if (m_batchEventBuffers.size() < totalBatchCount) {
                m_batchEventBuffers.resize(totalBatchCount);
            }
            if (m_batchMessageBuffers.size() < totalBatchCount) {
                m_batchMessageBuffers.resize(totalBatchCount);
            }
            if (m_batchKnockbackClears.size() < totalBatchCount) {
                m_batchKnockbackClears.resize(totalBatchCount);
            }
            for (size_t i = 0; i < totalBatchCount; ++i) {
                m_batchEventBuffers[i].clear();
                m_batchMessageBuffers[i].clear();
                m_batchKnockbackClears[i].clear();
            }

            m_batchFutures.clear();
            m_batchFutures.reserve(totalBatchCount);

            for (size_t i = 0; i < totalBatchCount; ++i) {
                const size_t bStart = i * entitiesPerBatch;
                const size_t bEnd = bStart + entitiesPerBatch + (i == totalBatchCount - 1 ? remainder : 0);
                m_batchFutures.push_back(threadSystem.enqueueTaskWithResult(
                    [this, i, bStart, bEnd, deltaTime, worldWidth, worldHeight,
                        cachedPlayerHandle, cachedPlayerPosition, cachedPlayerVelocity,
                        cachedPlayerValid, cachedGameTime, cachedEnvSnapshot,
                        cachedHarvestables, cachedScarceAreas, cachedSettlementCenters,
                        cachedScarcityClusters, cachedPublishedWeather, cachedShelterWalkables,
                        cachedPublishedSeason, frameCounter]() {
                        processBatch(m_activeIndicesBuffer, bStart, bEnd, deltaTime,
                            worldWidth, worldHeight, cachedPlayerHandle,
                            cachedPlayerPosition, cachedPlayerVelocity,
                            cachedPlayerValid, cachedGameTime, cachedEnvSnapshot,
                            cachedHarvestables, cachedScarceAreas, cachedSettlementCenters,
                            cachedScarcityClusters, cachedPublishedWeather,
                            cachedShelterWalkables, cachedPublishedSeason, frameCounter,
                            m_batchEventBuffers[i],
                            m_batchKnockbackClears[i],
                            m_batchMessageBuffers[i]);
                    },
                    VoidLight::TaskPriority::High, "AI_Batch"));
            }

            for (auto& future : m_batchFutures) {
                if (future.valid()) {
                    future.get();
                }
            }

            for (size_t i = 0; i < totalBatchCount; ++i) {
                if (!m_batchEventBuffers[i].empty()) {
                    m_allDamageEvents.insert(m_allDamageEvents.end(),
                        std::make_move_iterator(m_batchEventBuffers[i].begin()),
                        std::make_move_iterator(m_batchEventBuffers[i].end()));
                }
                for (const auto& msg : m_batchMessageBuffers[i]) {
                    VoidLight::AICommandBus::Instance().enqueueBehaviorMessage(
                        msg.targetHandle, msg.targetEdmIndex, msg.messageId, msg.param);
                }
            }
        }

        // 0 Hz receive after producing batches join, using the frameCounter the
        // batches used. Before command-bus commit and before the increment.
        Behaviors::pushFearContagionToHibernated(m_activeIndicesBuffer,
            deltaTime * static_cast<float>(Behaviors::SELECTOR_STAGGER_MOD),
            frameCounter, true);

        // Drain knockback-expiry queues on the main thread. SparseSidecar::remove()
        // mutates shared m_dense/m_sparse via swap-pop and cannot be called from
        // worker threads. Workers enqueued edmIdx values during processBatch.
        {
            auto& edmDrain = EntityDataManager::Instance();
            for (uint32_t edmIdx : m_singleBatchKnockbackClears) {
                edmDrain.clearKnockback(edmIdx);
            }
            m_singleBatchKnockbackClears.clear();
            for (size_t i = 0; i < totalBatchCount && i < m_batchKnockbackClears.size(); ++i) {
                for (uint32_t edmIdx : m_batchKnockbackClears[i]) {
                    edmDrain.clearKnockback(edmIdx);
                }
                // Clear after draining so a later single-threaded frame (which fills
                // only m_singleBatchKnockbackClears) does not re-drain stale indices
                // left here by a prior threaded frame.
                m_batchKnockbackClears[i].clear();
            }
        }

        // Deliver all deferred events collected across all type passes.
        if (!m_allDamageEvents.empty()) {
            EventManager::Instance().enqueueBatch(std::move(m_allDamageEvents));
        }

        auto frameBatchEnd = std::chrono::steady_clock::now();
        double totalUpdateTime = std::chrono::duration<double, std::milli>(frameBatchEnd - frameBatchStart).count();

        // Single frame-level reportExecution — matches the contract WorkerBudget's
        // EMA / threshold-learning assume (one sample per frame per system).
        budgetMgr.reportExecution(VoidLight::SystemType::AI,
            entityCount, frameShouldThread, totalBatchCount, totalUpdateTime);

        // Commit commands emitted by worker threads during this frame's batches.
        // Harvests commit before transitions so the post-harvest return to the
        // forager's origin behavior applies this frame.
        commitQueuedRangedAttacks();
        commitQueuedMeleeFallbackEquips();
        commitQueuedHarvests();
        commitQueuedBehaviorTransitions();
        commitQueuedBehaviorMessages();

        if (!edm.deathRecords().empty()) {
            for (size_t hunterIdx : edm.getActiveIndices()) {
                if (edm.hasNpcNeed(hunterIdx) && Behaviors::huntReady(hunterIdx)) {
                    (void)Behaviors::tryConsumeFreshPreyDeath(hunterIdx);
                }
            }
        }

        m_frameCounter.fetch_add(1, std::memory_order_relaxed);

        VOIDLIGHT_DEBUG_ONLY(
            // Interval stats logging
            static thread_local uint64_t logFrameCounter = 0;
            if (++logFrameCounter % 1800 == 0 && entityCount > 0) { // ~30 seconds at 60fps
                double entitiesPerSecond =
                    totalUpdateTime > 0 ? (entityCount * 1000.0 / totalUpdateTime) : 0.0;
                const auto crowdStats = AIInternal::GetCrowdStats();
                double crowdHitRate =
                    crowdStats.queryCount > 0
                    ? (100.0 * static_cast<double>(crowdStats.cacheHits) /
                          static_cast<double>(crowdStats.queryCount))
                    : 0.0;
                PathfinderManager::PathfinderStats pathStats{};
                if (mp_pathfinderManager) {
                    pathStats = mp_pathfinderManager->getStats();
                }
                double pathHitRate = pathStats.cacheHitRate * 100.0;
                if (logWasThreaded) {
                    AI_DEBUG(std::format(
                        "AI Summary - Active: {}, Update: {:.2f}ms, Throughput: {:.0f}/sec "
                        "[Threaded: {} total-batches] Crowd[q:{} hit:{:.0f}% res:{}] "
                        "Path[rps:{:.1f} hit:{:.0f}% cache:{}]",
                        entityCount, totalUpdateTime, entitiesPerSecond, totalBatchCount,
                        crowdStats.queryCount, crowdHitRate,
                        crowdStats.resultsCount, pathStats.requestsPerSecond, pathHitRate,
                        pathStats.cacheSize));
                } else {
                    AI_DEBUG(std::format(
                        "AI Summary - Active: {}, Update: {:.2f}ms, Throughput: {:.0f}/sec "
                        "[Single-threaded] Crowd[q:{} hit:{:.0f}% res:{}] "
                        "Path[rps:{:.1f} hit:{:.0f}% cache:{}]",
                        entityCount, totalUpdateTime, entitiesPerSecond,
                        crowdStats.queryCount, crowdHitRate, crowdStats.resultsCount,
                        pathStats.requestsPerSecond, pathHitRate, pathStats.cacheSize));
                }
            })

    } catch (const std::exception& e) {
        AI_ERROR(std::format("Exception in AIManager::update: {}", e.what()));
    }
}


void AIManager::registerDefaultBehaviors() {
    // Initialize behavior name-to-type map for API compatibility
    m_behaviorTypeMap = {
        {"Idle", BehaviorType::Idle},
        {"Wander", BehaviorType::Wander},
        {"Chase", BehaviorType::Chase},
        {"Patrol", BehaviorType::Patrol},
        {"Guard", BehaviorType::Guard},
        {"Attack", BehaviorType::Attack},
        {"Flee", BehaviorType::Flee},
        {"Follow", BehaviorType::Follow},
        {"Forage", BehaviorType::Forage}};

    // Register named preset configs (variants of base behaviors)
    m_presetConfigs["SmallWander"] = VoidLight::BehaviorConfigData::makeWander(
        VoidLight::WanderBehaviorConfig::createSmallWander());
    m_presetConfigs["LargeWander"] = VoidLight::BehaviorConfigData::makeWander(
        VoidLight::WanderBehaviorConfig::createLargeWander());
    m_presetConfigs["EventWander"] = VoidLight::BehaviorConfigData::makeWander(
        VoidLight::WanderBehaviorConfig::createEventWander());
    m_presetConfigs["RandomPatrol"] = VoidLight::BehaviorConfigData::makePatrol(
        VoidLight::PatrolBehaviorConfig::createRandomPatrol());
    m_presetConfigs["CirclePatrol"] = VoidLight::BehaviorConfigData::makePatrol(
        VoidLight::PatrolBehaviorConfig::createCirclePatrol());
    m_presetConfigs["EventTarget"] = VoidLight::BehaviorConfigData::makeChase(
        VoidLight::ChaseBehaviorConfig::createEventTarget());
    m_presetConfigs["RangedAttack"] = VoidLight::BehaviorConfigData::makeAttack(
        VoidLight::AttackBehaviorConfig::createRangedConfig());

    AI_INFO("Behavior system ready (9 types + 7 presets)");
}

bool AIManager::hasBehavior(const std::string& name) const {
    // Check preset configs first, then base behavior types
    if (m_presetConfigs.find(name) != m_presetConfigs.end()) {
        return true;
    }
    auto it = m_behaviorTypeMap.find(name);
    return it != m_behaviorTypeMap.end();
}

void AIManager::assignBehavior(EntityHandle handle,
    const std::string& behaviorName) {
    if (!handle.isValid()) {
        AI_ERROR("Cannot assign behavior to invalid handle");
        return;
    }

    // Check for preset config first (SmallWander, LargeWander, etc.)
    auto presetIt = m_presetConfigs.find(behaviorName);
    if (presetIt != m_presetConfigs.end()) {
        // Use preset config directly via the config-based overload
        assignBehavior(handle, presetIt->second);
        return;
    }

    // Fall back to default config for base behavior types
    auto typeIt = m_behaviorTypeMap.find(behaviorName);
    if (typeIt == m_behaviorTypeMap.end()) {
        AI_ERROR(std::format("Unknown behavior name: {}", behaviorName));
        return;
    }
    BehaviorType behaviorType = typeIt->second;

    // Get default config for this behavior type
    auto& edm = EntityDataManager::Instance();
    size_t edmIndex = edm.getIndex(handle);
    if (edmIndex == SIZE_MAX) {
        AI_ERROR("Cannot assign behavior: entity not in EDM");
        return;
    }

    auto config = Behaviors::getDefaultConfig(behaviorType);

    // For Attack behavior, customize config from CharacterData combat style
    const auto& hot = edm.getHotDataByIndex(edmIndex);
    if (behaviorType == BehaviorType::Attack &&
        (hot.kind == EntityKind::NPC || hot.kind == EntityKind::Player)) {
        const auto& charData = edm.getCharacterDataByIndex(edmIndex);
        if (charData.combatStyle == CharacterData::CombatStyle::Ranged) {
            config = VoidLight::BehaviorConfigData::makeAttack(
                VoidLight::AttackBehaviorConfig::createRangedConfig(charData.attackRange));
            config.params.attack.projectileSpeed = charData.projectileSpeed > 0.0f
                ? charData.projectileSpeed
                : 250.0f;
            config.params.attack.attackDamage = charData.attackDamage;
        } else {
            config = VoidLight::BehaviorConfigData::makeAttack(
                VoidLight::AttackBehaviorConfig::createMeleeConfig(charData.attackRange));
            config.params.attack.attackDamage = charData.attackDamage;
        }
    }

    if (!edm.hasMemoryData(edmIndex)) {
        edm.initMemoryData(edmIndex);
    }
    assert(edm.hasMemoryData(edmIndex) &&
        "Behavior-assigned AI entities must have valid memory data");

    // Acquire write lock — index updates and EDM config must be atomic
    std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

    auto indexIt = m_handleToIndex.find(handle);
    if (indexIt != m_handleToIndex.end()) {
        // Update existing entity — remove old indices before overwriting config
        size_t index = indexIt->second;
        if (index < m_storage.size()) {
            BehaviorType oldType = edm.getBehaviorConfigRef(edmIndex).type;
            removeFromIndices(edmIndex, oldType);

            if (index < m_storage.edmIndices.size()) {
                m_storage.edmIndices[index] = edmIndex;
            }

            if (m_edmToStorageIndex.size() <= edmIndex) {
                m_edmToStorageIndex.resize(edmIndex + 1, SIZE_MAX);
            }
            m_edmToStorageIndex[edmIndex] = index;

            AI_INFO(std::format("Updated behavior for existing entity to: {}",
                behaviorName));
        }
    } else {
        // Add new entity
        size_t newIndex = m_storage.size();

        m_storage.handles.push_back(handle);
        m_storage.lastUpdateTimes.push_back(0.0f);
        m_storage.edmIndices.push_back(edmIndex);
        m_storage.homeConfigs.push_back(config);
        m_storage.homeDefaultConfig.push_back(1);

        if (m_edmToStorageIndex.size() <= edmIndex) {
            m_edmToStorageIndex.resize(edmIndex + 1, SIZE_MAX);
        }
        m_edmToStorageIndex[edmIndex] = newIndex;

        m_handleToIndex[handle] = newIndex;

        AI_INFO(std::format("Added new entity with behavior: {}", behaviorName));
    }

    // Set config in EDM and initialize state (after old indices removed)
    edm.reassignBehaviorConfig(edmIndex, config);
    Behaviors::init(edmIndex, config);

    {
        const size_t storageIdx = m_edmToStorageIndex[edmIndex];
        if (storageIdx < m_storage.homeConfigs.size()) {
            m_storage.homeConfigs[storageIdx] = config;
            m_storage.homeDefaultConfig[storageIdx] = 1;
        }
    }

    auto& charData = edm.getCharacterDataByIndex(edmIndex);
    charData.homeRole = static_cast<uint8_t>(behaviorType);
    charData.behaviorType = static_cast<uint8_t>(behaviorType);
    syncNeedForRole(edmIndex, behaviorType, true);

    // Add to guard/faction indices for the new behavior
    addToIndices(edmIndex, behaviorType);
    seedPlayerCreatureRelationIfAbsent(edmIndex);
    syncNpcCollisionTowardPlayer(edmIndex);

    m_totalAssignmentCount.fetch_add(1, std::memory_order_relaxed);
    lock.unlock();
    Behaviors::bindKinFollow(edmIndex, true);
}

void AIManager::assignBehavior(EntityHandle handle,
    const VoidLight::BehaviorConfigData& config) {
    if (!handle.isValid()) {
        AI_ERROR("Cannot assign behavior to invalid handle");
        return;
    }
    if (config.type == BehaviorType::None) {
        AI_ERROR("Cannot assign behavior with type None");
        return;
    }

    auto& edm = EntityDataManager::Instance();
    size_t edmIndex = edm.getIndex(handle);
    if (edmIndex == SIZE_MAX) {
        AI_ERROR("Cannot assign behavior: entity not in EDM");
        return;
    }
    if (!edm.hasMemoryData(edmIndex)) {
        edm.initMemoryData(edmIndex);
    }
    assert(edm.hasMemoryData(edmIndex) &&
        "Behavior-assigned AI entities must have valid memory data");

    // Acquire write lock — index updates and EDM config must be atomic
    std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

    auto indexIt = m_handleToIndex.find(handle);
    if (indexIt != m_handleToIndex.end()) {
        // Update existing entity — remove old indices before overwriting config
        size_t index = indexIt->second;
        if (index < m_storage.size()) {
            BehaviorType oldType = edm.getBehaviorConfigRef(edmIndex).type;
            removeFromIndices(edmIndex, oldType);

            if (index < m_storage.edmIndices.size()) {
                m_storage.edmIndices[index] = edmIndex;
            }
            if (m_edmToStorageIndex.size() <= edmIndex) {
                m_edmToStorageIndex.resize(edmIndex + 1, SIZE_MAX);
            }
            m_edmToStorageIndex[edmIndex] = index;

            AI_DEBUG(std::format("Assigned behavior directly: type={}",
                static_cast<int>(config.type)));
        }
    } else {
        // Add new entity
        size_t newIndex = m_storage.size();

        m_storage.handles.push_back(handle);
        m_storage.lastUpdateTimes.push_back(0.0f);
        m_storage.edmIndices.push_back(edmIndex);
        m_storage.homeConfigs.push_back(config);
        m_storage.homeDefaultConfig.push_back(0);

        if (m_edmToStorageIndex.size() <= edmIndex) {
            m_edmToStorageIndex.resize(edmIndex + 1, SIZE_MAX);
        }
        m_edmToStorageIndex[edmIndex] = newIndex;

        m_handleToIndex[handle] = newIndex;
        AI_INFO(std::format("Added new entity with behavior: type={}",
            static_cast<int>(config.type)));
    }

    // Set config in EDM and initialize state (after old indices removed)
    edm.reassignBehaviorConfig(edmIndex, config);
    Behaviors::init(edmIndex, config);

    {
        const size_t storageIdx = m_edmToStorageIndex[edmIndex];
        if (storageIdx < m_storage.homeConfigs.size()) {
            m_storage.homeConfigs[storageIdx] = config;
            m_storage.homeDefaultConfig[storageIdx] = 0;
        }
    }

    auto& charData = edm.getCharacterDataByIndex(edmIndex);
    charData.homeRole = static_cast<uint8_t>(config.type);
    charData.behaviorType = static_cast<uint8_t>(config.type);
    // Explicit configs (including named presets) are authored intent: no need.
    syncNeedForRole(edmIndex, config.type, false);

    // Add to guard/faction indices for the new behavior
    addToIndices(edmIndex, config.type);
    seedPlayerCreatureRelationIfAbsent(edmIndex);
    syncNpcCollisionTowardPlayer(edmIndex);

    m_totalAssignmentCount.fetch_add(1, std::memory_order_relaxed);
    lock.unlock();
    Behaviors::bindKinFollow(edmIndex, true);
}

VoidLight::BehaviorConfigData AIManager::getHomeConfig(size_t edmIndex) const {
    std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);
    if (edmIndex < m_edmToStorageIndex.size()) {
        const size_t storageIdx = m_edmToStorageIndex[edmIndex];
        if (storageIdx < m_storage.homeConfigs.size()) {
            return m_storage.homeConfigs[storageIdx];
        }
    }
    return Behaviors::getDefaultConfig(BehaviorType::Idle);
}

bool AIManager::homeWasDefaultConfig(size_t edmIndex) const {
    std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);
    if (edmIndex < m_edmToStorageIndex.size()) {
        const size_t storageIdx = m_edmToStorageIndex[edmIndex];
        if (storageIdx < m_storage.homeDefaultConfig.size()) {
            return m_storage.homeDefaultConfig[storageIdx] != 0;
        }
    }
    return false;
}

void AIManager::unassignBehavior(EntityHandle handle) {
    if (!handle.isValid())
        return;

    std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

    auto it = m_handleToIndex.find(handle);
    if (it != m_handleToIndex.end()) {
        size_t index = it->second;
        if (index < m_storage.size()) {
            // Remove from indices then clear behavior config in EDM
            size_t edmIndex = m_storage.edmIndices[index];
            if (edmIndex != SIZE_MAX) {
                auto& edm = EntityDataManager::Instance();
                BehaviorType oldType = edm.getBehaviorConfigRef(edmIndex).type;
                removeFromIndices(edmIndex, oldType);
                edm.clearBehaviorConfig(edmIndex);

                if (edmIndex < m_edmToStorageIndex.size()) {
                    m_edmToStorageIndex[edmIndex] = SIZE_MAX;
                }
            }
        }
    }
}

bool AIManager::hasBehavior(EntityHandle handle) const {
    if (!handle.isValid())
        return false;

    std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);

    auto it = m_handleToIndex.find(handle);
    if (it != m_handleToIndex.end() && it->second < m_storage.size()) {
        // Check if entity has a valid behavior config in EDM
        size_t edmIndex = m_storage.edmIndices[it->second];
        if (edmIndex != SIZE_MAX) {
            const auto& edm = EntityDataManager::Instance();
            return edm.getBehaviorConfigRef(edmIndex).type != BehaviorType::None;
        }
    }

    return false;
}

void AIManager::setPlayerHandle(EntityHandle player) {
    {
        std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);
        m_playerHandle = player;
    }
    // Collision grouping follows the new player's relations.
    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        syncFactionCollisionTowardPlayer(faction);
    }
    auto& edm = EntityDataManager::Instance();
    const auto owners = edm.playerCreatureRelationSidecar().owners();
    for (uint32_t edmIdx : owners) {
        syncNpcCollisionTowardPlayer(edmIdx);
    }
}

EntityHandle AIManager::getPlayerHandle() const {
    std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);
    return m_playerHandle;
}

Vector2D AIManager::getPlayerPosition() const {
    std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);
    if (m_playerHandle.isValid()) {
        auto& edm = EntityDataManager::Instance();
        size_t edmIndex = edm.getIndex(m_playerHandle);
        if (edmIndex != SIZE_MAX) {
            return edm.getTransformByIndex(edmIndex).position;
        }
    }
    return Vector2D{0.0f, 0.0f};
}

bool AIManager::isPlayerValid() const {
    std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);
    return m_playerHandle.isValid();
}

void AIManager::unregisterEntity(EntityHandle handle) {
    if (!handle.isValid())
        return;

    std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

    // Remove from indices and reverse mapping
    auto it = m_handleToIndex.find(handle);
    if (it != m_handleToIndex.end() && it->second < m_storage.size()) {
        size_t edmIndex = m_storage.edmIndices[it->second];
        if (edmIndex != SIZE_MAX) {
            auto& edm = EntityDataManager::Instance();
            BehaviorType oldType = edm.getBehaviorConfigRef(edmIndex).type;
            removeFromIndices(edmIndex, oldType);
            edm.clearBehaviorConfig(edmIndex);

            if (edmIndex < m_edmToStorageIndex.size()) {
                m_edmToStorageIndex[edmIndex] = SIZE_MAX;
            }
        }
    }
}

void AIManager::destroyAllNPCsForStateTransition() {
    auto& edm = EntityDataManager::Instance();
    auto npcIndices = edm.getIndicesByKind(EntityKind::NPC);

    for (size_t idx : npcIndices) {
        EntityHandle handle = edm.getHandle(idx);
        if (!handle.isValid()) {
            continue;
        }

        unregisterEntity(handle);
        edm.destroyEntity(handle);
    }
}

void AIManager::onEntityFactionChanged(size_t edmIndex, uint8_t oldFaction, uint8_t newFaction) {
    if (oldFaction >= MAX_FACTIONS || newFaction >= MAX_FACTIONS || oldFaction == newFaction) {
        return;
    }
    const auto& edm = EntityDataManager::Instance();
    VoidLight::AICommandBus::Instance().enqueueFactionChange(
        edm.getHandle(edmIndex), edmIndex, oldFaction, newFaction);
    syncNpcCollisionTowardPlayer(edmIndex);
}

void AIManager::applySocialInteraction(EntityHandle npcHandle,
    EntityHandle subjectHandle,
    SocialInteractionType interactionType,
    float value) {
    if (!npcHandle.isValid()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    size_t idx = edm.getIndex(npcHandle);
    if (idx == SIZE_MAX || !edm.hasMemoryData(idx)) {
        return;
    }

    MemoryEntry entry;
    entry.subject = subjectHandle;
    entry.location = edm.getHotDataByIndex(idx).transform.position;
    entry.timestamp = GameTimeManager::Instance().getTotalGameTimeSeconds();
    entry.value = value;
    entry.type = MemoryType::Interaction;
    entry.flags = MemoryEntry::FLAG_VALID;

    float importance = std::abs(value) * 50.0f;
    switch (interactionType) {
        case SocialInteractionType::Gift:
            importance += 50.0f;
            break;
        case SocialInteractionType::Help:
            importance += 75.0f;
            break;
        case SocialInteractionType::Theft:
            importance = 200.0f;
            break;
        case SocialInteractionType::Trade:
            importance += 25.0f;
            break;
        case SocialInteractionType::Greeting:
        case SocialInteractionType::Insult:
            importance += 10.0f;
            break;
    }
    entry.importance = static_cast<uint8_t>(std::min(255.0f, importance));
    edm.addMemory(idx, entry);

    float aggression = 0.0f;
    float fear = 0.0f;
    float curiosity = 0.0f;
    float suspicion = 0.0f;
    Behaviors::rawSocialEmotionDeltas(static_cast<uint8_t>(interactionType), value,
        aggression, fear, curiosity, suspicion);

    const auto& memoryData = edm.getMemoryData(idx);
    const CharacterData& characterData = edm.getCharacterDataByIndex(idx);
    aggression = Behaviors::scaleEmotionDelta(
        memoryData.personality, characterData.emotionalResilience, aggression);
    fear = Behaviors::scaleEmotionDelta(
        memoryData.personality, characterData.emotionalResilience, fear);
    curiosity = Behaviors::scaleEmotionDelta(
        memoryData.personality, characterData.emotionalResilience, curiosity);
    suspicion = Behaviors::scaleEmotionDelta(
        memoryData.personality, characterData.emotionalResilience, suspicion);

    edm.modifyEmotions(idx, aggression, fear, curiosity, suspicion);
}

// Thread safety: m_activeIndicesBuffer and m_cachedPlayerEdmIdx are written on
// the main thread before batch futures are submitted. Futures create a
// happens-before edge, so worker threads read consistent data without a lock.
void AIManager::scanActiveIndicesInRadius(const Vector2D& center, float radius,
    std::vector<size_t>& outEdmIndices,
    bool excludePlayer) const {
    outEdmIndices.clear();
    const float radiusSq = radius * radius;
    auto& edm = EntityDataManager::Instance();
    for (size_t idx : m_activeIndicesBuffer) {
        float distSq = Vector2D::distanceSquared(
            center, edm.getHotDataByIndex(idx).transform.position);
        if (distSq <= radiusSq) {
            outEdmIndices.push_back(idx);
        }
    }

    // Filter player using cached edmIndex (no hash lookup)
    if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX) {
        std::erase(outEdmIndices, m_cachedPlayerEdmIdx);
    }
}

void AIManager::scanActiveHandlesInRadius(const Vector2D& center, float radius,
    std::vector<EntityHandle>& outHandles,
    bool excludePlayer) const {
    outHandles.clear();

    thread_local std::vector<size_t> t_edmBuffer;
    scanActiveIndicesInRadius(center, radius, t_edmBuffer, excludePlayer);

    auto& edm = EntityDataManager::Instance();
    outHandles.reserve(t_edmBuffer.size());
    std::transform(t_edmBuffer.begin(), t_edmBuffer.end(), std::back_inserter(outHandles),
        [&edm](size_t edmIdx) { return edm.getHandle(edmIdx); });
}

void AIManager::scanGuardsInRadius(const Vector2D& center, float radius,
    std::vector<size_t>& outEdmIndices,
    bool excludePlayer) const {
    outEdmIndices.clear();
    const float radiusSq = radius * radius;
    auto& edm = EntityDataManager::Instance();

    for (size_t edmIdx : m_guardEdmIndices) {
        if (edmIdx >= m_edmToStorageIndex.size()) {
            continue;
        }
        const size_t storageIdx = m_edmToStorageIndex[edmIdx];
        if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
            continue;
        }
        const auto& hotData = edm.getHotDataByIndex(edmIdx);
        if (!hotData.isAlive()) {
            continue;
        }
        float distSq = Vector2D::distanceSquared(center, hotData.transform.position);
        if (distSq <= radiusSq) {
            outEdmIndices.push_back(edmIdx);
        }
    }

    if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX) {
        std::erase(outEdmIndices, m_cachedPlayerEdmIdx);
    }
}

FactionStance AIManager::getStance(uint8_t fromFaction, uint8_t towardFaction) const {
    if (fromFaction >= MAX_FACTIONS || towardFaction >= MAX_FACTIONS) {
        return FactionStance::Neutral;
    }
    return m_factionStances[fromFaction][towardFaction];
}

void AIManager::refreshFactionHasHostile(uint8_t faction) {
    m_factionHasHostile[faction] = std::ranges::any_of(m_factionStances[faction],
        [](FactionStance stance) { return stance == FactionStance::Hostile; });
}

void AIManager::setStance(uint8_t fromFaction, uint8_t towardFaction, FactionStance stance) {
    if (fromFaction >= MAX_FACTIONS || towardFaction >= MAX_FACTIONS) {
        return;
    }
    if (fromFaction == towardFaction) {
        return;
    }
    const FactionStance oldStance = m_factionStances[fromFaction][towardFaction];
    commitDirectedStance(fromFaction, towardFaction, stance, 0);
    if (oldStance != stance) {
        FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
        recovery.lastDisturbGameTime = GameTimeManager::Instance().getTotalGameTimeSeconds();
        recovery.peaceActs = 0;
    }
}

bool AIManager::isHostileTo(uint8_t fromFaction, uint8_t towardFaction) const {
    return getStance(fromFaction, towardFaction) == FactionStance::Hostile;
}

bool AIManager::isAlliedTo(uint8_t fromFaction, uint8_t towardFaction) const {
    return getStance(fromFaction, towardFaction) == FactionStance::Allied;
}

void AIManager::worsenStance(uint8_t fromFaction, uint8_t towardFaction) {
    if (fromFaction >= MAX_FACTIONS || towardFaction >= MAX_FACTIONS) {
        return;
    }
    if (fromFaction == towardFaction) {
        return;
    }
    const FactionStance cell = m_factionStances[fromFaction][towardFaction];
    FactionStance next = cell;
    if (cell == FactionStance::Allied) {
        next = FactionStance::Neutral;
    } else if (cell == FactionStance::Neutral) {
        next = FactionStance::Hostile;
    }
    commitDirectedStance(fromFaction, towardFaction, next, 0);
    FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
    recovery.lastDisturbGameTime = GameTimeManager::Instance().getTotalGameTimeSeconds();
    recovery.peaceActs = 0;
    recovery.armed = true;
}

void AIManager::improveStance(uint8_t fromFaction, uint8_t towardFaction) {
    if (fromFaction >= MAX_FACTIONS || towardFaction >= MAX_FACTIONS) {
        return;
    }
    if (fromFaction == towardFaction) {
        return;
    }
    const FactionStance cell = m_factionStances[fromFaction][towardFaction];
    FactionStance next = cell;
    if (cell == FactionStance::Hostile) {
        next = FactionStance::Neutral;
    } else if (cell == FactionStance::Neutral) {
        next = FactionStance::Allied;
    }
    commitDirectedStance(fromFaction, towardFaction, next, 0);
}

void AIManager::noteFactionPeaceAct(uint8_t factionA, uint8_t factionB) {
    if (factionA >= MAX_FACTIONS || factionB >= MAX_FACTIONS) {
        return;
    }
    if (factionA == factionB) {
        return;
    }

    const float now = GameTimeManager::Instance().getTotalGameTimeSeconds();
    const auto stepDirected = [&](uint8_t fromFaction, uint8_t towardFaction) {
        if (m_factionStances[fromFaction][towardFaction] == FactionStance::Allied) {
            return;
        }
        FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
        ++recovery.peaceActs;
        if (recovery.peaceActs < STANCE_RECOVERY_PEACE_ACTS_PER_STEP) {
            return;
        }
        improveStance(fromFaction, towardFaction);
        recovery.peaceActs = 0;
        recovery.lastDisturbGameTime = now;
        if (m_factionStances[fromFaction][towardFaction] != FactionStance::Allied) {
            recovery.armed = true;
        }
    };
    stepDirected(factionA, factionB);
    stepDirected(factionB, factionA);
}

void AIManager::tickFactionStanceRecovery() {
    const float now = GameTimeManager::Instance().getTotalGameTimeSeconds();
    for (uint8_t fromFaction = 0; fromFaction < MAX_FACTIONS; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < MAX_FACTIONS; ++towardFaction) {
            if (fromFaction == towardFaction) {
                continue;
            }
            FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
            if (m_factionStances[fromFaction][towardFaction] == FactionStance::Allied) {
                recovery.armed = false;
                continue;
            }
            if (!recovery.armed) {
                continue;
            }
            if (now - recovery.lastDisturbGameTime < STANCE_RECOVERY_QUIET_GAME_SECONDS) {
                continue;
            }
            improveStance(fromFaction, towardFaction);
            recovery.lastDisturbGameTime = now;
        }
    }
}

void AIManager::restartStanceRecovery(uint8_t fromFaction, uint8_t towardFaction) {
    FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
    recovery.lastDisturbGameTime = GameTimeManager::Instance().getTotalGameTimeSeconds();
    recovery.peaceActs = 0;
    recovery.armed = true;
}

void AIManager::clearStanceRecovery() {
    for (auto& row : m_stanceRecovery) {
        row.fill(FactionStanceRecoveryCell{});
    }
}

void AIManager::captureFactionStances(const std::string& worldId, StanceSaveBlob& out) const {
    out.worldId = worldId;
    out.blockVersion = 1;
    out.stanceCount = MAX_FACTIONS;
    for (uint8_t fromFaction = 0; fromFaction < MAX_FACTIONS; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < MAX_FACTIONS; ++towardFaction) {
            out.cells[fromFaction][towardFaction] =
                static_cast<uint8_t>(m_factionStances[fromFaction][towardFaction]);
            const FactionStanceRecoveryCell& recovery =
                m_stanceRecovery[fromFaction][towardFaction];
            out.recovery[fromFaction][towardFaction].lastDisturbGameTime =
                recovery.lastDisturbGameTime;
            out.recovery[fromFaction][towardFaction].peaceActs = recovery.peaceActs;
            out.recovery[fromFaction][towardFaction].armed = recovery.armed ? 1 : 0;
        }
    }
}

void AIManager::restoreFactionStances(const StanceSaveBlob& blob,
    const std::string& currentWorldId) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }
    if (blob.stanceCount != MAX_FACTIONS) {
        return;
    }
    for (uint8_t fromFaction = 0; fromFaction < MAX_FACTIONS; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < MAX_FACTIONS; ++towardFaction) {
            const uint8_t cell = blob.cells[fromFaction][towardFaction];
            if (cell > static_cast<uint8_t>(FactionStance::Hostile)) {
                return;
            }
            if (fromFaction == towardFaction &&
                cell != static_cast<uint8_t>(FactionStance::Allied)) {
                return;
            }
        }
    }
    for (uint8_t fromFaction = 0; fromFaction < MAX_FACTIONS; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < MAX_FACTIONS; ++towardFaction) {
            m_factionStances[fromFaction][towardFaction] =
                static_cast<FactionStance>(blob.cells[fromFaction][towardFaction]);
            const StanceRecoverySaveCell& saved =
                blob.recovery[fromFaction][towardFaction];
            FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
            recovery.lastDisturbGameTime = saved.lastDisturbGameTime;
            recovery.peaceActs = saved.peaceActs;
            recovery.armed = saved.armed == 1;
        }
        refreshFactionHasHostile(fromFaction);
    }
}

WeatherType AIManager::getCurrentWeather() const {
    return static_cast<WeatherType>(m_lastWeatherType);
}

void AIManager::setCurrentWeather(WeatherType weather) {
    if (weather == WeatherType::Custom) {
        return;
    }
    const auto value = static_cast<uint8_t>(weather);
    if (value > static_cast<uint8_t>(WeatherType::Windy)) {
        return;
    }
    m_lastWeatherType = value;
}

void AIManager::resetFactionStances() {
    static_assert(kMonsterFactionId < MAX_FACTIONS,
        "kMonsterFactionId must fit the stance table");
    static_assert(kAnimalFactionId < MAX_FACTIONS,
        "kAnimalFactionId must fit the stance table");
    static_assert(kMonsterFactionId != kAnimalFactionId,
        "monster and animal faction ids must be distinct");

    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        m_factionStances[faction].fill(FactionStance::Neutral);
        m_factionStances[faction][faction] = FactionStance::Allied;
    }
    // Direct writes. setStance emits StanceChangedEvent; reset emits nothing.
    // Hostile toward humanoid factions, Neutral toward animals, Allied on the diagonal.
    for (uint8_t toward = 0; toward < MAX_FACTIONS; ++toward) {
        if (toward == kMonsterFactionId || toward == kAnimalFactionId) {
            continue;
        }
        m_factionStances[kMonsterFactionId][toward] = FactionStance::Hostile;
    }
    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        refreshFactionHasHostile(faction);
    }
    clearStanceRecovery();
}

void AIManager::commitDirectedStance(uint8_t fromFaction, uint8_t towardFaction,
    FactionStance newStance, uint32_t settlementId) {
    FactionStance& cell = m_factionStances[fromFaction][towardFaction];
    const FactionStance oldStance = cell;
    if (oldStance == newStance) {
        return;
    }
    cell = newStance;
    refreshFactionHasHostile(fromFaction);
    FactionStanceRecoveryCell& recovery = m_stanceRecovery[fromFaction][towardFaction];
    if (newStance == FactionStance::Allied) {
        recovery.armed = false;
        recovery.peaceActs = 0;
    } else {
        recovery.armed = true;
    }
    emitStanceChanged(fromFaction, towardFaction, oldStance, newStance, settlementId, false);
}

void AIManager::emitStanceChanged(uint8_t fromFaction, uint8_t towardFaction,
    FactionStance oldStance, FactionStance newStance,
    uint32_t settlementId, bool towardPlayer) {
    auto event = std::make_shared<StanceChangedEvent>(
        fromFaction, towardFaction, oldStance, newStance, settlementId, towardPlayer);
    EventManager::Instance().dispatchEvent(event, EventManager::DispatchMode::Immediate);
}

void AIManager::recordPlayerIncident(PlayerIncident incident, EntityHandle player,
    EntityHandle npc) {
    if (!player.isValid() || !npc.isValid()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t playerIdx = edm.getIndex(player);
    const size_t npcIdx = edm.getIndex(npc);
    if (playerIdx == SIZE_MAX || npcIdx == SIZE_MAX) {
        return;
    }
    if (edm.getHotDataByIndex(playerIdx).kind != EntityKind::Player) {
        return;
    }
    const auto& npcHot = edm.getHotDataByIndex(npcIdx);
    if (npcHot.kind != EntityKind::NPC) {
        return;
    }
    const auto& character = edm.getCharacterDataByIndex(npcIdx);
    // Category, not faction id: a goblin overridden onto faction 1 still
    // must not move Warrior standing.
    if (character.category == CreatureCategory::Monster ||
        character.category == CreatureCategory::Animal) {
        applyPlayerCreatureIncident(player, npcIdx, incident);
        return;
    }
    const uint8_t faction = character.faction;
    if (faction >= MAX_FACTIONS) {
        return;
    }

    int8_t delta = 0;
    switch (incident) {
        case PlayerIncident::Assault:
            if (relationFromStanding(edm.getPlayerFactionStanding(playerIdx, faction)) ==
                FactionStance::Hostile) {
                return;
            }
            delta = PLAYER_STANDING_ASSAULT_DELTA;
            break;
        case PlayerIncident::Kill:
            delta = PLAYER_STANDING_KILL_DELTA;
            break;
        case PlayerIncident::Theft:
            delta = PLAYER_STANDING_THEFT_DELTA;
            break;
        case PlayerIncident::Gift:
            delta = PLAYER_STANDING_GIFT_DELTA;
            break;
    }

    const Vector2D& npcPos = npcHot.transform.position;
    const auto territory = queryTerritoryAtPixel(npcPos.getX(), npcPos.getY());
    applyPlayerStandingDelta(player, playerIdx, faction, delta,
        territory ? territory->settlementId : 0);
}

void AIManager::adjustPlayerStanding(EntityHandle playerHandle, uint8_t towardFaction,
    int8_t delta) {
    if (!playerHandle.isValid() || towardFaction >= MAX_FACTIONS || delta == 0) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t idx = edm.getIndex(playerHandle);
    if (idx == SIZE_MAX || edm.getHotDataByIndex(idx).kind != EntityKind::Player) {
        return;
    }
    applyPlayerStandingDelta(playerHandle, idx, towardFaction, delta, 0);
}

void AIManager::applyPlayerStandingDelta(EntityHandle player, size_t playerIdx,
    uint8_t faction, int8_t delta, uint32_t settlementId) {
    auto& edm = EntityDataManager::Instance();
    const int8_t current = edm.getPlayerFactionStanding(playerIdx, faction);
    const int16_t next = std::clamp(
        static_cast<int16_t>(static_cast<int16_t>(current) + delta),
        static_cast<int16_t>(PLAYER_STANDING_MIN),
        static_cast<int16_t>(PLAYER_STANDING_MAX));
    const int8_t applied = static_cast<int8_t>(next - current);
    if (applied == 0) {
        return;
    }
    edm.addPlayerFactionStanding(playerIdx, faction, applied);

    const FactionStance oldRelation = relationFromStanding(current);
    const FactionStance newRelation = relationFromStanding(static_cast<int8_t>(next));
    if (oldRelation == newRelation) {
        return;
    }
    if (player == m_playerHandle) {
        syncFactionCollisionTowardPlayer(faction);
    }
    emitStanceChanged(faction, CharacterData::NO_FACTION, oldRelation, newRelation,
        settlementId, true);
}

void AIManager::seedPlayerCreatureRelationIfAbsent(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edmIndex >= edm.getHotDataArray().size()) {
        return;
    }
    const auto& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Monster &&
        character.category != CreatureCategory::Animal) {
        return;
    }
    if (edm.hasPlayerCreatureRelation(edmIndex)) {
        return;
    }

    int8_t score = 0;
    if (character.category == CreatureCategory::Monster) {
        const MonsterTypeInfo* info = edm.getMonsterTypeInfoById(character.typeId);
        const bool hostile = info == nullptr || info->hostileToPlayer;
        score = hostile ? PLAYER_STANDING_HOSTILE_AT : static_cast<int8_t>(0);
    } else {
        const SpeciesInfo* info = edm.getSpeciesInfoById(character.typeId);
        const bool predator = info != nullptr && info->predator;
        score = predator ? PLAYER_STANDING_HOSTILE_AT : static_cast<int8_t>(0);
    }
    edm.applyPlayerCreatureRelation(edmIndex).score = score;
}

void AIManager::applyPlayerCreatureIncident(EntityHandle player, size_t npcIdx,
    PlayerIncident incident) {
    auto& edm = EntityDataManager::Instance();
    seedPlayerCreatureRelationIfAbsent(npcIdx);
    if (!edm.hasPlayerCreatureRelation(npcIdx)) {
        return;
    }

    PlayerCreatureRelation& relation = edm.applyPlayerCreatureRelation(npcIdx);
    const int8_t current = relation.score;
    const FactionStance oldRelation = relationFromStanding(current);

    int8_t next;
    switch (incident) {
        case PlayerIncident::Assault:
            if (oldRelation == FactionStance::Hostile) {
                return;
            }
            next = PLAYER_STANDING_HOSTILE_AT;
            break;
        case PlayerIncident::Kill:
        case PlayerIncident::Theft:
        case PlayerIncident::Gift: {
            int8_t delta = 0;
            if (incident == PlayerIncident::Kill) {
                delta = PLAYER_STANDING_KILL_DELTA;
            } else if (incident == PlayerIncident::Theft) {
                delta = PLAYER_STANDING_THEFT_DELTA;
            } else {
                delta = PLAYER_STANDING_GIFT_DELTA;
            }
            const int16_t clamped = std::clamp(
                static_cast<int16_t>(static_cast<int16_t>(current) + delta),
                static_cast<int16_t>(PLAYER_STANDING_MIN),
                static_cast<int16_t>(PLAYER_STANDING_MAX));
            next = static_cast<int8_t>(clamped);
            break;
        }
    }

    if (next == current) {
        return;
    }
    relation.score = next;
    const int16_t applied = static_cast<int16_t>(
        static_cast<int16_t>(next) - static_cast<int16_t>(current));

    const FactionStance newRelation = relationFromStanding(next);
    if (oldRelation != newRelation) {
        if (player == m_playerHandle) {
            syncNpcCollisionTowardPlayer(npcIdx);
        }
        const uint8_t fromFaction = edm.getCharacterDataByIndex(npcIdx).faction;
        const Vector2D& npcPos = edm.getHotDataByIndex(npcIdx).transform.position;
        const auto territory = queryTerritoryAtPixel(npcPos.getX(), npcPos.getY());
        emitStanceChanged(fromFaction, CharacterData::NO_FACTION, oldRelation, newRelation,
            territory ? territory->settlementId : 0, true);
    }

    applyWitnessedCreatureIncident(player, npcIdx, applied);
}

void AIManager::applyWitnessedCreatureIncident(EntityHandle player, size_t victimIdx,
    int16_t appliedDelta) {
    if (appliedDelta == 0) {
        return;
    }
    const int8_t witnessDelta = static_cast<int8_t>(
        (static_cast<int>(appliedDelta) * PLAYER_INCIDENT_WITNESS_NUMERATOR) /
        PLAYER_INCIDENT_WITNESS_DENOMINATOR);
    if (witnessDelta == 0) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    if (victimIdx >= edm.getHotDataArray().size()) {
        return;
    }
    const auto& victimChar = edm.getCharacterDataByIndex(victimIdx);
    const CreatureCategory victimCategory = victimChar.category;
    const uint8_t victimTypeId = victimChar.typeId;
    const Vector2D victimPos = edm.getHotDataByIndex(victimIdx).transform.position;

    auto applyToWitness = [&](size_t edmIdx) {
        if (edmIdx == victimIdx) {
            return;
        }
        if (edmIdx >= m_edmToStorageIndex.size()) {
            return;
        }
        const size_t storageIdx = m_edmToStorageIndex[edmIdx];
        if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
            return;
        }
        const auto& hot = edm.getHotDataByIndex(edmIdx);
        if (!hot.isAlive()) {
            return;
        }
        const auto& character = edm.getCharacterDataByIndex(edmIdx);
        if (character.category != victimCategory || character.typeId != victimTypeId) {
            return;
        }

        seedPlayerCreatureRelationIfAbsent(edmIdx);
        if (!edm.hasPlayerCreatureRelation(edmIdx)) {
            return;
        }
        PlayerCreatureRelation& relation = edm.applyPlayerCreatureRelation(edmIdx);
        const int8_t current = relation.score;
        const FactionStance oldRelation = relationFromStanding(current);
        const int16_t clamped = std::clamp(
            static_cast<int16_t>(static_cast<int16_t>(current) + witnessDelta),
            static_cast<int16_t>(PLAYER_STANDING_MIN),
            static_cast<int16_t>(PLAYER_STANDING_MAX));
        const int8_t next = static_cast<int8_t>(clamped);
        if (next == current) {
            return;
        }
        relation.score = next;

        const FactionStance newRelation = relationFromStanding(next);
        if (oldRelation == newRelation) {
            return;
        }
        if (player == m_playerHandle) {
            syncNpcCollisionTowardPlayer(edmIdx);
        }
        const uint8_t fromFaction = character.faction;
        const Vector2D& witnessPos = hot.transform.position;
        const auto territory = queryTerritoryAtPixel(witnessPos.getX(), witnessPos.getY());
        emitStanceChanged(fromFaction, CharacterData::NO_FACTION, oldRelation, newRelation,
            territory ? territory->settlementId : 0, true);
    };

    if (m_npcSpatialGrid.empty()) {
        const float radiusSq =
            PLAYER_INCIDENT_WITNESS_RADIUS * PLAYER_INCIDENT_WITNESS_RADIUS;
        const size_t slotCount = edm.getHotDataArray().size();
        for (size_t edmIdx : m_storage.edmIndices) {
            if (edmIdx >= slotCount || edmIdx >= m_edmToStorageIndex.size()) {
                continue;
            }
            const size_t storageIdx = m_edmToStorageIndex[edmIdx];
            if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                continue;
            }
            const auto& hotData = edm.getHotDataByIndex(edmIdx);
            if (!hotData.isAlive()) {
                continue;
            }
            const float distSq =
                Vector2D::distanceSquared(victimPos, hotData.transform.position);
            if (distSq > radiusSq) {
                continue;
            }
            applyToWitness(edmIdx);
        }
        return;
    }

    m_npcSpatialGrid.queryRadius(victimPos, PLAYER_INCIDENT_WITNESS_RADIUS,
        [&](const AISpatialGrid::Entry& entry) { applyToWitness(entry.edmIndex); });
}

int8_t AIManager::getPlayerCreatureScore(size_t edmIndex) const {
    const PlayerCreatureRelation* relation =
        EntityDataManager::Instance().getPlayerCreatureRelation(edmIndex);
    return relation ? relation->score : static_cast<int8_t>(0);
}

FactionStance AIManager::getPlayerCreatureRelation(size_t edmIndex) const {
    return relationFromStanding(getPlayerCreatureScore(edmIndex));
}

void AIManager::capturePlayerStanding(EntityHandle player, const std::string& worldId,
    PlayerStandingSaveBlob& out) const {
    out.worldId = worldId;
    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        out.scores[faction] = getPlayerStanding(player, faction);
    }
}

int8_t AIManager::getPlayerStanding(EntityHandle playerHandle, uint8_t faction) const {
    if (!playerHandle.isValid() || faction >= MAX_FACTIONS) {
        return 0;
    }
    const auto& edm = EntityDataManager::Instance();
    const size_t idx = edm.getIndex(playerHandle);
    if (idx == SIZE_MAX) {
        return 0;
    }
    return edm.getPlayerFactionStanding(idx, faction);
}

void AIManager::restorePlayerFactionStanding(EntityHandle player,
    std::string_view savedWorldId,
    std::span<const int8_t> scores,
    std::string_view currentWorldId) {
    if (scores.size() != PlayerFactionStanding::FACTION_COUNT) {
        return;
    }
    if (!player.isValid()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t idx = edm.getIndex(player);
    if (idx == SIZE_MAX || edm.getHotDataByIndex(idx).kind != EntityKind::Player) {
        return;
    }

    std::array<int8_t, PlayerFactionStanding::FACTION_COUNT> next{};
    if (!savedWorldId.empty() && savedWorldId == currentWorldId) {
        for (uint8_t faction = 0; faction < PlayerFactionStanding::FACTION_COUNT; ++faction) {
            next[faction] = static_cast<int8_t>(std::clamp(
                static_cast<int16_t>(scores[faction]),
                static_cast<int16_t>(PLAYER_STANDING_MIN),
                static_cast<int16_t>(PLAYER_STANDING_MAX)));
        }
    }
    edm.replacePlayerFactionStanding(idx, next);

    if (player == m_playerHandle) {
        for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
            syncFactionCollisionTowardPlayer(faction);
        }
    }
}

void AIManager::restorePlayerCreatureScore(size_t edmIndex, int8_t score) {
    auto& edm = EntityDataManager::Instance();
    if (edmIndex >= edm.getHotDataArray().size()) {
        return;
    }
    const auto& hot = edm.getHotDataByIndex(edmIndex);
    if (hot.kind != EntityKind::NPC) {
        return;
    }
    const auto& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Monster &&
        character.category != CreatureCategory::Animal) {
        return;
    }

    const int8_t clamped = static_cast<int8_t>(std::clamp(
        static_cast<int16_t>(score),
        static_cast<int16_t>(PLAYER_STANDING_MIN),
        static_cast<int16_t>(PLAYER_STANDING_MAX)));
    edm.applyPlayerCreatureRelation(edmIndex).score = clamped;

    if (m_playerHandle.isValid() && edm.getIndex(m_playerHandle) != SIZE_MAX) {
        syncNpcCollisionTowardPlayer(edmIndex);
    }
}

FactionStance AIManager::getPlayerRelation(uint8_t faction) const {
    return relationFromStanding(getPlayerStanding(m_playerHandle, faction));
}

void AIManager::syncNpcCollisionTowardPlayer(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (edmIndex >= edm.getHotDataArray().size()) {
        return;
    }

    const auto& hot = edm.getHotDataByIndex(edmIndex);
    if (hot.kind != EntityKind::NPC) {
        return;
    }

    const auto& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category == CreatureCategory::Monster ||
        character.category == CreatureCategory::Animal) {
        edm.setNpcCollisionAsEnemy(edmIndex,
            getPlayerCreatureRelation(edmIndex) == FactionStance::Hostile);
        return;
    }

    const uint8_t npcFaction = character.faction;
    if (npcFaction >= MAX_FACTIONS) {
        return;
    }

    edm.setNpcCollisionAsEnemy(edmIndex, getPlayerRelation(npcFaction) == FactionStance::Hostile);
}

void AIManager::syncFactionCollisionTowardPlayer(uint8_t faction) {
    if (faction >= MAX_FACTIONS) {
        return;
    }
    auto& edm = EntityDataManager::Instance();
    const bool asEnemy = getPlayerRelation(faction) == FactionStance::Hostile;
    for (size_t edmIdx : m_factionEdmIndices[faction]) {
        if (edmIdx >= edm.getHotDataArray().size() ||
            edm.getHotDataByIndex(edmIdx).kind != EntityKind::NPC) {
            continue;
        }
        const auto category = edm.getCharacterDataByIndex(edmIdx).category;
        if (category == CreatureCategory::Monster ||
            category == CreatureCategory::Animal) {
            continue;
        }
        edm.setNpcCollisionAsEnemy(edmIdx, asEnemy);
    }
}

std::optional<AIManager::TerritoryQueryResult> AIManager::queryTerritoryAtPixel(
    float worldX, float worldY) const {
    const auto settlement = WorldManager::Instance().findSettlementAtPixel(worldX, worldY);
    if (!settlement.has_value()) {
        return std::nullopt;
    }
    return TerritoryQueryResult{settlement->id, settlement->faction};
}

std::optional<AIManager::TerritoryQueryResult> AIManager::queryTerritoryAtTile(
    int tileX, int tileY) const {
    const auto settlement = WorldManager::Instance().findSettlementAtTile(tileX, tileY);
    if (!settlement.has_value()) {
        return std::nullopt;
    }
    return TerritoryQueryResult{settlement->id, settlement->faction};
}

void AIManager::publishFearContagionSnapshot(std::span<const size_t> decayingIndices,
    float decayDt) {
    auto& edm = EntityDataManager::Instance();
    const size_t count = edm.getHotDataArray().size();
    m_fearContagionSnapshot.assign(count, 0.0f);

    for (size_t edmIdx : m_storage.edmIndices) {
        if (edmIdx < count && edm.hasMemoryData(edmIdx)) {
            m_fearContagionSnapshot[edmIdx] = edm.getMemoryData(edmIdx).emotions.fear;
        }
    }

    const float factor = std::max(0.0f, 1.0f - (0.05f * decayDt));
    for (size_t idx : decayingIndices) {
        if (idx < count && edm.hasMemoryData(idx)) {
            m_fearContagionSnapshot[idx] *= factor;
        }
    }
}

void AIManager::publishCoarseVisitSources(std::span<const size_t> sources) {
    auto& edm = EntityDataManager::Instance();
    const size_t count = edm.getHotDataArray().size();
    if (m_coarseVisitSourceStamp.size() != count) {
        m_coarseVisitSourceStamp.resize(count, 0);
    }

    ++m_coarseVisitSourceGeneration;
    if (m_coarseVisitSourceGeneration == 0) {
        std::fill(m_coarseVisitSourceStamp.begin(), m_coarseVisitSourceStamp.end(), 0);
        m_coarseVisitSourceGeneration = 1;
    }

    for (size_t idx : sources) {
        if (idx < m_coarseVisitSourceStamp.size()) {
            m_coarseVisitSourceStamp[idx] = m_coarseVisitSourceGeneration;
        }
    }
}

bool AIManager::isCoarseVisitSource(size_t edmIndex) const {
    return m_coarseVisitSourceGeneration != 0 &&
        edmIndex < m_coarseVisitSourceStamp.size() &&
        m_coarseVisitSourceStamp[edmIndex] == m_coarseVisitSourceGeneration;
}

void AIManager::clearCoarseVisitSources() {
    m_coarseVisitSourceStamp.clear();
    m_coarseVisitSourceGeneration = 0;
}

float AIManager::getFearContagionSnapshot(size_t edmIndex) const {
    if (edmIndex >= m_fearContagionSnapshot.size()) {
        return 0.0f;
    }
    return m_fearContagionSnapshot[edmIndex];
}

void AIManager::publishCoarseFrameCaches() {
    if (!m_initialized.load(std::memory_order_acquire)) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    m_coarsePlayerHandle = {};
    m_coarsePlayerPosition = {};
    m_coarsePlayerVelocity = {};
    m_coarsePlayerValid = false;
    {
        std::shared_lock<std::shared_mutex> lock(m_entitiesMutex);
        m_coarsePlayerHandle = m_playerHandle;
        m_coarsePlayerValid = m_playerHandle.isValid();
        if (m_coarsePlayerValid) {
            const size_t playerIdx = edm.getIndex(m_playerHandle);
            m_cachedPlayerEdmIdx = playerIdx;
            if (playerIdx != SIZE_MAX) {
                const auto& playerTransform = edm.getTransformByIndex(playerIdx);
                m_coarsePlayerPosition = playerTransform.position;
                m_coarsePlayerVelocity = playerTransform.velocity;
            }
        } else {
            m_cachedPlayerEdmIdx = SIZE_MAX;
        }
    }

    m_playerHostileByFaction.fill(false);
    if (m_cachedPlayerEdmIdx != SIZE_MAX) {
        for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
            m_playerHostileByFaction[faction] =
                relationFromStanding(edm.getPlayerFactionStanding(
                    m_cachedPlayerEdmIdx, faction)) == FactionStance::Hostile;
        }
    }

    const size_t slotCount = edm.getHotDataArray().size();
    m_creatureHostileTowardPlayer.assign(slotCount, 0);
    const auto scores = edm.playerCreatureRelationSidecar().dense();
    const auto owners = edm.playerCreatureRelationSidecar().owners();
    for (size_t i = 0; i < scores.size(); ++i) {
        const uint32_t edmIdx = owners[i];
        if (edmIdx < slotCount &&
            relationFromStanding(scores[i].score) == FactionStance::Hostile) {
            m_creatureHostileTowardPlayer[edmIdx] = 1;
        }
    }

    m_coarseGameTime = GameTimeManager::Instance().getTotalGameTimeSeconds();
    m_environmentSnapshot = combineEnvironmentScales(
        hourToTimePeriod(GameTimeManager::Instance().getGameHour()),
        static_cast<WeatherType>(m_lastWeatherType));
    m_publishedWeather = static_cast<WeatherType>(m_lastWeatherType);
    m_publishedSeason = GameTimeManager::Instance().getSeason();
    refreshShelterPublish();
    const size_t rebuildsBefore = m_harvestableSnapshotRebuilds;
    refreshHarvestableSnapshot();
    refreshScarcityPublish(m_harvestableSnapshotRebuilds != rebuildsBefore);
    rebuildNpcSpatialGrid();
}

void AIManager::rebuildNpcSpatialGrid() {
    auto& edm = EntityDataManager::Instance();
    const size_t slotCount = edm.getHotDataArray().size();
    m_spatialIndexBuffer.clear();
    m_spatialScanRank.assign(slotCount, UINT32_MAX);

    uint32_t rank = 0;
    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        for (size_t edmIdx : m_factionEdmIndices[faction]) {
            if (edmIdx < slotCount) {
                m_spatialScanRank[edmIdx] = rank;
            }
            ++rank;
        }
    }

    for (size_t edmIdx : m_storage.edmIndices) {
        if (edmIdx >= slotCount || edmIdx >= m_edmToStorageIndex.size()) {
            continue;
        }
        const size_t storageIdx = m_edmToStorageIndex[edmIdx];
        if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIdx).isAlive()) {
            continue;
        }
        m_spatialIndexBuffer.push_back(edmIdx);
    }

    m_publishedNpcPositions.assign(slotCount, Vector2D{});
    m_publishedNpcValid.assign(slotCount, 0);
    m_npcSpatialGrid.rebuild(m_spatialIndexBuffer, [&edm, this](size_t edmIdx) {
        AISpatialGrid::Entry entry;
        const auto& hot = edm.getHotDataByIndex(edmIdx);
        entry.edmIndex = edmIdx;
        entry.position = hot.transform.position;
        entry.faction = edm.getCharacterDataByIndex(edmIdx).faction;
        entry.tier = static_cast<uint8_t>(hot.tier);
        entry.tracked = edm.isTrackedActor(edmIdx);
        entry.hasMemory = edm.hasMemoryData(edmIdx);
        if (edmIdx < m_publishedNpcPositions.size()) {
            m_publishedNpcPositions[edmIdx] = entry.position;
            m_publishedNpcValid[edmIdx] = 1;
        }
        return entry;
    });
}

bool AIManager::alliedWalkAccepts(uint8_t fromFaction, size_t edmIdx, uint8_t faction,
    bool excludePlayer) const {
    auto& edm = EntityDataManager::Instance();
    if (edmIdx >= m_edmToStorageIndex.size()) {
        return false;
    }
    const size_t storageIdx = m_edmToStorageIndex[edmIdx];
    if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
        return false;
    }
    if (!edm.getHotDataByIndex(edmIdx).isAlive()) {
        return false;
    }
    if (faction >= MAX_FACTIONS ||
        m_factionStances[fromFaction][faction] != FactionStance::Allied) {
        return false;
    }
    if (edmIdx >= m_spatialScanRank.size() ||
        m_spatialScanRank[edmIdx] == UINT32_MAX) {
        return false;
    }
    if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX &&
        edmIdx == m_cachedPlayerEdmIdx) {
        return false;
    }
    return true;
}

AISpatialGrid::Entry AIManager::fillAlliedWalkEntry(size_t edmIdx) const {
    auto& edm = EntityDataManager::Instance();
    AISpatialGrid::Entry entry;
    const auto& hot = edm.getHotDataByIndex(edmIdx);
    entry.edmIndex = edmIdx;
    entry.position = hot.transform.position;
    entry.faction = edm.getCharacterDataByIndex(edmIdx).faction;
    entry.tier = static_cast<uint8_t>(hot.tier);
    entry.tracked = edm.isTrackedActor(edmIdx);
    entry.hasMemory = edm.hasMemoryData(edmIdx);
    return entry;
}

void AIManager::emitFactionScanHits(uint8_t fromFaction, FactionStance requiredStance,
    const Vector2D& center, float radius, std::vector<size_t>& outEdmIndices,
    bool excludePlayer) const {
    auto& edm = EntityDataManager::Instance();
    if (m_npcSpatialGrid.empty()) {
        const float radiusSq = radius * radius;
        for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
            if (m_factionStances[fromFaction][faction] != requiredStance) {
                continue;
            }
            for (size_t edmIdx : m_factionEdmIndices[faction]) {
                if (edmIdx >= m_edmToStorageIndex.size()) {
                    continue;
                }
                const size_t storageIdx = m_edmToStorageIndex[edmIdx];
                if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                    continue;
                }
                const auto& hotData = edm.getHotDataByIndex(edmIdx);
                if (!hotData.isAlive()) {
                    continue;
                }
                const float distSq =
                    Vector2D::distanceSquared(center, hotData.transform.position);
                if (distSq <= radiusSq) {
                    outEdmIndices.push_back(edmIdx);
                }
            }
        }
    } else {
        m_npcSpatialGrid.queryRadius(center, radius,
            [&](const AISpatialGrid::Entry& entry) {
                const size_t edmIdx = entry.edmIndex;
                if (edmIdx >= m_edmToStorageIndex.size()) {
                    return;
                }
                const size_t storageIdx = m_edmToStorageIndex[edmIdx];
                if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                    return;
                }
                const auto& hotData = edm.getHotDataByIndex(edmIdx);
                if (!hotData.isAlive()) {
                    return;
                }
                if (entry.faction >= MAX_FACTIONS ||
                    m_factionStances[fromFaction][entry.faction] != requiredStance) {
                    return;
                }
                if (edmIdx >= m_spatialScanRank.size() ||
                    m_spatialScanRank[edmIdx] == UINT32_MAX) {
                    return;
                }
                outEdmIndices.push_back(edmIdx);
            });
        std::sort(outEdmIndices.begin(), outEdmIndices.end(),
            [this](size_t lhs, size_t rhs) {
                return m_spatialScanRank[lhs] < m_spatialScanRank[rhs];
            });
    }

    if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX) {
        std::erase(outEdmIndices, m_cachedPlayerEdmIdx);
    }
}

bool AIManager::isFactionHostileTowardPlayer(uint8_t faction) const {
    return faction < MAX_FACTIONS && m_playerHostileByFaction[faction];
}

bool AIManager::isCreatureHostileTowardPlayer(size_t edmIndex) const {
    return edmIndex < m_creatureHostileTowardPlayer.size() &&
        m_creatureHostileTowardPlayer[edmIndex] != 0;
}

bool AIManager::hostileTowardPlayer(size_t edmIndex) const {
    if (!m_coarsePlayerValid) {
        return false;
    }
    const CharacterData& characterData =
        EntityDataManager::Instance().getCharacterDataByIndex(edmIndex);
    const bool wildlife = characterData.category == CreatureCategory::Monster ||
        characterData.category == CreatureCategory::Animal;
    if (wildlife) {
        return isCreatureHostileTowardPlayer(edmIndex);
    }
    return characterData.faction < MAX_FACTIONS &&
        isFactionHostileTowardPlayer(characterData.faction);
}

HarvestableSnapshotView AIManager::getHarvestableSnapshotView() const {
    return harvestableSnapshotView();
}

const std::array<FactionStance, AIManager::MAX_FACTIONS>& AIManager::getFactionStanceRow(
    uint8_t faction) const {
    if (faction >= MAX_FACTIONS) {
        return kNeutralFactionStanceRow;
    }
    return m_factionStances[faction];
}

bool AIManager::factionRowHasHostile(uint8_t faction) const {
    if (faction >= MAX_FACTIONS) {
        return false;
    }
    return m_factionHasHostile[faction];
}

void AIManager::scanAlliedInRadius(uint8_t fromFaction, const Vector2D& center,
    float radius,
    std::vector<size_t>& outEdmIndices,
    bool excludePlayer) const {
    outEdmIndices.clear();
    if (fromFaction >= MAX_FACTIONS) {
        return;
    }
    emitFactionScanHits(fromFaction, FactionStance::Allied, center, radius,
        outEdmIndices, excludePlayer);
}

void AIManager::scanHostileInRadius(uint8_t fromFaction, const Vector2D& center,
    float radius,
    std::vector<size_t>& outEdmIndices,
    bool excludePlayer) const {
    outEdmIndices.clear();
    if (fromFaction >= MAX_FACTIONS || !m_factionHasHostile[fromFaction]) {
        return;
    }
    emitFactionScanHits(fromFaction, FactionStance::Hostile, center, radius,
        outEdmIndices, excludePlayer);
}

size_t AIManager::findNearestHostileIndex(uint8_t fromFaction, const Vector2D& center,
    bool excludePlayer) const {
    if (fromFaction >= MAX_FACTIONS || !m_factionHasHostile[fromFaction]) {
        return SIZE_MAX;
    }

    size_t nearest = SIZE_MAX;
    float nearestDistSq = std::numeric_limits<float>::max();
    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        if (m_factionStances[fromFaction][faction] != FactionStance::Hostile) {
            continue;
        }
        for (size_t edmIdx : m_factionEdmIndices[faction]) {
            if (edmIdx >= m_edmToStorageIndex.size()) {
                continue;
            }
            const size_t storageIdx = m_edmToStorageIndex[edmIdx];
            if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                continue;
            }
            if (edmIdx >= m_publishedNpcValid.size() || m_publishedNpcValid[edmIdx] == 0) {
                continue;
            }
            if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX &&
                edmIdx == m_cachedPlayerEdmIdx) {
                continue;
            }
            const float distSq =
                Vector2D::distanceSquared(center, m_publishedNpcPositions[edmIdx]);
            if (distSq < nearestDistSq ||
                (distSq == nearestDistSq && edmIdx < nearest)) {
                nearestDistSq = distSq;
                nearest = edmIdx;
            }
        }
    }
    return nearest;
}

bool AIManager::getPublishedNpcPosition(size_t edmIndex, Vector2D& outPosition) const {
    if (edmIndex >= m_publishedNpcValid.size() || m_publishedNpcValid[edmIndex] == 0) {
        return false;
    }
    outPosition = m_publishedNpcPositions[edmIndex];
    return true;
}

void AIManager::addToIndices(size_t edmIndex, BehaviorType behaviorType) {
    // Guard index
    if (behaviorType == BehaviorType::Guard) {
        if (std::find(m_guardEdmIndices.begin(), m_guardEdmIndices.end(), edmIndex) == m_guardEdmIndices.end()) {
            m_guardEdmIndices.push_back(edmIndex);
        }
    }
    // Faction index
    auto& edm = EntityDataManager::Instance();
    uint8_t faction = edm.getCharacterDataByIndex(edmIndex).faction;
    if (faction < MAX_FACTIONS) {
        auto& factionVec = m_factionEdmIndices[faction];
        if (std::find(factionVec.begin(), factionVec.end(), edmIndex) == factionVec.end()) {
            factionVec.push_back(edmIndex);
        }
    }
}

void AIManager::removeFromIndices(size_t edmIndex, BehaviorType oldBehaviorType) {
    if (oldBehaviorType == BehaviorType::Guard) {
        std::erase(m_guardEdmIndices, edmIndex);
    }
    auto& edm = EntityDataManager::Instance();
    uint8_t faction = edm.getCharacterDataByIndex(edmIndex).faction;
    if (faction < MAX_FACTIONS) {
        std::erase(m_factionEdmIndices[faction], edmIndex);
    }
}

void AIManager::commitQueuedFactionChanges() {
    VoidLight::AICommandBus::Instance().drainFactionChanges(m_pendingFactionChanges);
    if (m_pendingFactionChanges.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

    for (const auto& cmd : m_pendingFactionChanges) {
        if (!cmd.targetHandle.isValid()) {
            continue;
        }

        const size_t edmIndex = edm.getIndex(cmd.targetHandle);
        if (edmIndex == SIZE_MAX || edmIndex != cmd.targetEdmIndex ||
            edmIndex >= m_edmToStorageIndex.size()) {
            continue;
        }

        const size_t storageIdx = m_edmToStorageIndex[edmIndex];
        if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
            continue;
        }

        const uint8_t currentFaction = edm.getCharacterDataByIndex(edmIndex).faction;
        if (currentFaction >= MAX_FACTIONS) {
            continue;
        }

        for (auto& factionVec : m_factionEdmIndices) {
            std::erase(factionVec, edmIndex);
        }

        auto& targetFaction = m_factionEdmIndices[currentFaction];
        if (std::find(targetFaction.begin(), targetFaction.end(), edmIndex) == targetFaction.end()) {
            targetFaction.push_back(edmIndex);
        }
        syncNpcCollisionTowardPlayer(edmIndex);
    }
}

void AIManager::commitQueuedMeleeFallbackEquips() {
    VoidLight::AICommandBus::Instance().drainMeleeFallbackEquips(
        m_pendingMeleeFallbackEquips);
    if (m_pendingMeleeFallbackEquips.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::sort(m_pendingMeleeFallbackEquips.begin(),
        m_pendingMeleeFallbackEquips.end(),
        [](const auto& lhs, const auto& rhs) {
            if (lhs.targetEdmIndex != rhs.targetEdmIndex) {
                return lhs.targetEdmIndex < rhs.targetEdmIndex;
            }
            return lhs.sequence > rhs.sequence;
        });

    size_t i = 0;
    while (i < m_pendingMeleeFallbackEquips.size()) {
        const auto& cmd = m_pendingMeleeFallbackEquips[i];
        const size_t edmIndex = cmd.targetEdmIndex;

        size_t runEnd = i + 1;
        while (runEnd < m_pendingMeleeFallbackEquips.size() &&
            m_pendingMeleeFallbackEquips[runEnd].targetEdmIndex == edmIndex) {
            ++runEnd;
        }

        if (cmd.targetHandle.isValid()) {
            const size_t resolvedEdmIndex = edm.getIndex(cmd.targetHandle);
            if (resolvedEdmIndex != SIZE_MAX && resolvedEdmIndex == edmIndex) {
                const bool equippedFallback =
                    equipFirstAvailableMeleeWeapon(edm, cmd.targetHandle);
                AI_DEBUG_IF(!equippedFallback,
                    "No melee fallback weapon available for ranged attacker");
            }
        }

        i = runEnd;
    }
}

void AIManager::commitQueuedRangedAttacks() {
    VoidLight::AICommandBus::Instance().drainRangedAttacks(m_pendingRangedAttacks);
    if (m_pendingRangedAttacks.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::sort(m_pendingRangedAttacks.begin(), m_pendingRangedAttacks.end(),
        [](const auto& lhs, const auto& rhs) {
            if (lhs.attackerEdmIndex != rhs.attackerEdmIndex) {
                return lhs.attackerEdmIndex < rhs.attackerEdmIndex;
            }
            return lhs.sequence < rhs.sequence;
        });

    for (const auto& cmd : m_pendingRangedAttacks) {
        if (!cmd.attackerHandle.isValid() || cmd.projectileSpeed <= 0.0f) {
            continue;
        }

        const size_t resolvedEdmIndex = edm.getIndex(cmd.attackerHandle);
        if (resolvedEdmIndex == SIZE_MAX ||
            resolvedEdmIndex != cmd.attackerEdmIndex) {
            continue;
        }

        Vector2D direction = cmd.targetPos - cmd.attackerPos;
        const float dist = direction.length();
        if (dist < 1.0f) {
            continue;
        }
        direction = direction * (1.0f / dist);

        InventoryResourceChange ammoChange{};
        if (!edm.consumeRequiredAmmoForRangedAttack(cmd.attackerHandle,
                ammoChange)) {
            const bool equippedFallback =
                equipFirstAvailableMeleeWeapon(edm, cmd.attackerHandle);
            VoidLight::AICommandBus::Instance().enqueueBehaviorMessage(
                cmd.attackerHandle, resolvedEdmIndex,
                BehaviorMessage::RANGED_ATTACK_FAILED);
            AI_DEBUG_IF(!equippedFallback,
                "No melee fallback weapon available for ranged attacker");
            continue;
        }

        dispatchResourceChange(cmd.attackerHandle, ammoChange, "ammo_consumed");

        const Vector2D spawnPos =
            cmd.attackerPos + direction * NPC_PROJECTILE_SPAWN_OFFSET;
        const Vector2D velocity = direction * cmd.projectileSpeed;
        const float lifetime = (cmd.attackRange / cmd.projectileSpeed) + 0.5f;
        const EntityHandle projectile =
            edm.createProjectile(spawnPos, velocity, cmd.attackerHandle,
                cmd.damage, lifetime);
        if (!projectile.isValid()) {
            VoidLight::AICommandBus::Instance().enqueueBehaviorMessage(
                cmd.attackerHandle, resolvedEdmIndex,
                BehaviorMessage::RANGED_ATTACK_FAILED);
        }
    }
}

void AIManager::commitQueuedHarvests() {
    VoidLight::AICommandBus::Instance().drainHarvests(m_pendingHarvests);
    if (m_pendingHarvests.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    // Per-node arbitration: lowest harvester EDM index wins, independent of
    // worker enqueue order; later commands on the same node see it depleted
    // inside HarvestCommit and are rejected.
    std::sort(m_pendingHarvests.begin(), m_pendingHarvests.end(),
        [](const auto& lhs, const auto& rhs) {
            if (lhs.harvestableStaticIndex != rhs.harvestableStaticIndex) {
                return lhs.harvestableStaticIndex < rhs.harvestableStaticIndex;
            }
            return lhs.harvesterEdmIndex < rhs.harvesterEdmIndex;
        });

    auto& needSidecar = edm.npcNeedSidecar();
    for (const auto& cmd : m_pendingHarvests) {
        m_consumptionChanges.clear();
        if (!cmd.harvesterHandle.isValid()) {
            continue;
        }
        const size_t harvesterIdx = edm.getIndex(cmd.harvesterHandle);
        if (harvesterIdx == SIZE_MAX || harvesterIdx != cmd.harvesterEdmIndex) {
            continue;
        }

        const uint32_t inventoryIndex = edm.getCharacterDataByIndex(harvesterIdx).inventoryIndex;
        if (inventoryIndex == INVALID_INVENTORY_INDEX) {
            continue;
        }

        const size_t nodeIdx = edm.getIndex(cmd.harvestableHandle);
        if (cmd.harvestableHandle.kind != EntityKind::Harvestable || nodeIdx == SIZE_MAX ||
            edm.getStaticHandle(nodeIdx) != cmd.harvestableHandle) {
            continue;
        }

        const Vector2D harvesterPos = edm.getTransformByIndex(harvesterIdx).position;
        const Vector2D nodePos = edm.getStaticHotDataByIndex(nodeIdx).transform.position;
        const float distSq = (nodePos - harvesterPos).lengthSquared();
        if (distSq > Behaviors::FORAGE_STALL_REACH * Behaviors::FORAGE_STALL_REACH) {
            continue;
        }

        // Capacity pre-check for the largest possible yield, before depletion.
        // A miss sheds Material; only a shed that cannot free the yield abandons.
        const HarvestableData& node =
            edm.getHarvestableData(edm.getStaticHotDataByIndex(nodeIdx).typeLocalIndex);
        const int required = std::max(node.yieldMin, node.yieldMax);
        if (required <= 0) {
            continue;
        }
        if (!edm.canAddToInventory(inventoryIndex, node.yieldResource, required)) {
            const bool fits = Behaviors::consumeForHarvest(harvesterIdx, inventoryIndex,
                node.yieldResource, required, m_consumptionChanges);
            // Failed rollback still reports units that stayed removed. Harvest
            // runs only when the yield fits.
            if (!fits) {
                for (const auto& change : m_consumptionChanges) {
                    dispatchResourceChange(cmd.harvesterHandle, change, "consumed");
                }
                if (auto* need = needSidecar.get(static_cast<uint32_t>(harvesterIdx))) {
                    Behaviors::abandonForageInventoryFull(harvesterIdx, *need);
                }
                continue;
            }
        }

        const auto yield = VoidLight::HarvestCommit::commit(cmd.harvestableHandle,
            cmd.harvesterHandle, VoidLight::HarvestCommit::NPC_HARVEST_RESERVE);
        if (!yield) {
            if (!m_consumptionChanges.empty()) {
                (void)Behaviors::restoreHarvestShed(harvesterIdx, inventoryIndex, m_consumptionChanges);
                for (const auto& change : m_consumptionChanges) {
                    dispatchResourceChange(cmd.harvesterHandle, change, "consumed");
                }
            }
            continue;
        }

        for (const auto& change : m_consumptionChanges) {
            dispatchResourceChange(cmd.harvesterHandle, change, "consumed");
        }

        const int oldQuantity = edm.getInventoryQuantity(inventoryIndex, yield->resource);
        if (edm.addToInventory(inventoryIndex, yield->resource, yield->quantity)) {
            dispatchResourceChange(cmd.harvesterHandle,
                {yield->resource, oldQuantity, oldQuantity + yield->quantity}, "harvested");
            edm.appendRestockPending(cmd.harvesterHandle, yield->resource, yield->quantity);
        }

        if (auto* need = needSidecar.get(static_cast<uint32_t>(harvesterIdx))) {
            Behaviors::satisfyNeed(*need);
            Behaviors::restoreHomeRole(harvesterIdx);
        }
    }
}

void AIManager::refreshHarvestableSnapshot() {
    const auto& wrm = WorldResourceManager::Instance();
    if (!wrm.isInitialized()) {
        if (!m_harvestableSnapshot.empty()) {
            clearHarvestableSnapshot();
        }
        return;
    }

    // Read the version before copying so a concurrent bump forces a later rebuild.
    const uint64_t version = wrm.getHarvestableVersion();
    if (version == m_harvestableSnapshotVersion) {
        return;
    }

    wrm.copyHarvestableIndices(wrm.getActiveWorld(), m_harvestableIndexScratch);
    // copyHarvestableIndices order is unspecified; sort for deterministic scans and so
    // Forage can validate by staticIndex binary search.
    std::sort(m_harvestableIndexScratch.begin(), m_harvestableIndexScratch.end());

    auto& edm = EntityDataManager::Instance();
    m_harvestableEntryScratch.clear();
    m_harvestableEntryScratch.reserve(m_harvestableIndexScratch.size());
    for (const size_t staticIndex : m_harvestableIndexScratch) {
        const EntityHandle handle = edm.getStaticHandle(staticIndex);
        if (!handle.isValid() || handle.kind != EntityKind::Harvestable) {
            continue;
        }
        const auto& hot = edm.getStaticHotDataByIndex(staticIndex);
        if (edm.getHarvestableData(hot.typeLocalIndex).isDepleted) {
            continue;
        }
        m_harvestableEntryScratch.push_back(
            {hot.transform.position, handle, static_cast<uint32_t>(staticIndex)});
    }
    bucketHarvestableSnapshot();
    m_harvestableSnapshotVersion = version;
    ++m_harvestableSnapshotRebuilds;
}

void AIManager::bucketHarvestableSnapshot() {
    const size_t count = m_harvestableEntryScratch.size();
    m_harvestableSnapshot.resize(count);
    if (count == 0) {
        m_harvestableCellStarts.clear();
        m_harvestableGridOrigin = Vector2D(0.0f, 0.0f);
        m_harvestableGridCols = 0;
        m_harvestableGridRows = 0;
        return;
    }

    float minX = m_harvestableEntryScratch.front().position.getX();
    float minY = m_harvestableEntryScratch.front().position.getY();
    float maxX = minX;
    float maxY = minY;
    for (const auto& entry : m_harvestableEntryScratch) {
        minX = std::min(minX, entry.position.getX());
        minY = std::min(minY, entry.position.getY());
        maxX = std::max(maxX, entry.position.getX());
        maxY = std::max(maxY, entry.position.getY());
    }
    constexpr float CELL = HarvestableSnapshotView::CELL_SIZE;
    m_harvestableGridOrigin = Vector2D(minX, minY);
    m_harvestableGridCols = static_cast<uint32_t>((maxX - minX) / CELL) + 1;
    m_harvestableGridRows = static_cast<uint32_t>((maxY - minY) / CELL) + 1;

    // Counting sort by cell. Readers compute cells through the same view
    // helpers, so builder and workers always agree on an entry's cell.
    const size_t cellCount = static_cast<size_t>(m_harvestableGridCols) * m_harvestableGridRows;
    m_harvestableCellStarts.assign(cellCount + 1, 0);
    const HarvestableSnapshotView grid{{}, {}, m_harvestableGridOrigin, m_harvestableGridCols,
        m_harvestableGridRows};
    auto cellOf = [&grid](const Vector2D& position) {
        return static_cast<size_t>(grid.cellRow(position.getY())) * grid.cols +
            grid.cellColumn(position.getX());
    };
    for (const auto& entry : m_harvestableEntryScratch) {
        ++m_harvestableCellStarts[cellOf(entry.position)];
    }
    // Inclusive prefix sum: each slot holds its cell's end offset.
    for (size_t cell = 1; cell < cellCount; ++cell) {
        m_harvestableCellStarts[cell] += m_harvestableCellStarts[cell - 1];
    }
    m_harvestableCellStarts[cellCount] = static_cast<uint32_t>(count);
    // Reverse scatter decrements each end offset down to its cell's start and
    // keeps ascending staticIndex order inside every cell.
    for (size_t i = count; i-- > 0;) {
        const auto& entry = m_harvestableEntryScratch[i];
        m_harvestableSnapshot[--m_harvestableCellStarts[cellOf(entry.position)]] = entry;
    }
}

HarvestableSnapshotView AIManager::harvestableSnapshotView() const {
    return {m_harvestableSnapshot, m_harvestableCellStarts, m_harvestableGridOrigin,
        m_harvestableGridCols, m_harvestableGridRows};
}

void AIManager::clearHarvestableSnapshot() {
    m_harvestableSnapshot.clear();
    m_harvestableEntryScratch.clear();
    m_harvestableIndexScratch.clear();
    m_harvestableCellStarts.clear();
    m_harvestableGridOrigin = Vector2D(0.0f, 0.0f);
    m_harvestableGridCols = 0;
    m_harvestableGridRows = 0;
    m_harvestableSnapshotVersion = UINT64_MAX;
    m_scarceAreas.clear();
    m_settlementCenters.clear();
    m_scarcityClusters.clear();
    m_settlementScratch.clear();
    m_shelterWalkables.clear();
    m_shelterWalkableVersion = UINT64_MAX;
    m_publishedWeather = WeatherType::Clear;
    m_publishedSeason = Season::Spring;
}

void AIManager::refreshShelterPublish() {
    if (!WorldManager::Instance().isInitialized()) {
        m_shelterWalkables.clear();
        m_shelterWalkableVersion = UINT64_MAX;
        return;
    }
    const uint64_t version = WorldManager::Instance().getWorldVersion();
    if (version == m_shelterWalkableVersion) {
        return;
    }
    WorldManager::Instance().copyBuildingShelterWalkables(m_shelterWalkables);
    m_shelterWalkableVersion = version;
}

void AIManager::refreshScarcityPublish(bool snapshotRebuilt) {
    VoidLight::HarvestRespawn::copyScarceAreas(m_scarceAreas);

    m_settlementCenters.clear();
    if (WorldManager::Instance().isInitialized()) {
        WorldManager::Instance().copySettlements(m_settlementScratch);
        m_settlementCenters.reserve(m_settlementScratch.size());
        for (const VoidLight::SettlementRecord& settlement : m_settlementScratch) {
            ScarcitySettlementCenter published;
            published.id = settlement.id;
            published.center = Vector2D(
                (static_cast<float>(settlement.centerTileX) + 0.5f) * VoidLight::TILE_SIZE,
                (static_cast<float>(settlement.centerTileY) + 0.5f) * VoidLight::TILE_SIZE);
            m_settlementCenters.push_back(published);
        }
    } else {
        m_settlementScratch.clear();
    }

    if (snapshotRebuilt || m_scarcityClusters.empty()) {
        rebuildScarcityClusters();
    }
}

void AIManager::rebuildScarcityClusters() {
    m_scarcityClusters.clear();
    if (m_harvestableSnapshot.empty() || m_harvestableCellStarts.size() < 2) {
        return;
    }

    const HarvestableSnapshotView view = harvestableSnapshotView();
    const size_t cellCount = static_cast<size_t>(view.cols) * view.rows;
    m_scarcityClusters.reserve(cellCount);
    constexpr float RADIUS_SQ =
        VoidLight::HarvestCommit::SCARCITY_RADIUS * VoidLight::HarvestCommit::SCARCITY_RADIUS;
    for (size_t cell = 0; cell < cellCount; ++cell) {
        const uint32_t begin = m_harvestableCellStarts[cell];
        const uint32_t end = m_harvestableCellStarts[cell + 1];
        const uint32_t count = end - begin;
        if (count < VoidLight::HarvestCommit::SCARCITY_THRESHOLD) {
            continue;
        }
        Vector2D sum{};
        for (uint32_t i = begin; i < end; ++i) {
            sum += m_harvestableSnapshot[i].position;
        }
        const Vector2D centroid = sum / static_cast<float>(count);
        bool scarce = false;
        for (const auto& area : m_scarceAreas) {
            if (Vector2D::distanceSquared(centroid, area.center) <= RADIUS_SQ) {
                scarce = true;
                break;
            }
        }
        if (!scarce) {
            m_scarcityClusters.push_back(ScarcityCluster{centroid});
        }
    }
}

void AIManager::syncNeedForRole(size_t edmIndex, BehaviorType behaviorType, bool defaultConfig) {
    Behaviors::syncNeedForRole(edmIndex, behaviorType, defaultConfig);
}

void AIManager::commitQueuedBehaviorMessages() {
    VoidLight::AICommandBus::Instance().drainBehaviorMessages(m_pendingBehaviorMessages);
    if (m_pendingBehaviorMessages.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    size_t droppedCount = 0;
    std::sort(m_pendingBehaviorMessages.begin(), m_pendingBehaviorMessages.end(),
        [](const auto& lhs, const auto& rhs) {
            if (lhs.targetEdmIndex != rhs.targetEdmIndex) {
                return lhs.targetEdmIndex < rhs.targetEdmIndex;
            }
            return lhs.sequence < rhs.sequence;
        });

    size_t i = 0;
    while (i < m_pendingBehaviorMessages.size()) {
        const size_t edmIndex = m_pendingBehaviorMessages[i].targetEdmIndex;
        size_t runEnd = i + 1;
        while (runEnd < m_pendingBehaviorMessages.size() &&
            m_pendingBehaviorMessages[runEnd].targetEdmIndex == edmIndex) {
            ++runEnd;
        }

        if (edmIndex == SIZE_MAX || !edm.hasBehaviorData(edmIndex)) {
            i = runEnd;
            continue;
        }

        auto& data = edm.getBehaviorData(edmIndex);
        std::array<PendingBehaviorMessageCandidate,
            MAX_COMPACTED_BEHAVIOR_MESSAGES>
            candidates{};
        size_t candidateCount = 0;

        // Existing inbox entries are always older than commands drained this frame.
        for (uint8_t msgIdx = 0; msgIdx < data.pendingMessageCount; ++msgIdx) {
            upsertPendingBehaviorCandidate(
                candidates, candidateCount,
                {data.pendingMessages[msgIdx].messageId,
                    data.pendingMessages[msgIdx].param,
                    static_cast<uint64_t>(msgIdx)});
        }

        const uint64_t sequenceBias = static_cast<uint64_t>(data.pendingMessageCount);
        for (size_t runIdx = i; runIdx < runEnd; ++runIdx) {
            const auto& cmd = m_pendingBehaviorMessages[runIdx];
            if (!cmd.targetHandle.isValid()) {
                continue;
            }

            const size_t resolvedEdmIndex = edm.getIndex(cmd.targetHandle);
            if (resolvedEdmIndex == SIZE_MAX || resolvedEdmIndex != edmIndex) {
                continue;
            }

            upsertPendingBehaviorCandidate(
                candidates, candidateCount,
                {cmd.messageId, cmd.param, cmd.sequence + sequenceBias});
        }

        if (candidateCount == 0) {
            i = runEnd;
            continue;
        }

        sortPendingBehaviorCandidates(candidates, candidateCount);

        size_t firstKept = 0;
        if (candidateCount > MAX_PENDING_BEHAVIOR_MESSAGES) {
            droppedCount += candidateCount - MAX_PENDING_BEHAVIOR_MESSAGES;
            firstKept = candidateCount - MAX_PENDING_BEHAVIOR_MESSAGES;
        }

        data.pendingMessageCount = 0;
        for (size_t candidateIdx = firstKept; candidateIdx < candidateCount;
            ++candidateIdx) {
            data.pendingMessages[data.pendingMessageCount].messageId =
                candidates[candidateIdx].messageId;
            data.pendingMessages[data.pendingMessageCount].param =
                candidates[candidateIdx].param;
            data.pendingMessageCount++;
        }

        i = runEnd;
    }

    if (droppedCount > 0) {
        AI_WARN(std::format("Behavior message queue overflow: dropped {} messages", droppedCount));
    }
}

void AIManager::commitQueuedBehaviorTransitions() {
    VoidLight::AICommandBus::Instance().drainBehaviorTransitions(m_pendingBehaviorTransitions);
    if (m_pendingBehaviorTransitions.empty()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::unique_lock<std::shared_mutex> lock(m_entitiesMutex);

    // Coalesce to one transition per target for this commit pass.
    // Multiple worker threads can enqueue conflicting transitions for the same
    // entity in one frame. Resolve by latest logical enqueue sequence.
    m_selectedTransitions.clear();
    m_selectedTransitions.reserve(m_pendingBehaviorTransitions.size());
    m_selectedTransitionsByEdmIndex.clear();
    m_selectedTransitionsByEdmIndex.reserve(m_pendingBehaviorTransitions.size());

    for (const auto& cmd : m_pendingBehaviorTransitions) {
        if (!cmd.targetHandle.isValid()) {
            continue;
        }

        const size_t resolvedEdmIndex = edm.getIndex(cmd.targetHandle);
        if (resolvedEdmIndex == SIZE_MAX || resolvedEdmIndex != cmd.targetEdmIndex ||
            resolvedEdmIndex >= m_edmToStorageIndex.size()) {
            continue;
        }

        auto it = m_selectedTransitionsByEdmIndex.find(resolvedEdmIndex);
        if (it == m_selectedTransitionsByEdmIndex.end()) {
            m_selectedTransitionsByEdmIndex.emplace(resolvedEdmIndex, m_selectedTransitions.size());
            m_selectedTransitions.push_back(cmd);
            continue;
        }

        auto& existing = m_selectedTransitions[it->second];
        if (cmd.sequence > existing.sequence) {
            existing = cmd;
        }
    }

    std::sort(m_selectedTransitions.begin(), m_selectedTransitions.end(),
        [](const auto& a, const auto& b) {
            return a.targetEdmIndex < b.targetEdmIndex;
        });

    for (const auto& cmd : m_selectedTransitions) {
        if (!cmd.targetHandle.isValid()) {
            continue;
        }

        const size_t edmIndex = edm.getIndex(cmd.targetHandle);
        if (edmIndex == SIZE_MAX || edmIndex != cmd.targetEdmIndex ||
            edmIndex >= m_edmToStorageIndex.size()) {
            continue;
        }

        size_t storageIdx = m_edmToStorageIndex[edmIndex];
        if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
            continue;
        }

        const auto oldRef = edm.getBehaviorConfigRef(edmIndex);
        removeFromIndices(edmIndex, oldRef.type);

        edm.clearBehaviorData(edmIndex);
        edm.reassignBehaviorConfig(edmIndex, cmd.config);
        Behaviors::init(edmIndex, cmd.config);

        auto& charData = edm.getCharacterDataByIndex(edmIndex);
        charData.behaviorType = static_cast<uint8_t>(cmd.config.type);

        addToIndices(edmIndex, cmd.config.type);
    }
}

void AIManager::setGlobalPause(bool paused) {
    m_globallyPaused.store(paused, std::memory_order_release);
    AI_INFO((paused ? "AI processing paused" : "AI processing resumed"));
}

bool AIManager::isGloballyPaused() const {
    return m_globallyPaused.load(std::memory_order_acquire);
}

void AIManager::resetBehaviors() {
    AI_INFO("Resetting all AI behaviors");

    std::unique_lock<std::shared_mutex> entitiesLock(m_entitiesMutex);

    // Clear all data (behaviors are data in EDM, no cleanup needed)
    m_storage.handles.clear();
    m_storage.lastUpdateTimes.clear();
    m_storage.edmIndices.clear();
    m_storage.homeConfigs.clear();
    m_storage.homeDefaultConfig.clear();
    m_handleToIndex.clear();
    m_edmToStorageIndex.clear();
    m_guardEdmIndices.clear();
    for (auto& fv : m_factionEdmIndices) fv.clear();
    m_npcSpatialGrid.clear();
    m_spatialIndexBuffer.clear();
    m_spatialScanRank.clear();
    m_publishedNpcPositions.clear();
    m_publishedNpcValid.clear();
    clearCoarseVisitSources();
    resetFactionStances();

    // Reset counters
    m_totalBehaviorExecutions.store(0, std::memory_order_relaxed);
}

VOIDLIGHT_DEBUG_ONLY(
    void AIManager::enableThreading(bool enable) {
        m_useThreading.store(enable, std::memory_order_release);
  AI_INFO(std::format("Threading {}", enable ? "enabled" : "disabled"));
    })

size_t AIManager::getBehaviorCount() const {
    // m_behaviorTypeMap is immutable after init() — no lock needed
    return m_behaviorTypeMap.size();
}

size_t AIManager::getBehaviorUpdateCount() const {
    return m_totalBehaviorExecutions.load(std::memory_order_relaxed);
}

size_t AIManager::getTotalAssignmentCount() const {
    return m_totalAssignmentCount.load(std::memory_order_relaxed);
}

void AIManager::processBatch(
    const std::vector<size_t>& activeIndices,
    size_t start, size_t end, float deltaTime,
    float worldWidth, float worldHeight,
    EntityHandle playerHandle,
    const Vector2D& playerPos,
    const Vector2D& playerVel, bool playerValid,
    float gameTime,
    EnvironmentSnapshot envSnapshot,
    const HarvestableSnapshotView& harvestables,
    std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas,
    std::span<const ScarcitySettlementCenter> settlementCenters,
    std::span<const ScarcityCluster> scarcityClusters,
    WeatherType publishedWeather,
    std::span<const Vector2D> shelterWalkables,
    Season publishedSeason,
    uint64_t frameCounter,
    std::vector<EventManager::DeferredEvent>& outEvents,
    std::vector<uint32_t>& outKnockbackClears,
    std::vector<VoidLight::AICommandBus::BehaviorMessageCommand>& outMessages) {
    // Process batch of Active tier entities using EDM indices directly.
    // Emotional decay and behavior dispatch are fused into a single pass so Debug
    // builds touch each entity's hot data once per frame.
    size_t batchExecutions = 0;
    auto& edm = EntityDataManager::Instance();
    auto& knockbackSidecar = edm.knockbackSidecar();
    // Workers mutate only their own need entry via get(); entries are created on
    // the main thread (role assignment / Forage init), never inside the batch.
    auto& needSidecar = edm.npcNeedSidecar();

    // No lock needed: m_edmToStorageIndex is read-only during batch window
    // - Behavior assignments happen synchronously via assignBehavior() before
    // batch processing
    // - Entity removals only mark inactive (don't modify vector structure)

    auto updateMovementScalar = [&](TransformData& transform,
                                    const EntityHotData& edmHotData) {
        Vector2D pos = transform.position + (transform.velocity * deltaTime);

        float halfW = edmHotData.halfWidth;
        float halfH = edmHotData.halfHeight;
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
        Vector2D clamped(std::clamp(pos.getX(), minX, maxX),
            std::clamp(pos.getY(), minY, maxY));
        transform.position = clamped;

        if (clamped.getX() != pos.getX()) {
            transform.velocity.setX(0.0f);
        }
        if (clamped.getY() != pos.getY()) {
            transform.velocity.setY(0.0f);
        }
    };

    std::array<TransformData*, 4> batchTransforms{};
    std::array<const EntityHotData*, 4> batchHotData{};
    size_t batchCount = 0;

    auto flushMovementBatch = [&]() {
        if (batchCount == 0) {
            return;
        }
        if (batchCount < 4) {
            for (size_t lane = 0; lane < batchCount; ++lane) {
                updateMovementScalar(*batchTransforms[lane], *batchHotData[lane]);
            }
            batchCount = 0;
            return;
        }

        TransformData* t0 = batchTransforms[0];
        TransformData* t1 = batchTransforms[1];
        TransformData* t2 = batchTransforms[2];
        TransformData* t3 = batchTransforms[3];
        const EntityHotData* h0 = batchHotData[0];
        const EntityHotData* h1 = batchHotData[1];
        const EntityHotData* h2 = batchHotData[2];
        const EntityHotData* h3 = batchHotData[3];

        const Float4 halfWv = set(h0->halfWidth, h1->halfWidth, h2->halfWidth,
            h3->halfWidth);
        const Float4 halfHv = set(h0->halfHeight, h1->halfHeight, h2->halfHeight,
            h3->halfHeight);
        const Float4 minXv = halfWv;
        const Float4 maxXv = sub(broadcast(worldWidth), halfWv);
        const Float4 minYv = halfHv;
        const Float4 maxYv = sub(broadcast(worldHeight), halfHv);
        if (movemask(cmplt(maxXv, minXv)) != 0 ||
            movemask(cmplt(maxYv, minYv)) != 0) {
            for (size_t lane = 0; lane < 4; ++lane) {
                updateMovementScalar(*batchTransforms[lane], *batchHotData[lane]);
            }
            batchCount = 0;
            return;
        }

        const Float4 deltaTimeVec = broadcast(deltaTime);
        Float4 posXv = set(t0->position.getX(), t1->position.getX(),
            t2->position.getX(), t3->position.getX());
        Float4 posYv = set(t0->position.getY(), t1->position.getY(),
            t2->position.getY(), t3->position.getY());
        const Float4 velXv = set(t0->velocity.getX(), t1->velocity.getX(),
            t2->velocity.getX(), t3->velocity.getX());
        const Float4 velYv = set(t0->velocity.getY(), t1->velocity.getY(),
            t2->velocity.getY(), t3->velocity.getY());

        posXv = madd(velXv, deltaTimeVec, posXv);
        posYv = madd(velYv, deltaTimeVec, posYv);

        const Float4 clampedXv = clamp(posXv, minXv, maxXv);
        const Float4 clampedYv = clamp(posYv, minYv, maxYv);

        const Float4 xDiff =
            bitwise_or(cmplt(clampedXv, posXv), cmplt(posXv, clampedXv));
        const Float4 yDiff =
            bitwise_or(cmplt(clampedYv, posYv), cmplt(posYv, clampedYv));
        const int clampXMask = movemask(xDiff);
        const int clampYMask = movemask(yDiff);

        t0->position.setX(extract_lane<0>(clampedXv));
        t0->position.setY(extract_lane<0>(clampedYv));
        t1->position.setX(extract_lane<1>(clampedXv));
        t1->position.setY(extract_lane<1>(clampedYv));
        t2->position.setX(extract_lane<2>(clampedXv));
        t2->position.setY(extract_lane<2>(clampedYv));
        t3->position.setX(extract_lane<3>(clampedXv));
        t3->position.setY(extract_lane<3>(clampedYv));

        if (clampXMask & 0x1) {
            t0->velocity.setX(0.0f);
        }
        if (clampYMask & 0x1) {
            t0->velocity.setY(0.0f);
        }
        if (clampXMask & 0x2) {
            t1->velocity.setX(0.0f);
        }
        if (clampYMask & 0x2) {
            t1->velocity.setY(0.0f);
        }
        if (clampXMask & 0x4) {
            t2->velocity.setX(0.0f);
        }
        if (clampYMask & 0x4) {
            t2->velocity.setY(0.0f);
        }
        if (clampXMask & 0x8) {
            t3->velocity.setX(0.0f);
        }
        if (clampYMask & 0x8) {
            t3->velocity.setY(0.0f);
        }

        batchCount = 0;
    };

    // Unified single pass: emotional decay + behavior dispatch + SIMD movement
    // accumulation fused into one traversal of activeIndices[start, end). Each
    // entity's hot data is touched exactly once per frame.
    for (size_t i = start; i < end && i < activeIndices.size(); ++i) {
        size_t edmIdx = activeIndices[i];

        edm.updateEmotionalDecay(edmIdx, deltaTime);

        // Get storage index from reverse mapping - O(1) lookup, no atomic overhead
        if (edmIdx >= m_edmToStorageIndex.size()) {
            continue; // No behavior registered for this entity (e.g., Player)
        }
        size_t storageIdx = m_edmToStorageIndex[edmIdx];
        if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
            continue; // No behavior assigned for this entity
        }

        if (!edm.hasBehaviorData(edmIdx)) {
            continue;
        }
        const auto ref = edm.getBehaviorConfigRef(edmIdx);
        if (ref.type == BehaviorType::None || ref.type == BehaviorType::COUNT) {
            continue;
        }

        if ((edmIdx % Behaviors::SELECTOR_STAGGER_MOD) ==
            (frameCounter % Behaviors::SELECTOR_STAGGER_MOD)) {
            Behaviors::applyFearContagion(edmIdx,
                deltaTime * static_cast<float>(Behaviors::SELECTOR_STAGGER_MOD));
        }

        if (auto* need = needSidecar.get(static_cast<uint32_t>(edmIdx))) {
            Behaviors::tickNeed(*need, deltaTime);
        }

        auto& edmHotData = edm.getHotDataByIndex(edmIdx);
        auto& transform = edmHotData.transform;
        auto& behaviorData = edm.getBehaviorData(edmIdx);
        PathData* pathData = &edm.getPathData(edmIdx);

        assert(edm.hasMemoryData(edmIdx) &&
            "Behavior-executed entities must have initialized memory data");
        auto& memoryData = edm.getMemoryData(edmIdx);

        const CharacterData& characterData = edm.getCharacterDataByIndex(edmIdx);

        // Store previous position for interpolation
        transform.previousPosition = transform.position;

        const bool factionInRange = characterData.faction < MAX_FACTIONS;
        const auto& stanceRow = factionInRange ? m_factionStances[characterData.faction] : kNeutralFactionStanceRow;
        const bool hasHostileInRow = factionInRange && m_factionHasHostile[characterData.faction];
        const bool hostileTowardPlayer = this->hostileTowardPlayer(edmIdx);

        BehaviorContext ctx(
            transform, edmHotData, m_storage.handles[storageIdx].getId(), edmIdx,
            deltaTime, playerHandle, playerPos, playerVel, playerValid,
            behaviorData, pathData, memoryData, characterData,
            0.0f, 0.0f, worldWidth, worldHeight, true, gameTime,
            stanceRow, hostileTowardPlayer, hasHostileInRow,
            knockbackSidecar, needSidecar, envSnapshot, harvestables,
            scarceAreas, settlementCenters, scarcityClusters, publishedWeather,
            shelterWalkables, publishedSeason);

        Behaviors::tickSelectorCooldown(memoryData, deltaTime);
        if ((edmIdx % Behaviors::SELECTOR_STAGGER_MOD) ==
            (frameCounter % Behaviors::SELECTOR_STAGGER_MOD)) {
            (void)Behaviors::selectBehaviorIfNeeded(ctx);
        }

        switch (ref.type) {
            case BehaviorType::Idle:
                Behaviors::executeIdle(ctx, edm.getIdleConfig(ref.index), edm.getIdleState(ref.index));
                break;
            case BehaviorType::Wander:
                Behaviors::executeWander(ctx, edm.getWanderConfig(ref.index), edm.getWanderState(ref.index));
                break;
            case BehaviorType::Chase:
                Behaviors::executeChase(ctx, edm.getChaseConfig(ref.index), edm.getChaseState(ref.index));
                break;
            case BehaviorType::Patrol:
                Behaviors::executePatrol(ctx, edm.getPatrolConfig(ref.index), edm.getPatrolState(ref.index));
                break;
            case BehaviorType::Guard:
                Behaviors::executeGuard(ctx, edm.getGuardConfig(ref.index), edm.getGuardState(ref.index));
                break;
            case BehaviorType::Attack: {
                auto attackConfig = edm.getAttackConfig(ref.index);
                attackConfig.attackDamage = characterData.attackDamage;
                attackConfig.attackRange = characterData.attackRange;
                attackConfig.attackMode =
                    (characterData.combatStyle == CharacterData::CombatStyle::Ranged)
                    ? 1
                    : 0;
                if (characterData.projectileSpeed > 0.0f) {
                    attackConfig.projectileSpeed = characterData.projectileSpeed;
                }
                Behaviors::executeAttack(ctx, attackConfig, edm.getAttackState(ref.index));
                break;
            }
            case BehaviorType::Flee:
                Behaviors::executeFlee(ctx, edm.getFleeConfig(ref.index), edm.getFleeState(ref.index));
                break;
            case BehaviorType::Follow:
                Behaviors::executeFollow(ctx, edm.getFollowConfig(ref.index), edm.getFollowState(ref.index));
                break;
            case BehaviorType::Forage:
                Behaviors::executeForage(ctx, edm.getForageConfig(ref.index), edm.getForageState(ref.index));
                break;
            default:
                break;
        }

        // Frame 1 (first tick after the hit): REPLACE behavior velocity with the
        // impulse scaled by KICK_MULTIPLIER so chase/attack velocity can't swallow
        // the shove — a pure `+=` at the base 30 px/s impulse reads as "no knockback"
        // against ~100 px/s chase. Frames 2..N: ADD the decayed impulse on top of
        // the behavior-produced velocity so the NPC resumes chasing immediately and
        // the tail stays invisible — a pure `=` drained velocity to ~0 over 8 frames
        // and read as a slow slide.
        //
        // Gated by a single sparse-array load — entities without knockback pay nothing.
        // Expiry is deferred to the main thread via outKnockbackClears: SparseSidecar::remove()
        // performs swap-pop on shared vectors and patches the displaced entity's m_sparse slot,
        // so it is not race-safe across worker threads.
        if (auto* kb = ctx.knockback.get(static_cast<uint32_t>(edmIdx))) {
            constexpr float KICK_MULTIPLIER = 6.0f;
            // Cap frame-1 velocity so a fast projectile, a low-mass NPC, or an
            // accumulated restrike can't shove the target across the screen. The
            // impulse direction is preserved; only the magnitude is clamped.
            constexpr float MAX_KICK_SPEED = 250.0f;
            constexpr float MAX_KICK_SPEED_SQ = MAX_KICK_SPEED * MAX_KICK_SPEED;
            if (kb->justApplied) {
                kb->justApplied = false;
                float kickX = kb->impulseX * KICK_MULTIPLIER;
                float kickY = kb->impulseY * KICK_MULTIPLIER;
                const float magSq = kickX * kickX + kickY * kickY;
                if (magSq > MAX_KICK_SPEED_SQ) {
                    const float scale = MAX_KICK_SPEED / std::sqrt(magSq);
                    kickX *= scale;
                    kickY *= scale;
                    // Float rounding on `x * (cap/x)` can leave |kick*| a few ULPs above
                    // the cap (e.g. 250.000015). Clamp components defensively so the
                    // post-clamp magnitude is bounded by MAX_KICK_SPEED on either axis.
                    kickX = std::clamp(kickX, -MAX_KICK_SPEED, MAX_KICK_SPEED);
                    kickY = std::clamp(kickY, -MAX_KICK_SPEED, MAX_KICK_SPEED);
                }
                transform.velocity.setX(kickX);
                transform.velocity.setY(kickY);
            } else {
                transform.velocity.setX(transform.velocity.getX() + kb->impulseX);
                transform.velocity.setY(transform.velocity.getY() + kb->impulseY);
            }
            kb->impulseX *= Knockback::DECAY;
            kb->impulseY *= Knockback::DECAY;
            if (--kb->framesRemaining == 0) {
                outKnockbackClears.push_back(static_cast<uint32_t>(edmIdx));
            }
        }

        batchTransforms[batchCount] = &transform;
        batchHotData[batchCount] = &edmHotData;
        ++batchCount;
        if (batchCount == 4) {
            flushMovementBatch();
        }

        ++batchExecutions;
    }

    flushMovementBatch();

    if (batchExecutions > 0) {
        m_totalBehaviorExecutions.fetch_add(batchExecutions,
            std::memory_order_relaxed);
    }

    // Collect deferred events from this batch's thread-local buffers into caller's vector
    Behaviors::collectDeferredDamageEvents(outEvents);
    Behaviors::collectDeferredBehaviorMessages(outMessages);
}

int AIManager::getEntityPriority(EntityHandle handle) const {
    if (!handle.isValid())
        return DEFAULT_PRIORITY;

    // Read priority from EDM CharacterData (single source of truth)
    auto& edm = EntityDataManager::Instance();
    size_t edmIndex = edm.getIndex(handle);
    if (edmIndex != SIZE_MAX) {
        const auto& charData = edm.getCharacterDataByIndex(edmIndex);
        return charData.priority;
    }
    return DEFAULT_PRIORITY;
}

float AIManager::getUpdateRangeMultiplier(int priority) const {
    // Higher priority = larger update range multiplier
    return 1.0f + (std::max(0, std::min(9, priority)) * 0.1f);
}

void AIManager::registerEntity(EntityHandle handle,
    const std::string& behaviorName) {
    // Assign behavior directly - no queue delay
    assignBehavior(handle, behaviorName);
}

AIManager::~AIManager() {
    if (!m_isShutdown) {
        clean();
    }
}
