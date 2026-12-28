/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE BackgroundSimulationManagerTests
#include <boost/test/unit_test.hpp>

#include "ai/BehaviorExecutors.hpp"
#include "ai/SeasonHerd.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "managers/AIManager.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/Season.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/HarvestCommit.hpp"
#include "world/NpcSpawn.hpp"
#include "entities/Entity.hpp" // For AnimationConfig
#include "entities/EntityHandle.hpp"
#include "entities/Player.hpp"
#include "events/EntityEvents.hpp"
#include "utils/Vector2D.hpp"
#include <memory>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

// Test tolerance for floating-point comparisons
constexpr float EPSILON = 0.001f;

// Helper to check if two floats are approximately equal
bool approxEqual(float a, float b, float epsilon = EPSILON) {
    return std::abs(a - b) < epsilon;
}

// Plant a behavior without AIManager. init() fills the pool slot reassign just pushed.
size_t plantBehavior(EntityDataManager& edm, EntityHandle handle,
    const VoidLight::BehaviorConfigData& config) {
    const size_t index = edm.getIndex(handle);
    BOOST_REQUIRE(index != SIZE_MAX);
    edm.reassignBehaviorConfig(index, config);
    Behaviors::init(index, config);
    return index;
}

void stampPatrolRoute(EntityDataManager& edm, size_t index,
    const std::array<Vector2D, 4>& targets, uint32_t currentIndex, float timer) {
    const BehaviorConfigRef ref = edm.getBehaviorConfigRef(index);
    BOOST_REQUIRE(ref.type == BehaviorType::Patrol);
    VoidLight::PatrolStateData& patrol = edm.getPatrolState(ref.index);
    for (size_t i = 0; i < targets.size(); ++i) {
        patrol.patrolTargets[i] = targets[i];
    }
    patrol.currentPatrolIndex = currentIndex;
    patrol.currentPatrolTarget = targets[currentIndex % 4];
    patrol.patrolMoveTimer = timer;
}

void initEncounterManagers() {
    BOOST_REQUIRE(GameTimeManager::Instance().init());
    BOOST_REQUIRE(EventManager::Instance().init());
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());
}

void cleanEncounterManagers() {
    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
    EventManager::Instance().clean();
}

void pinFightMemory(EntityDataManager& edm, size_t index) {
    auto& memory = edm.getMemoryData(index);
    memory.personality.bravery = 0.9f;
    memory.personality.aggression = 0.9f;
    memory.personality.composure = 0.5f;
    memory.personality.loyalty = 0.5f;
    memory.emotions.fear = 0.0f;
    memory.emotions.aggression = 0.9f;
}

void pinMoveSpeed(EntityDataManager& edm, size_t index, float speed) {
    edm.getCharacterDataByIndex(index).moveSpeed = speed;
    if (edm.hasBehaviorData(index)) {
        edm.getBehaviorData(index).moveSpeed = speed;
    }
}

void forceFarTiers(BackgroundSimulationManager& bgsm) {
    bgsm.setActiveRadius(500.0f);
    bgsm.setBackgroundRadius(1000.0f);
    bgsm.setUpdateRate(10.0f);
    bgsm.invalidateTiers();
    bgsm.update(Vector2D(0.0f, 0.0f), 0.0f);
}

void runFarSecond(BackgroundSimulationManager& bgsm) {
    bgsm.update(Vector2D(0.0f, 0.0f), 1.0f);
}

// ============================================================================
// Test Fixture
// ============================================================================

struct BackgroundSimThreadFixture {
    BackgroundSimThreadFixture() {
        if (!VoidLight::ThreadSystem::Instance().init()) {
            throw std::runtime_error("ThreadSystem::init() failed");
        }
    }

    ~BackgroundSimThreadFixture() {
        VoidLight::ThreadSystem::Instance().clean();
    }
};

BOOST_GLOBAL_FIXTURE(BackgroundSimThreadFixture);

class BackgroundSimManagerTestFixture {
public:
    BackgroundSimManagerTestFixture() {
        BOOST_REQUIRE(VoidLight::ThreadSystem::Exists());
        VoidLight::WorkerBudgetManager::Instance().prepareForStateTransition();

        // Initialize EntityDataManager first (dependency)
        edm = &EntityDataManager::Instance();
        BOOST_REQUIRE(edm->init());

        // Then initialize BackgroundSimulationManager
        bgsm = &BackgroundSimulationManager::Instance();
        BOOST_REQUIRE(bgsm->init());
    }

    ~BackgroundSimManagerTestFixture() {
        bgsm->clean();
        edm->clean();
        VoidLight::WorkerBudgetManager::Instance().prepareForStateTransition();
    }

protected:
    void primeBackgroundThreadingDecision(size_t workloadSize) {
        auto& budgetMgr = VoidLight::WorkerBudgetManager::Instance();
        budgetMgr.prepareForStateTransition();
        for (int sample = 0; sample < 10; ++sample) {
            budgetMgr.reportExecution(
                VoidLight::SystemType::BackgroundSim, workloadSize, false, 1, 5.0);
        }
        BOOST_REQUIRE(
            budgetMgr.shouldUseThreading(
                         VoidLight::SystemType::BackgroundSim, workloadSize)
                .shouldThread);
    }

    EntityDataManager* edm;
    BackgroundSimulationManager* bgsm;
};

// ============================================================================
// SINGLETON PATTERN TESTS
// ============================================================================

BOOST_AUTO_TEST_SUITE(SingletonTests)

BOOST_AUTO_TEST_CASE(TestSingletonPattern) {
    BackgroundSimulationManager* instance1 = &BackgroundSimulationManager::Instance();
    BackgroundSimulationManager* instance2 = &BackgroundSimulationManager::Instance();

    BOOST_CHECK(instance1 == instance2);
    BOOST_CHECK(instance1 != nullptr);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// LIFECYCLE TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(LifecycleTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestInitialization) {
    BOOST_CHECK(bgsm->isInitialized());
    BOOST_CHECK(!bgsm->isShutdown());
}

BOOST_AUTO_TEST_CASE(TestDoubleInitialization) {
    // Second init should return true (already initialized)
    bool result = bgsm->init();
    BOOST_CHECK(result);
    BOOST_CHECK(bgsm->isInitialized());
}

BOOST_AUTO_TEST_CASE(TestCleanAndReinit) {
    bgsm->clean();
    BOOST_CHECK(!bgsm->isInitialized());

    bool result = bgsm->init();
    BOOST_CHECK(result);
    BOOST_CHECK(bgsm->isInitialized());
}

BOOST_AUTO_TEST_CASE(TestPrepareForStateTransition) {
    // Set some state
    bgsm->setReferencePoint(Vector2D(1000.0f, 1000.0f));
    bgsm->invalidateTiers();

    // Prepare for transition
    bgsm->prepareForStateTransition();

    // Manager should still be initialized
    BOOST_CHECK(bgsm->isInitialized());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// PAUSE/RESUME TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(PauseResumeTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestInitiallyNotPaused) {
    BOOST_CHECK(!bgsm->isGloballyPaused());
}

BOOST_AUTO_TEST_CASE(TestSetGlobalPause) {
    bgsm->setGlobalPause(true);
    BOOST_CHECK(bgsm->isGloballyPaused());

    bgsm->setGlobalPause(false);
    BOOST_CHECK(!bgsm->isGloballyPaused());
}

BOOST_AUTO_TEST_CASE(TestNoUpdateWhenPaused) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create a background entity
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");

    // Update tiers to put it in background
    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->updateTiers();

    // Reset stats and capture baseline BEFORE pausing
    bgsm->resetPerfStats();
    uint64_t initialUpdates = bgsm->getPerfStats().totalUpdates;

    // Pause
    bgsm->setGlobalPause(true);

    // Call update multiple times - should do nothing while paused
    for (int i = 0; i < 10; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.2f); // 200ms each, total 2000ms
    }

    // Updates should not have incremented while paused
    BOOST_CHECK_EQUAL(bgsm->getPerfStats().totalUpdates, initialUpdates);

    // Clean up
    edm->destroyEntity(handle);
    edm->processDestructionQueue();
    bgsm->setGlobalPause(false);
}

BOOST_AUTO_TEST_CASE(TestResumeAfterPause) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");
    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    bgsm->resetPerfStats();

    bgsm->setGlobalPause(true);
    BOOST_CHECK(bgsm->isGloballyPaused());

    bgsm->setGlobalPause(false);
    BOOST_CHECK(!bgsm->isGloballyPaused());

    bgsm->update(Vector2D(0.0f, 0.0f), 0.2f);
    BOOST_CHECK_GT(bgsm->getPerfStats().totalUpdates, 0U);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// REFERENCE POINT TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ReferencePointTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestSetReferencePoint) {
    Vector2D pos(500.0f, 600.0f);
    bgsm->setReferencePoint(pos);

    Vector2D retrieved = bgsm->getReferencePoint();
    BOOST_CHECK(approxEqual(retrieved.getX(), pos.getX()));
    BOOST_CHECK(approxEqual(retrieved.getY(), pos.getY()));
}

BOOST_AUTO_TEST_CASE(TestReferencePointViaUpdate) {
    Vector2D pos(1000.0f, 2000.0f);

    // Force tier update by invalidating
    bgsm->invalidateTiers();
    bgsm->update(pos, 0.016f);

    Vector2D retrieved = bgsm->getReferencePoint();
    BOOST_CHECK(approxEqual(retrieved.getX(), pos.getX()));
    BOOST_CHECK(approxEqual(retrieved.getY(), pos.getY()));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// TIER MANAGEMENT TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(TierManagementTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestUpdateTiers) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create entities at different distances
    EntityHandle near = edm->createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Guard"); // Active (<500)
    EntityHandle far = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard"); // Background (500-1000)

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->updateTiers();

    // Check tiers were assigned
    const auto& nearHot = edm->getHotData(near);
    const auto& farHot = edm->getHotData(far);

    BOOST_CHECK_EQUAL(static_cast<int>(nearHot.tier), static_cast<int>(SimulationTier::Active));
    BOOST_CHECK_EQUAL(static_cast<int>(farHot.tier), static_cast<int>(SimulationTier::Background));

    // Clean up
    edm->destroyEntity(near);
    edm->destroyEntity(far);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestInvalidateTiers) {
    bgsm->invalidateTiers();
    BOOST_CHECK(bgsm->hasWork());
}

BOOST_AUTO_TEST_CASE(TestHasWorkWithNoEntities) {
    // With no entities and fresh state, should still have work (tier check)
    bgsm->invalidateTiers();
    BOOST_CHECK(bgsm->hasWork());

    // After update with no entities, there should be no remaining background work.
    bgsm->update(Vector2D(0.0f, 0.0f), 0.016f);
    BOOST_CHECK(!bgsm->hasWork());
}

BOOST_AUTO_TEST_CASE(TestHasWorkWithBackgroundEntities) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create entity in background range (500-1000)
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers(); // Force tier recalc
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    BOOST_CHECK(edm->isValidHandle(handle));
    BOOST_CHECK(bgsm->hasWork());

    // Clean up
    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHasWorkWithFarTrackedEntities) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);

    EntityHandle anonymous = edm->createNPCWithRaceClass(Vector2D(1500.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(anonymous.isValid());
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_CHECK(!bgsm->hasWork());

    EntityHandle tracked = VoidLight::spawnNpc(Vector2D(1600.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(tracked.isValid());
    BOOST_REQUIRE(edm->isTrackedActor(edm->getIndex(tracked)));
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_CHECK(bgsm->hasWork());

    edm->destroyEntity(anonymous);
    edm->destroyEntity(tracked);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// CONFIGURATION TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ConfigurationTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestSetActiveRadius) {
    bgsm->setActiveRadius(2000.0f);
    BOOST_CHECK(approxEqual(bgsm->getActiveRadius(), 2000.0f));
}

BOOST_AUTO_TEST_CASE(TestSetBackgroundRadius) {
    bgsm->setBackgroundRadius(8000.0f);
    BOOST_CHECK(approxEqual(bgsm->getBackgroundRadius(), 8000.0f));
}

BOOST_AUTO_TEST_CASE(TestSetUpdateRate) {
    bgsm->setUpdateRate(30.0f);
    BOOST_CHECK(approxEqual(bgsm->getUpdateRate(), 30.0f));

    bgsm->setUpdateRate(10.0f);
    BOOST_CHECK(approxEqual(bgsm->getUpdateRate(), 10.0f));
}

BOOST_AUTO_TEST_CASE(TestConfigureForScreenSize) {
    // Test with 1920x1080
    bgsm->configureForScreenSize(1920, 1080);

    // Half-diagonal = sqrt((960)^2 + (540)^2) = sqrt(921600 + 291600) = sqrt(1213200) ≈ 1101
    // Active should be ~1.5x = ~1652
    // Background should be ~2x = ~2202
    float activeRadius = bgsm->getActiveRadius();
    float bgRadius = bgsm->getBackgroundRadius();

    BOOST_CHECK(activeRadius > 1500.0f && activeRadius < 1800.0f);
    BOOST_CHECK(bgRadius > 2000.0f && bgRadius < 2400.0f);
    BOOST_CHECK(bgRadius > activeRadius);
}

BOOST_AUTO_TEST_CASE(TestConfigureForDifferentScreenSizes) {
    // Smaller screen
    bgsm->configureForScreenSize(1280, 720);
    float smallActive = bgsm->getActiveRadius();
    float smallBg = bgsm->getBackgroundRadius();

    // Larger screen
    bgsm->configureForScreenSize(2560, 1440);
    float largeActive = bgsm->getActiveRadius();
    float largeBg = bgsm->getBackgroundRadius();

    // Larger screen should have larger radii
    BOOST_CHECK(largeActive > smallActive);
    BOOST_CHECK(largeBg > smallBg);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// UPDATE TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(UpdateTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestBasicUpdate) {
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.016f);
    BOOST_CHECK(!bgsm->hasWork());
}

BOOST_AUTO_TEST_CASE(TestUpdateWithBackgroundEntities) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create entities in background tier (500-1000)
    std::vector<EntityHandle> handles;
    for (int i = 0; i < 10; ++i) {
        handles.push_back(edm->createNPCWithRaceClass(Vector2D(600.0f + i * 30.0f, 0.0f), "Human", "Guard"));
    }

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    bgsm->resetPerfStats();

    // Verify entities are in background tier
    BOOST_CHECK(!edm->getBackgroundIndices().empty());

    for (int i = 0; i < 5; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f); // 100ms per update
    }

    BOOST_CHECK_GT(bgsm->getPerfStats().totalUpdates, 0U);
    for (const auto& handle : handles) {
        BOOST_CHECK(edm->isValidHandle(handle));
    }

    // Clean up
    for (const auto& handle : handles) {
        edm->destroyEntity(handle);
    }
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestTierUpdateInterval) {
    // Create entity
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Guard");

    // Force tier to be dirty
    bgsm->invalidateTiers();

    // First update should process tier update
    bgsm->update(Vector2D(0.0f, 0.0f), 0.016f);

    // Entity is within the default active radius, so tier recalculation should
    // clear dirty state without leaving background work pending.
    BOOST_CHECK(!bgsm->hasWork());

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestAccumulatorPattern) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000, Hibernated: >1000

    // Create entity in background tier range (between 500 and 1000)
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers(); // Force tier update within update()
    bgsm->setUpdateRate(10.0f); // 10Hz = 100ms interval

    // First update to trigger tier recalc and set hasNonActiveEntities flag
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    bgsm->resetPerfStats(); // Reset after tier update

    // Small updates shouldn't trigger processing
    for (int i = 0; i < 5; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.01f); // 10ms each = 50ms total
    }

    // Larger update should trigger processing (150ms total = triggers at least once)
    bgsm->update(Vector2D(0.0f, 0.0f), 0.15f);

    const auto& stats = bgsm->getPerfStats();
    BOOST_CHECK(stats.totalUpdates > 0);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestWaitForAsyncCompletion) {
    const auto before = bgsm->getPerfStats().totalUpdates;
    bgsm->waitForAsyncCompletion();
    BOOST_CHECK_EQUAL(bgsm->getPerfStats().totalUpdates, before);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// PERF STATS TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(PerfStatsTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestGetPerfStats) {
    const auto& stats = bgsm->getPerfStats();
    // Initial stats should be zeroed
    BOOST_CHECK(stats.lastUpdateMs >= 0.0);
    BOOST_CHECK(stats.avgUpdateMs >= 0.0);
}

BOOST_AUTO_TEST_CASE(TestResetPerfStats) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create entity in background tier and process
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");
    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->updateTiers();

    // Accumulate updates (100ms per update to trigger processing at 10Hz)
    for (int i = 0; i < 20; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    // Reset stats
    bgsm->resetPerfStats();

    const auto& stats = bgsm->getPerfStats();
    BOOST_CHECK_EQUAL(stats.totalUpdates, 0);
    BOOST_CHECK(approxEqual(static_cast<float>(stats.lastUpdateMs), 0.0f));

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestPerfStatsUpdateAfterProcessing) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create multiple background entities in background tier range (500-1000)
    std::vector<EntityHandle> handles;
    for (int i = 0; i < 50; ++i) {
        // Place in a ring at distance ~750 from origin (background tier)
        float angle = (i / 50.0f) * 6.28f;
        float dist = 750.0f;
        handles.push_back(edm->createNPCWithRaceClass(Vector2D(dist * std::cos(angle), dist * std::sin(angle)), "Human", "Guard"));
    }

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers(); // Force tier update within update()

    // First update to trigger tier recalc and set hasNonActiveEntities flag
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    bgsm->resetPerfStats(); // Reset after tier update

    // Process enough to trigger update (200ms at 10Hz = 2 updates)
    bgsm->update(Vector2D(0.0f, 0.0f), 0.2f);

    const auto& stats = bgsm->getPerfStats();
    // Stats should be updated - check any activity
    BOOST_CHECK(stats.totalUpdates > 0);

    // Clean up
    for (const auto& handle : handles) {
        edm->destroyEntity(handle);
    }
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// NPC SIMULATION TESTS (Background tier processing)
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(NPCSimulationTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestBackgroundNPCVelocityDecay) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create NPC in background tier range (distance 750)
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makeWander());

    // Set initial velocity
    auto& transform = edm->getTransform(handle);
    transform.velocity = Vector2D(100.0f, 100.0f);

    // Update tiers to put in background
    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers();

    // First update to trigger tier recalc and set hasNonActiveEntities flag
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    // Verify in background tier
    const auto& hot = edm->getHotData(handle);
    BOOST_CHECK_EQUAL(static_cast<int>(hot.tier), static_cast<int>(SimulationTier::Background));

    // Process background simulation - need enough time to trigger updates
    // 20 updates of 100ms each = 2000ms = 20 updates at 10Hz
    for (int i = 0; i < 20; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    // Velocity should have decayed
    const auto& newTransform = edm->getTransform(handle);
    float velMag = std::sqrt(newTransform.velocity.getX() * newTransform.velocity.getX() +
        newTransform.velocity.getY() * newTransform.velocity.getY());
    // Velocity should be less than initial (was ~141.4)
    BOOST_CHECK(velMag < 141.0f);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestBackgroundNPCPositionUpdate) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create NPC in background tier range (distance 750)
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makeWander());

    auto& transform = edm->getTransform(handle);
    float initialX = transform.position.getX();
    transform.velocity = Vector2D(100.0f, 0.0f);

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers();

    // First update to trigger tier recalc and set hasNonActiveEntities flag
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    // Process - need enough time to trigger updates (100ms per update at 10Hz)
    for (int i = 0; i < 20; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    // Position should have changed
    const auto& newTransform = edm->getTransform(handle);
    BOOST_CHECK(newTransform.position.getX() != initialX);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// INTEGRATION TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(IntegrationTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestFullWorkflow) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000, Hibernated: >1000
    bgsm->setUpdateRate(10.0f);

    // Create mixed entities at appropriate distances
    EntityHandle player = edm->registerPlayer(1, Vector2D(0.0f, 0.0f));
    EntityHandle nearNpc = edm->createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Guard"); // Active (<500)
    EntityHandle farNpc = edm->createNPCWithRaceClass(Vector2D(750.0f, 0.0f), "Human", "Guard"); // Background (500-1000)
    EntityHandle veryFarNpc = edm->createNPCWithRaceClass(Vector2D(1500.0f, 0.0f), "Human", "Guard"); // Hibernated (>1000)

    // Force initial tier assignment
    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers();

    // First update to trigger tier recalc
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    // Check tiers after initial assignment
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(nearNpc).tier), static_cast<int>(SimulationTier::Active));
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(farNpc).tier), static_cast<int>(SimulationTier::Background));
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(veryFarNpc).tier), static_cast<int>(SimulationTier::Hibernated));

    // Simulate game loop (200 frames at 16ms = 3.2s)
    for (int frame = 0; frame < 200; ++frame) {
        bgsm->update(edm->getTransform(player).position, 0.016f);
    }

    // Verify tiers remain correct
    const auto& nearHot = edm->getHotData(nearNpc);
    const auto& farHot = edm->getHotData(farNpc);
    const auto& veryFarHot = edm->getHotData(veryFarNpc);

    BOOST_CHECK_EQUAL(static_cast<int>(nearHot.tier), static_cast<int>(SimulationTier::Active));
    BOOST_CHECK_EQUAL(static_cast<int>(farHot.tier), static_cast<int>(SimulationTier::Background));
    BOOST_CHECK_EQUAL(static_cast<int>(veryFarHot.tier), static_cast<int>(SimulationTier::Hibernated));

    // Clean up
    edm->destroyEntity(player);
    edm->destroyEntity(nearNpc);
    edm->destroyEntity(farNpc);
    edm->destroyEntity(veryFarNpc);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestManyBackgroundEntities) {
    // Set explicit radii for deterministic testing
    bgsm->setActiveRadius(500.0f); // Active: 0-500
    bgsm->setBackgroundRadius(1000.0f); // Background: 500-1000

    // Create many background entities in background tier range (500-1000)
    std::vector<EntityHandle> handles;
    for (int i = 0; i < 500; ++i) {
        // Place entities in a ring pattern in background tier range
        float angle = (i / 500.0f) * 6.28f * 10.0f; // 10 revolutions
        float dist = 600.0f + (i % 50) * 7.0f; // 600-949 (background tier)
        handles.push_back(edm->createNPCWithRaceClass(Vector2D(dist * std::cos(angle), dist * std::sin(angle)), "Human", "Guard"));
    }

    bgsm->setReferencePoint(Vector2D(0.0f, 0.0f));
    bgsm->invalidateTiers(); // Force tier update within update()
    bgsm->resetPerfStats();

    // First update to trigger tier recalc and set hasNonActiveEntities flag
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(edm->getBackgroundIndices().size(), handles.size());
    primeBackgroundThreadingDecision(handles.size());
    bgsm->resetPerfStats(); // Reset again after tier update

    // Process - 50 updates of 100ms = 5000ms = should trigger 50 updates at 10Hz
    for (int i = 0; i < 50; ++i) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    const auto& stats = bgsm->getPerfStats();
    BOOST_CHECK(stats.totalUpdates > 0);
    BOOST_CHECK(stats.lastWasThreaded);
    BOOST_CHECK_GT(stats.lastBatchCount, 1u);

    // Clean up
    for (const auto& handle : handles) {
        edm->destroyEntity(handle);
    }
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// BACKGROUND TIER BEHAVIOR (Slice 9)
// AIManager, Pathfinder, Collision, and WorldManager stay uninitialized.
// Radii: active 500, background 1000. Each update(..., 0.1f) is one 10 Hz step.
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(BackgroundTierBehaviorTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(TestBackgroundPatrolDwellAdvancesIndex) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    const Vector2D waypoint(750.0f, 0.0f);
    EntityHandle handle = edm->createNPCWithRaceClass(waypoint, "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, index,
        {waypoint, Vector2D(900.0f, 0.0f), Vector2D(900.0f, 200.0f), Vector2D(750.0f, 200.0f)},
        0, 0.0f);
    auto& patrol = edm->getPatrolState(edm->getBehaviorConfigRef(index).index);
    patrol.patrolThrottleTimer = 3.5f;
    patrol.assignedPosition = Vector2D(12.0f, 34.0f);

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Background));

    for (int step = 0; step < 7; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 0u);
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.7f));
    BOOST_CHECK(approxEqual(edm->getTransform(handle).position.getX(), waypoint.getX()));
    BOOST_CHECK(approxEqual(edm->getTransform(handle).position.getY(), waypoint.getY()));

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);

    BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 1u);
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.0f));
    BOOST_CHECK(approxEqual(patrol.currentPatrolTarget.getX(), 900.0f));
    BOOST_CHECK(approxEqual(edm->getTransform(handle).position.getX(), waypoint.getX()));
    BOOST_CHECK(approxEqual(edm->getTransform(handle).position.getY(), waypoint.getY()));
    BOOST_CHECK(approxEqual(edm->getTransform(handle).velocity.getX(), 0.0f));
    BOOST_CHECK(approxEqual(edm->getTransform(handle).velocity.getY(), 0.0f));
    BOOST_CHECK(approxEqual(patrol.patrolThrottleTimer, 3.5f));
    BOOST_CHECK(approxEqual(patrol.assignedPosition.getX(), 12.0f));

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestBackgroundPatrolTravelsWithoutPath) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    // (600, 400) is inside the background ring and inside the 32000 fallback box.
    const Vector2D start(600.0f, 400.0f);
    EntityHandle handle = edm->createNPCWithRaceClass(start, "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makePatrol());
    edm->getBehaviorData(index).moveSpeed = 100.0f;
    stampPatrolRoute(*edm, index,
        {Vector2D(900.0f, 400.0f), Vector2D(900.0f, 500.0f), Vector2D(600.0f, 500.0f), start},
        0, 0.0f);
    auto& patrol = edm->getPatrolState(edm->getBehaviorConfigRef(index).index);
    patrol.patrolThrottleTimer = 1.25f;

    PathData& path = edm->getPathData(index);
    path.hasPath = true;
    path.pathLength = 4;
    path.navIndex = 2;
    path.pathUpdateTimer = 9.0f;
    path.currentWaypoint = Vector2D(12.0f, 34.0f);
    path.pathRequestCooldown = 1.5f;
    const uint32_t requestId = path.latestPathRequestId.load(std::memory_order_relaxed);

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);

    const TransformData& transform = edm->getTransform(handle);
    BOOST_CHECK(approxEqual(transform.position.getX(), 610.0f));
    BOOST_CHECK(approxEqual(transform.position.getY(), 400.0f));
    BOOST_CHECK(approxEqual(transform.velocity.getX(), 100.0f));
    BOOST_CHECK(approxEqual(transform.velocity.getY(), 0.0f));
    BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 0u);
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.0f));
    BOOST_CHECK(approxEqual(patrol.patrolThrottleTimer, 1.25f));
    BOOST_CHECK(path.hasPath);
    BOOST_CHECK_EQUAL(path.pathLength, 4u);
    BOOST_CHECK_EQUAL(path.navIndex, 2u);
    BOOST_CHECK(approxEqual(path.pathUpdateTimer, 9.0f));
    BOOST_CHECK(approxEqual(path.currentWaypoint.getX(), 12.0f));
    BOOST_CHECK(approxEqual(path.currentWaypoint.getY(), 34.0f));
    BOOST_CHECK(approxEqual(path.pathRequestCooldown, 1.5f));
    BOOST_CHECK_EQUAL(path.latestPathRequestId.load(std::memory_order_relaxed), requestId);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestBackgroundNeedGrowsViaTickNeed) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle withNeed = edm->createNPCWithRaceClass(Vector2D(750.0f, 100.0f), "Human", "Guard");
    EntityHandle noNeed = edm->createNPCWithRaceClass(Vector2D(800.0f, 100.0f), "Human", "Guard");
    EntityHandle capped = edm->createNPCWithRaceClass(Vector2D(700.0f, 200.0f), "Human", "Guard");
    BOOST_REQUIRE(withNeed.isValid());
    BOOST_REQUIRE(noNeed.isValid());
    BOOST_REQUIRE(capped.isValid());

    const size_t withIndex = edm->getIndex(withNeed);
    const size_t noIndex = edm->getIndex(noNeed);
    const size_t cappedIndex = edm->getIndex(capped);
    {
        NpcNeedData& need = edm->ensureNpcNeed(withIndex);
        need.pressure = 0.25f;
        need.retryCooldown = 0.35f;
    }
    {
        NpcNeedData& cappedNeed = edm->ensureNpcNeed(cappedIndex);
        cappedNeed.pressure = 0.9995f;
    }
    BOOST_REQUIRE(!edm->hasNpcNeed(noIndex));

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    for (int step = 0; step < 3; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    const NpcNeedData* need = edm->npcNeedSidecar().get(static_cast<uint32_t>(withIndex));
    const NpcNeedData* cappedNeed = edm->npcNeedSidecar().get(static_cast<uint32_t>(cappedIndex));
    BOOST_REQUIRE(need != nullptr);
    BOOST_REQUIRE(cappedNeed != nullptr);
    const float expectedPressure = std::min(1.0f, 0.25f + 3.0f * 0.1f / 180.0f);
    BOOST_CHECK(approxEqual(need->pressure, expectedPressure, 1.0e-5f));
    BOOST_CHECK(approxEqual(need->retryCooldown, 0.05f, 1.0e-4f));
    BOOST_CHECK(cappedNeed->pressure == 1.0f);
    BOOST_CHECK(!edm->hasNpcNeed(noIndex));
    BOOST_CHECK(approxEqual(edm->getNpcNeedPressure(noIndex), 0.0f));

    edm->destroyEntity(withNeed);
    edm->destroyEntity(noNeed);
    edm->destroyEntity(capped);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestBackgroundForageAdvancesOnCoarseStep) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    const Vector2D start(750.0f, 0.0f);
    EntityHandle handle = edm->createNPCWithRaceClass(start, "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makeForage());

    auto& character = edm->getCharacterDataByIndex(index);
    character.homeRole = static_cast<uint8_t>(BehaviorType::Wander);

    const BehaviorConfigRef ref = edm->getBehaviorConfigRef(index);
    BOOST_REQUIRE(ref.type == BehaviorType::Forage);
    VoidLight::ForageStateData& forage = edm->getForageState(ref.index);
    forage.phase = VoidLight::ForagePhase::Harvesting;
    forage.harvestTimer = 0.0f;
    forage.searchCooldown = 0.0f;
    forage.targetPos = start;
    forage.targetStaticIndex = 7;
    forage.targetHandle = EntityHandle(42, EntityKind::Harvestable, 3);

    NpcNeedData* need = edm->npcNeedSidecar().get(static_cast<uint32_t>(index));
    BOOST_REQUIRE(need != nullptr);
    const float pressureBefore = need->pressure;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);

    BOOST_CHECK(forage.phase == VoidLight::ForagePhase::Harvesting);
    BOOST_CHECK(approxEqual(forage.harvestTimer, 0.1f));
    const float expectedPressure = std::min(
        1.0f, pressureBefore + Behaviors::NEED_PRESSURE_PER_SECOND * 0.1f);
    BOOST_CHECK(approxEqual(need->pressure, expectedPressure, 1.0e-5f));
    BOOST_CHECK(edm->getBehaviorConfigRef(index).type == BehaviorType::Forage);

    auto& transform = edm->getTransform(handle);
    transform.position = Vector2D(100.0f, 0.0f);
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Active));
    BOOST_CHECK(edm->getBehaviorConfigRef(index).type == BehaviorType::Forage);
    BOOST_CHECK(forage.phase == VoidLight::ForagePhase::Harvesting);
    BOOST_CHECK(approxEqual(forage.harvestTimer, 0.1f));
    BOOST_CHECK_EQUAL(character.homeRole, static_cast<uint8_t>(BehaviorType::Wander));

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestActiveAndHibernatedDoNotAdvance) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle active = edm->createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Guard");
    EntityHandle hibernated = edm->createNPCWithRaceClass(Vector2D(1500.0f, 100.0f), "Human", "Guard");
    EntityHandle background = edm->createNPCWithRaceClass(Vector2D(750.0f, 100.0f), "Human", "Guard");
    BOOST_REQUIRE(active.isValid());
    BOOST_REQUIRE(hibernated.isValid());
    BOOST_REQUIRE(background.isValid());

    const size_t activeIndex = plantBehavior(*edm, active, VoidLight::BehaviorConfigData::makePatrol());
    const size_t hibernatedIndex = plantBehavior(*edm, hibernated, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, activeIndex,
        {Vector2D(0.0f, 0.0f), Vector2D(50.0f, 0.0f), Vector2D(100.0f, 100.0f), Vector2D(100.0f, 0.0f)},
        2, 0.2f);
    stampPatrolRoute(*edm, hibernatedIndex,
        {Vector2D(0.0f, 0.0f), Vector2D(50.0f, 0.0f), Vector2D(1500.0f, 100.0f), Vector2D(1400.0f, 100.0f)},
        2, 0.2f);

    {
        NpcNeedData& activeNeed = edm->ensureNpcNeed(activeIndex);
        activeNeed.pressure = 0.4f;
        activeNeed.retryCooldown = 1.5f;
    }
    {
        NpcNeedData& hibernatedNeed = edm->ensureNpcNeed(hibernatedIndex);
        hibernatedNeed.pressure = 0.4f;
        hibernatedNeed.retryCooldown = 1.5f;
    }

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(active).tier),
        static_cast<int>(SimulationTier::Active));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(hibernated).tier),
        static_cast<int>(SimulationTier::Hibernated));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(background).tier),
        static_cast<int>(SimulationTier::Background));

    for (int step = 0; step < 20; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    const auto& activePatrol = edm->getPatrolState(edm->getBehaviorConfigRef(activeIndex).index);
    const auto& hibernatedPatrol = edm->getPatrolState(edm->getBehaviorConfigRef(hibernatedIndex).index);
    const NpcNeedData* activeNeed = edm->npcNeedSidecar().get(static_cast<uint32_t>(activeIndex));
    const NpcNeedData* hibernatedNeed = edm->npcNeedSidecar().get(static_cast<uint32_t>(hibernatedIndex));
    BOOST_REQUIRE(activeNeed != nullptr);
    BOOST_REQUIRE(hibernatedNeed != nullptr);
    BOOST_CHECK_EQUAL(activePatrol.currentPatrolIndex, 2u);
    BOOST_CHECK(approxEqual(activePatrol.patrolMoveTimer, 0.2f));
    BOOST_CHECK(approxEqual(activeNeed->pressure, 0.4f));
    BOOST_CHECK(approxEqual(activeNeed->retryCooldown, 1.5f));
    BOOST_CHECK_EQUAL(hibernatedPatrol.currentPatrolIndex, 2u);
    BOOST_CHECK(approxEqual(hibernatedPatrol.patrolMoveTimer, 0.2f));
    BOOST_CHECK(approxEqual(hibernatedNeed->pressure, 0.4f));
    BOOST_CHECK(approxEqual(hibernatedNeed->retryCooldown, 1.5f));

    edm->destroyEntity(active);
    edm->destroyEntity(hibernated);
    edm->destroyEntity(background);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestBackgroundClampUsesPathfinderFallback) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    // Reference sits near the fallback edge so this NPC stays Background while
    // one decay step crosses 32000 - halfWidth. Pathfinder is not initialized.
    EntityHandle handle = edm->createNPCWithRaceClass(Vector2D(0.0f, 400.0f), "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makeWander());
    const float halfWidth = edm->getHotData(handle).halfWidth;
    const float maxX = 32000.0f - halfWidth;
    auto& transform = edm->getTransform(handle);
    transform.position = Vector2D(maxX - 20.0f, 400.0f);
    transform.velocity = Vector2D(1000.0f, 0.0f);
    const Vector2D reference(transform.position.getX() - 750.0f, 400.0f);

    bgsm->invalidateTiers();
    bgsm->update(reference, 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Background));

    bgsm->update(reference, 0.1f);

    BOOST_CHECK(approxEqual(transform.position.getX(), maxX));
    BOOST_CHECK(approxEqual(transform.position.getY(), 400.0f));
    BOOST_CHECK(approxEqual(transform.velocity.getX(), 0.0f));

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestPrepareForStateTransitionDropsPartialTick) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    const Vector2D waypoint(750.0f, 0.0f);
    EntityHandle handle = edm->createNPCWithRaceClass(waypoint, "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, index,
        {waypoint, Vector2D(900.0f, 0.0f), Vector2D(900.0f, 200.0f), Vector2D(750.0f, 200.0f)},
        0, 0.0f);
    auto& patrol = edm->getPatrolState(edm->getBehaviorConfigRef(index).index);

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    bgsm->update(Vector2D(0.0f, 0.0f), 0.05f);
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.0f));

    bgsm->prepareForStateTransition();

    bgsm->update(Vector2D(0.0f, 0.0f), 0.05f);
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.0f));
    BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 0u);

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.1f));
    BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 0u);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestMiddleBandSixProductionFramesTakeOneStep) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    constexpr int NPC_COUNT = 6;
    std::vector<EntityHandle> handles;
    std::vector<size_t> indices;
    handles.reserve(NPC_COUNT);
    indices.reserve(NPC_COUNT);
    for (int i = 0; i < NPC_COUNT; ++i) {
        const Vector2D waypoint(750.0f, static_cast<float>(i) * 20.0f);
        EntityHandle handle = edm->createNPCWithRaceClass(waypoint, "Human", "Guard");
        BOOST_REQUIRE(handle.isValid());
        const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makePatrol());
        stampPatrolRoute(*edm, index,
            {waypoint, Vector2D(900.0f, waypoint.getY()), Vector2D(900.0f, waypoint.getY() + 50.0f),
                Vector2D(750.0f, waypoint.getY() + 50.0f)},
            0, 0.0f);
        handles.push_back(handle);
        indices.push_back(index);
    }

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(edm->getBackgroundIndices().size(), static_cast<size_t>(NPC_COUNT));

    constexpr float FRAME_DT = 1.0f / 60.0f;
    for (int frame = 0; frame < 6; ++frame) {
        bgsm->update(Vector2D(0.0f, 0.0f), FRAME_DT);
    }

    for (size_t index : indices) {
        const auto& patrol = edm->getPatrolState(edm->getBehaviorConfigRef(index).index);
        BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.1f));
        BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 0u);
    }

    for (const EntityHandle& handle : handles) {
        edm->destroyEntity(handle);
    }
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestFarTrackedVillagerAndWolfAdvanceOverOneSecond) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1500.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    const size_t villagerIndex = plantBehavior(*edm, villager, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, villagerIndex,
        {Vector2D(1600.0f, 0.0f), Vector2D(1600.0f, 100.0f), Vector2D(1500.0f, 100.0f), Vector2D(1500.0f, 0.0f)},
        0, 0.0f);
    edm->getBehaviorData(villagerIndex).moveSpeed = 100.0f;

    ActorIdentitySpec wolfSpec{};
    EntityHandle wolf = edm->createAnimal(Vector2D(1500.0f, 200.0f), "Wolf", "Adult",
        Sex::Unknown, 0xFF, wolfSpec);
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(edm->isTrackedActor(edm->getIndex(wolf)));
    const size_t wolfIndex = plantBehavior(*edm, wolf, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, wolfIndex,
        {Vector2D(1600.0f, 200.0f), Vector2D(1600.0f, 300.0f), Vector2D(1500.0f, 300.0f), Vector2D(1500.0f, 200.0f)},
        0, 0.0f);
    edm->getBehaviorData(wolfIndex).moveSpeed = 100.0f;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(villager).tier),
        static_cast<int>(SimulationTier::Hibernated));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(wolf).tier),
        static_cast<int>(SimulationTier::Hibernated));
    BOOST_CHECK(bgsm->hasWork());

    const Vector2D villagerStart = edm->getTransform(villager).position;
    const Vector2D wolfStart = edm->getTransform(wolf).position;
    for (int step = 0; step < 10; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    BOOST_CHECK((edm->getTransform(villager).position - villagerStart).length() > 1.0f);
    BOOST_CHECK((edm->getTransform(wolf).position - wolfStart).length() > 1.0f);

    edm->destroyEntity(villager);
    edm->destroyEntity(wolf);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestFarAnonymousWolfDoesNotAdvance) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);

    EntityHandle wolf = edm->createAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_CHECK(!edm->hasActorIdentity(edm->getIndex(wolf)));
    const size_t index = plantBehavior(*edm, wolf, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, index,
        {Vector2D(1600.0f, 0.0f), Vector2D(1600.0f, 100.0f), Vector2D(1500.0f, 100.0f), Vector2D(1500.0f, 0.0f)},
        0, 0.0f);
    edm->getBehaviorData(index).moveSpeed = 100.0f;
    const Vector2D start = edm->getTransform(wolf).position;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(wolf).tier),
        static_cast<int>(SimulationTier::Hibernated));

    for (int step = 0; step < 10; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }

    BOOST_CHECK(approxEqual(edm->getTransform(wolf).position.getX(), start.getX()));
    BOOST_CHECK(approxEqual(edm->getTransform(wolf).position.getY(), start.getY()));
    BOOST_CHECK_EQUAL(edm->getPatrolState(edm->getBehaviorConfigRef(index).index).currentPatrolIndex, 0u);

    edm->destroyEntity(wolf);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestRemoveIdentityStopsFarBand) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);

    EntityHandle npc = VoidLight::spawnNpc(Vector2D(1500.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(npc.isValid());
    const size_t index = edm->getIndex(npc);
    BOOST_REQUIRE(edm->isTrackedActor(index));
    plantBehavior(*edm, npc, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, index,
        {Vector2D(1700.0f, 0.0f), Vector2D(1700.0f, 100.0f), Vector2D(1500.0f, 100.0f), Vector2D(1500.0f, 0.0f)},
        0, 0.0f);
    edm->getBehaviorData(index).moveSpeed = 100.0f;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    for (int step = 0; step < 10; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }
    BOOST_CHECK((edm->getTransform(npc).position - Vector2D(1500.0f, 0.0f)).length() > 1.0f);

    edm->removeActorIdentity(index);
    const Vector2D afterRemove = edm->getTransform(npc).position;
    const uint32_t patrolIndex = edm->getPatrolState(edm->getBehaviorConfigRef(index).index).currentPatrolIndex;
    for (int step = 0; step < 10; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }
    BOOST_CHECK(approxEqual(edm->getTransform(npc).position.getX(), afterRemove.getX()));
    BOOST_CHECK(approxEqual(edm->getTransform(npc).position.getY(), afterRemove.getY()));
    BOOST_CHECK_EQUAL(
        edm->getPatrolState(edm->getBehaviorConfigRef(index).index).currentPatrolIndex, patrolIndex);

    edm->destroyEntity(npc);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestMiddleBandAnonymousWildlifeStillSteps) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle wolf = edm->createAnimal(Vector2D(750.0f, 0.0f), "Wolf", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_CHECK(!edm->hasActorIdentity(edm->getIndex(wolf)));
    const size_t index = plantBehavior(*edm, wolf, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, index,
        {Vector2D(850.0f, 0.0f), Vector2D(850.0f, 100.0f), Vector2D(750.0f, 100.0f), Vector2D(750.0f, 0.0f)},
        0, 0.0f);
    edm->getBehaviorData(index).moveSpeed = 100.0f;
    const Vector2D start = edm->getTransform(wolf).position;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(wolf).tier),
        static_cast<int>(SimulationTier::Background));

    for (int step = 0; step < 10; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }
    BOOST_CHECK((edm->getTransform(wolf).position - start).length() > 1.0f);

    edm->destroyEntity(wolf);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestNearBandResumeDoesNotReinit) {
    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    const Vector2D start(750.0f, 0.0f);
    EntityHandle handle = edm->createNPCWithRaceClass(start, "Human", "Guard");
    BOOST_REQUIRE(handle.isValid());
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makePatrol());
    stampPatrolRoute(*edm, index,
        {start, Vector2D(900.0f, 0.0f), Vector2D(900.0f, 200.0f), Vector2D(750.0f, 200.0f)},
        0, 0.0f);
    auto& patrol = edm->getPatrolState(edm->getBehaviorConfigRef(index).index);
    patrol.patrolThrottleTimer = 3.5f;
    patrol.assignedPosition = Vector2D(12.0f, 34.0f);

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    for (int step = 0; step < 7; ++step) {
        bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    }
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.7f));

    auto& transform = edm->getTransform(handle);
    transform.position = Vector2D(100.0f, 0.0f);
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);

    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Active));
    BOOST_CHECK(approxEqual(patrol.patrolMoveTimer, 0.7f));
    BOOST_CHECK(approxEqual(patrol.patrolThrottleTimer, 3.5f));
    BOOST_CHECK(approxEqual(patrol.assignedPosition.getX(), 12.0f));
    BOOST_CHECK(approxEqual(patrol.patrolTargets[1].getX(), 900.0f));
    BOOST_CHECK_EQUAL(patrol.currentPatrolIndex, 0u);

    edm->destroyEntity(handle);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseForageCommitsOnceWithoutPath) {
    BOOST_REQUIRE(GameTimeManager::Instance().init());
    BOOST_REQUIRE(EventManager::Instance().init());
    BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());
    BOOST_REQUIRE(WorldResourceManager::Instance().init());
    BOOST_REQUIRE(WorldResourceManager::Instance().createWorld("slice13"));
    WorldResourceManager::Instance().setActiveWorld("slice13");

    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    const auto ore = ResourceTemplateManager::Instance().getHandleById("iron_ore");
    BOOST_REQUIRE(ore.isValid());
    const Vector2D start(750.0f, 0.0f);
    const EntityHandle node = edm->createHarvestable(start, ore, 1, 1, 30.0f);
    const EntityHandle reserve = edm->createHarvestable(start + Vector2D(-300.0f, 0.0f), ore, 1, 1, 30.0f);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(reserve.isValid());

    EntityHandle handle = edm->createNPCWithRaceClass(start, "Human", "Villager");
    BOOST_REQUIRE(handle.isValid());
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makeForage());
    const BehaviorConfigRef ref = edm->getBehaviorConfigRef(index);
    VoidLight::ForageStateData& forage = edm->getForageState(ref.index);
    forage.phase = VoidLight::ForagePhase::Harvesting;
    forage.harvestTimer = 1.5f;
    forage.targetHandle = node;
    forage.targetStaticIndex = static_cast<uint32_t>(edm->getIndex(node));
    forage.targetPos = start;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Background));

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);

    const auto& nodeHot = edm->getStaticHotDataByIndex(edm->getIndex(node));
    BOOST_CHECK(edm->getHarvestableData(nodeHot.typeLocalIndex).isDepleted);
    BOOST_CHECK(!edm->getPathData(index).hasPath);
    BOOST_CHECK_EQUAL(edm->getPathData(index).pathRequestPending.load(), 0);

    const HarvestableData& harvested = edm->getHarvestableData(node);
    const uint32_t inventoryIndex = edm->getCharacterDataByIndex(index).inventoryIndex;
    const int yieldAfterFirst = edm->getInventoryQuantity(inventoryIndex, harvested.yieldResource);
    BOOST_CHECK_GE(yieldAfterFirst, harvested.yieldMin);

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    AIManager::Instance().update(0.1f);

    BOOST_CHECK(edm->getHarvestableData(node).isDepleted);
    BOOST_CHECK_EQUAL(
        edm->getInventoryQuantity(inventoryIndex, harvested.yieldResource), yieldAfterFirst);

    WorldResourceManager::Instance().clean();
    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
    ResourceTemplateManager::Instance().clean();
    EventManager::Instance().clean();
    BOOST_REQUIRE(GameTimeManager::Instance().init());

    edm->destroyEntity(handle);
    edm->destroyEntity(node);
    edm->destroyEntity(reserve);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestFarTrackedFullPackForageShedsAndHarvests) {
    BOOST_REQUIRE(GameTimeManager::Instance().init());
    BOOST_REQUIRE(EventManager::Instance().init());
    BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());
    BOOST_REQUIRE(WorldResourceManager::Instance().init());
    BOOST_REQUIRE(WorldResourceManager::Instance().createWorld("slice39"));
    WorldResourceManager::Instance().setActiveWorld("slice39");

    forceFarTiers(*bgsm);

    const auto ore = ResourceTemplateManager::Instance().getHandleById("iron_ore");
    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    BOOST_REQUIRE(ore.isValid());
    BOOST_REQUIRE(gold.isValid());
    const Vector2D start(1500.0f, 0.0f);
    const EntityHandle node = edm->createHarvestable(start, ore, 1, 1, 30.0f);
    const EntityHandle reserve =
        edm->createHarvestable(start + Vector2D(-300.0f, 0.0f), ore, 1, 1, 30.0f);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(reserve.isValid());

    EntityHandle handle = VoidLight::spawnNpc(start, "Human", "Villager");
    BOOST_REQUIRE(handle.isValid());
    BOOST_REQUIRE(edm->isTrackedActor(edm->getIndex(handle)));
    BOOST_REQUIRE(edm->hasNpcNeed(edm->getIndex(handle)));
    const size_t index = plantBehavior(*edm, handle, VoidLight::BehaviorConfigData::makeForage());
    const uint32_t inventoryIndex = edm->getCharacterDataByIndex(index).inventoryIndex;
    BOOST_REQUIRE(inventoryIndex != INVALID_INVENTORY_INDEX);
    for (int chunk = 4096; chunk > 0; chunk /= 2) {
        while (edm->canAddToInventory(inventoryIndex, ore, chunk)) {
            BOOST_REQUIRE(edm->addToInventory(inventoryIndex, ore, chunk));
        }
    }
    BOOST_REQUIRE(!edm->canAddToInventory(inventoryIndex, ore, 1));
    const int oreFull = edm->getInventoryQuantity(inventoryIndex, ore);
    const int goldBefore = edm->getInventoryQuantity(inventoryIndex, gold);

    const BehaviorConfigRef ref = edm->getBehaviorConfigRef(index);
    VoidLight::ForageStateData& forage = edm->getForageState(ref.index);
    forage.phase = VoidLight::ForagePhase::Harvesting;
    forage.harvestTimer = 1.5f;
    forage.targetHandle = node;
    forage.targetStaticIndex = static_cast<uint32_t>(edm->getIndex(node));
    forage.targetPos = start;

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Hibernated));

    runFarSecond(*bgsm);

    BOOST_CHECK(edm->getHarvestableData(node).isDepleted);
    BOOST_CHECK(!edm->getHarvestableData(reserve).isDepleted);
    BOOST_CHECK_EQUAL(edm->getInventoryQuantity(inventoryIndex, ore), oreFull);
    BOOST_CHECK_EQUAL(edm->getInventoryQuantity(inventoryIndex, gold), goldBefore);

    NpcNeedData* need = edm->npcNeedSidecar().get(static_cast<uint32_t>(index));
    BOOST_REQUIRE(need != nullptr);
    BOOST_CHECK_EQUAL(need->pressure, 0.0f);
    BOOST_CHECK_EQUAL(need->failCount, 0u);
    BOOST_CHECK_EQUAL(need->retryCooldown, 0.0f);
    BOOST_CHECK(edm->getBehaviorConfigRef(index).type == BehaviorType::Wander);
    BOOST_CHECK(!edm->getPathData(index).hasPath);
    BOOST_CHECK_EQUAL(edm->getPathData(index).pathRequestPending.load(), 0);
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(handle).tier),
        static_cast<int>(SimulationTier::Hibernated));

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    AIManager::Instance().update(0.1f);

    BOOST_CHECK(edm->getHarvestableData(node).isDepleted);
    BOOST_CHECK_EQUAL(edm->getInventoryQuantity(inventoryIndex, ore), oreFull);

    WorldResourceManager::Instance().clean();
    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
    ResourceTemplateManager::Instance().clean();
    EventManager::Instance().clean();
    BOOST_REQUIRE(GameTimeManager::Instance().init());

    edm->destroyEntity(handle);
    edm->destroyEntity(node);
    edm->destroyEntity(reserve);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseStepContagionUsesStepDt) {
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());

    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle source = edm->createNPCWithRaceClass(Vector2D(750.0f, 100.0f), "Human", "Guard");
    EntityHandle witness = edm->createNPCWithRaceClass(Vector2D(850.0f, 100.0f), "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(witness.isValid());

    const size_t sourceIdx = edm->getIndex(source);
    const size_t witnessIdx = edm->getIndex(witness);
    auto& sourceMem = edm->getMemoryData(sourceIdx);
    auto& witnessMem = edm->getMemoryData(witnessIdx);
    sourceMem.personality.bravery = 0.5f;
    sourceMem.personality.composure = 0.5f;
    witnessMem.personality.bravery = 0.5f;
    witnessMem.personality.composure = 0.5f;
    edm->getCharacterDataByIndex(sourceIdx).emotionalResilience = 0.5f;
    edm->getCharacterDataByIndex(witnessIdx).emotionalResilience = 0.5f;
    sourceMem.emotions.clear();
    witnessMem.emotions.clear();
    edm->modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(source).tier),
        static_cast<int>(SimulationTier::Background));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(witness).tier),
        static_cast<int>(SimulationTier::Background));

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);

    const float sourceFearAfterDecay = 0.8f * (1.0f - 0.05f * 0.1f);
    const float scale = 1.5f - witnessMem.personality.getEffectiveResilience(0.5f);
    const float expected = Behaviors::FEAR_CONTAGION_RATE * sourceFearAfterDecay * 0.1f * scale;
    BOOST_CHECK_SMALL(witnessMem.emotions.fear - expected, 0.001f);

    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
    edm->destroyEntity(source);
    edm->destroyEntity(witness);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseSourceWritesHibernatedFearWithoutWaking) {
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());

    bgsm->setActiveRadius(100.0f);
    bgsm->setBackgroundRadius(200.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle source = edm->createNPCWithRaceClass(Vector2D(150.0f, 0.0f), "Human", "Guard");
    EntityHandle receiver = edm->createNPCWithRaceClass(Vector2D(250.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(receiver.isValid());

    const size_t sourceIdx = edm->getIndex(source);
    const size_t receiverIdx = edm->getIndex(receiver);
    auto& sourceMem = edm->getMemoryData(sourceIdx);
    auto& receiverMem = edm->getMemoryData(receiverIdx);
    sourceMem.personality.bravery = 0.5f;
    sourceMem.personality.composure = 0.5f;
    receiverMem.personality.bravery = 0.5f;
    receiverMem.personality.composure = 0.5f;
    edm->getCharacterDataByIndex(sourceIdx).emotionalResilience = 0.5f;
    edm->getCharacterDataByIndex(receiverIdx).emotionalResilience = 0.5f;
    sourceMem.emotions.clear();
    receiverMem.emotions.clear();
    edm->modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(source).tier),
        static_cast<int>(SimulationTier::Background));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(receiver).tier),
        static_cast<int>(SimulationTier::Hibernated));

    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);

    BOOST_CHECK_GT(receiverMem.emotions.fear, 0.0f);
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(receiver).tier),
        static_cast<int>(SimulationTier::Hibernated));
    const auto active = edm->getActiveIndices();
    const auto background = edm->getBackgroundIndices();
    BOOST_CHECK(std::find(active.begin(), active.end(), receiverIdx) == active.end());
    BOOST_CHECK(std::find(background.begin(), background.end(), receiverIdx) == background.end());

    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
    edm->destroyEntity(source);
    edm->destroyEntity(receiver);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestFarTrackedNeighborPullsFearOnceAndStaysHibernated) {
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());

    bgsm->setActiveRadius(100.0f);
    bgsm->setBackgroundRadius(200.0f);
    bgsm->setUpdateRate(10.0f);

    EntityHandle source = edm->createNPCWithRaceClass(Vector2D(150.0f, 0.0f), "Human", "Guard");
    EntityHandle receiver = VoidLight::spawnNpc(Vector2D(250.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(receiver.isValid());

    const size_t sourceIdx = edm->getIndex(source);
    const size_t receiverIdx = edm->getIndex(receiver);
    BOOST_REQUIRE(edm->isTrackedActor(receiverIdx));
    BOOST_REQUIRE(!edm->isTrackedActor(sourceIdx));

    auto& sourceMem = edm->getMemoryData(sourceIdx);
    auto& receiverMem = edm->getMemoryData(receiverIdx);
    sourceMem.personality.bravery = 0.5f;
    sourceMem.personality.composure = 0.5f;
    receiverMem.personality.bravery = 0.5f;
    receiverMem.personality.composure = 0.5f;
    edm->getCharacterDataByIndex(sourceIdx).emotionalResilience = 0.5f;
    edm->getCharacterDataByIndex(receiverIdx).emotionalResilience = 0.5f;
    sourceMem.emotions.clear();
    receiverMem.emotions.clear();
    edm->modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);
    edm->getCharacterDataByIndex(sourceIdx).moveSpeed = 0.0f;
    edm->getCharacterDataByIndex(receiverIdx).moveSpeed = 0.0f;
    if (edm->hasBehaviorData(sourceIdx)) {
        edm->getBehaviorData(sourceIdx).moveSpeed = 0.0f;
    }
    if (edm->hasBehaviorData(receiverIdx)) {
        edm->getBehaviorData(receiverIdx).moveSpeed = 0.0f;
    }

    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(source).tier),
        static_cast<int>(SimulationTier::Background));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(receiver).tier),
        static_cast<int>(SimulationTier::Hibernated));

    constexpr float farVisitDt = 1.0f;
    bgsm->update(Vector2D(0.0f, 0.0f), farVisitDt);

    const float scale = 1.5f - receiverMem.personality.getEffectiveResilience(0.5f);
    const float expected =
        Behaviors::FEAR_CONTAGION_RATE * sourceMem.emotions.fear * farVisitDt * scale;
    BOOST_CHECK_GT(receiverMem.emotions.fear, 0.0f);
    BOOST_CHECK_SMALL(receiverMem.emotions.fear - expected, 0.001f);
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(receiver).tier),
        static_cast<int>(SimulationTier::Hibernated));
    const auto active = edm->getActiveIndices();
    const auto background = edm->getBackgroundIndices();
    BOOST_CHECK(std::find(active.begin(), active.end(), receiverIdx) == active.end());
    BOOST_CHECK(std::find(background.begin(), background.end(), receiverIdx) == background.end());

    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
    edm->destroyEntity(source);
    edm->destroyEntity(receiver);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHibernatedGatherDoesNotRetrainBackgroundSimBudget) {
    BOOST_REQUIRE(CollisionManager::Instance().init());
    BOOST_REQUIRE(PathfinderManager::Instance().init());
    BOOST_REQUIRE(AIManager::Instance().init());

    constexpr size_t learnedWorkload = 1000;
    primeBackgroundThreadingDecision(learnedWorkload);

    auto& budgetMgr = VoidLight::WorkerBudgetManager::Instance();
    const size_t thresholdBefore =
        budgetMgr.getLearnedThreshold(VoidLight::SystemType::BackgroundSim);
    const bool activeBefore =
        budgetMgr.isThresholdActive(VoidLight::SystemType::BackgroundSim);
    const float multiplierBefore =
        budgetMgr.getBatchMultiplier(VoidLight::SystemType::BackgroundSim);
    const double throughputBefore =
        budgetMgr.getExpectedThroughput(VoidLight::SystemType::BackgroundSim, true);
    BOOST_REQUIRE_EQUAL(thresholdBefore, learnedWorkload);
    BOOST_REQUIRE(activeBefore);

    // Above WorkerBudget's small-workload floor and below the learned
    // hysteresis band, so a BackgroundSim shouldUseThreading call would reset.
    std::vector<size_t> sources(200, 0);
    Behaviors::pushFearContagionToHibernated(sources, 0.1f, 0, false);

    BOOST_CHECK_EQUAL(
        budgetMgr.getLearnedThreshold(VoidLight::SystemType::BackgroundSim),
        thresholdBefore);
    BOOST_CHECK_EQUAL(
        budgetMgr.isThresholdActive(VoidLight::SystemType::BackgroundSim),
        activeBefore);
    BOOST_CHECK_CLOSE(
        budgetMgr.getBatchMultiplier(VoidLight::SystemType::BackgroundSim),
        multiplierBefore, 0.01f);
    BOOST_CHECK_EQUAL(
        budgetMgr.getExpectedThroughput(VoidLight::SystemType::BackgroundSim, true),
        throughputBefore);

    AIManager::Instance().clean();
    PathfinderManager::Instance().clean();
    CollisionManager::Instance().clean();
}

BOOST_AUTO_TEST_CASE(TestFarTrackedMonsterAndVillagerCommitOneHit) {
    initEncounterManagers();

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1600.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    BOOST_REQUIRE(edm->isTrackedActor(monsterIdx));
    BOOST_REQUIRE(edm->isTrackedActor(villagerIdx));
    pinFightMemory(*edm, monsterIdx);
    pinFightMemory(*edm, villagerIdx);
    pinMoveSpeed(*edm, monsterIdx, 0.0f);
    pinMoveSpeed(*edm, villagerIdx, 0.0f);

    forceFarTiers(*bgsm);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(monster).tier),
        static_cast<int>(SimulationTier::Hibernated));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(villager).tier),
        static_cast<int>(SimulationTier::Hibernated));

    const float villagerHealth = edm->getCharacterDataByIndex(villagerIdx).health;
    const float monsterHealth = edm->getCharacterDataByIndex(monsterIdx).health;
    const float hitDamage = edm->getCharacterDataByIndex(monsterIdx).attackDamage;
    runFarSecond(*bgsm);

    const float villagerAfter = edm->getCharacterDataByIndex(villagerIdx).health;
    BOOST_CHECK_LT(villagerAfter, villagerHealth);
    BOOST_CHECK_GE(villagerAfter, villagerHealth - hitDamage - 0.01f);
    BOOST_CHECK(approxEqual(edm->getCharacterDataByIndex(monsterIdx).health, monsterHealth));
    BOOST_CHECK(!edm->getPathData(monsterIdx).hasPath);
    BOOST_CHECK(!edm->getPathData(villagerIdx).hasPath);
    BOOST_CHECK_EQUAL(edm->getPathData(monsterIdx).pathRequestPending.load(), 0);
    BOOST_CHECK_EQUAL(edm->getPathData(villagerIdx).pathRequestPending.load(), 0);
    BOOST_CHECK(!edm->hasKnockback(villagerIdx));

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestZeroHzDeerIncludedThenStaysZeroHz) {
    initEncounterManagers();

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->isTrackedActor(wolfIdx));
    BOOST_REQUIRE(!edm->hasActorIdentity(deerIdx));
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 1.0f);
    pinMoveSpeed(*edm, wolfIdx, 0.0f);
    pinMoveSpeed(*edm, deerIdx, 0.0f);

    forceFarTiers(*bgsm);
    BOOST_REQUIRE(AIManager::Instance().isCreatureHostileTowardPlayer(wolfIdx));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(wolf).tier),
        static_cast<int>(SimulationTier::Hibernated));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(deer).tier),
        static_cast<int>(SimulationTier::Hibernated));

    const float deerHealth = edm->getCharacterDataByIndex(deerIdx).health;
    const Vector2D deerPos = edm->getTransform(deer).position;
    runFarSecond(*bgsm);

    BOOST_CHECK_LT(edm->getCharacterDataByIndex(deerIdx).health, deerHealth);
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getHotData(deer).tier),
        static_cast<int>(SimulationTier::Hibernated));
    BOOST_CHECK(!edm->hasActorIdentity(deerIdx));
    BOOST_CHECK(approxEqual(edm->getTransform(deer).position.getX(), deerPos.getX()));
    BOOST_CHECK(approxEqual(edm->getTransform(deer).position.getY(), deerPos.getY()));
    BOOST_CHECK_EQUAL(edm->getNpcNeedPressure(wolfIdx), 0.0f);

    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestFarAnonymousMonsterDoesNotTravelToFight) {
    initEncounterManagers();

    EntityHandle monster = edm->createMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1900.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    BOOST_REQUIRE(!edm->hasActorIdentity(monsterIdx));
    pinMoveSpeed(*edm, monsterIdx, 80.0f);
    pinMoveSpeed(*edm, villagerIdx, 0.0f);

    forceFarTiers(*bgsm);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(monster).tier),
        static_cast<int>(SimulationTier::Hibernated));

    const Vector2D monsterSpawn = edm->getTransform(monster).position;
    const float villagerHealth = edm->getCharacterDataByIndex(villagerIdx).health;
    runFarSecond(*bgsm);

    BOOST_CHECK(approxEqual(edm->getTransform(monster).position.getX(), monsterSpawn.getX()));
    BOOST_CHECK(approxEqual(edm->getTransform(monster).position.getY(), monsterSpawn.getY()));
    BOOST_CHECK(approxEqual(edm->getCharacterDataByIndex(villagerIdx).health, villagerHealth));

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestTrackedMonsterWalksTowardFarVillager) {
    initEncounterManagers();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(0.0f, 0.0f));
    AIManager::Instance().setPlayerHandle(player->getHandle());

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(2300.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    pinFightMemory(*edm, monsterIdx);
    pinMoveSpeed(*edm, villagerIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float startDist = (edm->getTransform(monster).position -
        edm->getTransform(villager).position)
                                .length();
    const float playerHealth = edm->getCharacterData(player->getHandle()).health;
    for (int second = 0; second < 5; ++second) {
        runFarSecond(*bgsm);
    }
    const float endDist = (edm->getTransform(monster).position -
        edm->getTransform(villager).position)
                              .length();
    BOOST_CHECK_LT(endDist, startDist);
    BOOST_CHECK(approxEqual(edm->getCharacterData(player->getHandle()).health, playerHealth));

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseEncounterSkipsPlayer) {
    initEncounterManagers();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(1500.0f, 0.0f));
    AIManager::Instance().setPlayerHandle(player->getHandle());

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1600.0f, 0.0f), "Goblin", "Scout");
    BOOST_REQUIRE(monster.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    pinFightMemory(*edm, monsterIdx);
    pinMoveSpeed(*edm, monsterIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float playerHealth = edm->getCharacterData(player->getHandle()).health;
    runFarSecond(*bgsm);
    BOOST_CHECK(approxEqual(edm->getCharacterData(player->getHandle()).health, playerHealth));

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestNearBandPairDoesNotUseCoarseCommit) {
    initEncounterManagers();

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(100.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(130.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    pinFightMemory(*edm, monsterIdx);
    pinFightMemory(*edm, villagerIdx);

    bgsm->setActiveRadius(500.0f);
    bgsm->setBackgroundRadius(1000.0f);
    bgsm->invalidateTiers();
    bgsm->update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(monster).tier),
        static_cast<int>(SimulationTier::Active));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(villager).tier),
        static_cast<int>(SimulationTier::Active));

    const float monsterHealth = edm->getCharacterDataByIndex(monsterIdx).health;
    const float villagerHealth = edm->getCharacterDataByIndex(villagerIdx).health;
    bgsm->update(Vector2D(0.0f, 0.0f), 0.1f);
    BOOST_CHECK(approxEqual(edm->getCharacterDataByIndex(monsterIdx).health, monsterHealth));
    BOOST_CHECK(approxEqual(edm->getCharacterDataByIndex(villagerIdx).health, villagerHealth));
    BOOST_CHECK(!edm->getPathData(monsterIdx).hasPath);
    BOOST_CHECK(!edm->getPathData(villagerIdx).hasPath);

    bool healthDropped = false;
    for (int frame = 0; frame < 30; ++frame) {
        AIManager::Instance().update(0.1f);
        EventManager::Instance().update();
        if (edm->getCharacterDataByIndex(villagerIdx).health < villagerHealth) {
            healthDropped = true;
            break;
        }
    }
    BOOST_CHECK(healthDropped);
    BOOST_CHECK_LT(edm->getCharacterDataByIndex(villagerIdx).health, villagerHealth);

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseFleeResolvesWithoutDamage) {
    initEncounterManagers();

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1600.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    pinFightMemory(*edm, monsterIdx);
    pinMoveSpeed(*edm, monsterIdx, 0.0f);
    pinMoveSpeed(*edm, villagerIdx, 0.0f);

    auto& villagerMem = edm->getMemoryData(villagerIdx);
    villagerMem.personality.bravery = 0.2f;
    villagerMem.personality.aggression = 0.2f;
    villagerMem.emotions.fear = 0.85f;
    villagerMem.emotions.aggression = 0.1f;
    auto& villagerChar = edm->getCharacterDataByIndex(villagerIdx);
    villagerChar.health = villagerChar.maxHealth * 0.2f;

    forceFarTiers(*bgsm);
    const float villagerHealth = villagerChar.health;
    runFarSecond(*bgsm);

    BOOST_CHECK(approxEqual(edm->getCharacterDataByIndex(villagerIdx).health, villagerHealth));
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getBehaviorConfigRef(villagerIdx).type),
        static_cast<int>(BehaviorType::Flee));
    const BehaviorConfigRef fleeRef = edm->getBehaviorConfigRef(villagerIdx);
    BOOST_CHECK(edm->getFleeState(fleeRef.index).hasValidThreat);

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestPrepareAndCleanDropEncounterScratch) {
    initEncounterManagers();

    auto spawnPair = [this](EntityHandle& monster, EntityHandle& villager) {
        monster = VoidLight::spawnMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
        villager = VoidLight::spawnNpc(Vector2D(1600.0f, 0.0f), "Human", "Villager");
        BOOST_REQUIRE(monster.isValid());
        BOOST_REQUIRE(villager.isValid());
        pinFightMemory(*edm, edm->getIndex(monster));
        pinFightMemory(*edm, edm->getIndex(villager));
        pinMoveSpeed(*edm, edm->getIndex(monster), 0.0f);
        pinMoveSpeed(*edm, edm->getIndex(villager), 0.0f);
        forceFarTiers(*bgsm);
    };

    EntityHandle monster;
    EntityHandle villager;
    spawnPair(monster, villager);
    const size_t villagerIdx = edm->getIndex(villager);
    const float startHealth = edm->getCharacterDataByIndex(villagerIdx).health;
    const float hitDamage = edm->getCharacterDataByIndex(edm->getIndex(monster)).attackDamage;
    runFarSecond(*bgsm);
    const float afterFirst = edm->getCharacterDataByIndex(villagerIdx).health;
    BOOST_CHECK_LT(afterFirst, startHealth);
    BOOST_CHECK_GE(afterFirst, startHealth - hitDamage - 0.01f);

    bgsm->prepareForStateTransition();
    forceFarTiers(*bgsm);
    runFarSecond(*bgsm);
    const float afterPrepare = edm->getCharacterDataByIndex(villagerIdx).health;
    BOOST_CHECK_LT(afterPrepare, afterFirst);
    BOOST_CHECK_GE(afterPrepare, afterFirst - hitDamage - 0.01f);

    bgsm->clean();
    BOOST_REQUIRE(bgsm->init());
    forceFarTiers(*bgsm);
    runFarSecond(*bgsm);
    const float afterClean = edm->getCharacterDataByIndex(villagerIdx).health;
    BOOST_CHECK_LT(afterClean, afterPrepare);
    BOOST_CHECK_GE(afterClean, afterPrepare - hitDamage - 0.01f);

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseEncounterResolvesAfterClosingMove) {
    initEncounterManagers();

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1800.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    pinFightMemory(*edm, monsterIdx);
    pinFightMemory(*edm, villagerIdx);
    pinMoveSpeed(*edm, villagerIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float startGap = (edm->getTransform(monster).position -
        edm->getTransform(villager).position)
                               .length();
    BOOST_REQUIRE_GT(startGap, Behaviors::HOSTILE_ENGAGE_RANGE);
    const float villagerHealth = edm->getCharacterDataByIndex(villagerIdx).health;
    runFarSecond(*bgsm);

    const float endGap = (edm->getTransform(monster).position -
        edm->getTransform(villager).position)
                             .length();
    BOOST_CHECK_LT(endGap, startGap);
    BOOST_CHECK_LE(endGap, Behaviors::HOSTILE_ENGAGE_RANGE);
    BOOST_CHECK_LT(edm->getCharacterDataByIndex(villagerIdx).health, villagerHealth);

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestThreadedCoarseEncounterCommitsOneHit) {
    initEncounterManagers();

    constexpr size_t kThreadedWorkload = 100;
    primeBackgroundThreadingDecision(kThreadedWorkload);

    std::vector<EntityHandle> guards;
    guards.reserve(kThreadedWorkload - 2);
    for (size_t i = 0; i < kThreadedWorkload - 2; ++i) {
        EntityHandle guard = VoidLight::spawnNpc(
            Vector2D(2200.0f, static_cast<float>(i) * 8.0f), "Human", "Guard");
        BOOST_REQUIRE(guard.isValid());
        pinMoveSpeed(*edm, edm->getIndex(guard), 0.0f);
        guards.push_back(guard);
    }

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1500.0f, 0.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1600.0f, 0.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm->getIndex(monster);
    const size_t villagerIdx = edm->getIndex(villager);
    pinFightMemory(*edm, monsterIdx);
    pinFightMemory(*edm, villagerIdx);
    pinMoveSpeed(*edm, monsterIdx, 0.0f);
    pinMoveSpeed(*edm, villagerIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float villagerHealth = edm->getCharacterDataByIndex(villagerIdx).health;
    const float monsterHealth = edm->getCharacterDataByIndex(monsterIdx).health;
    runFarSecond(*bgsm);

    BOOST_CHECK(bgsm->getPerfStats().lastWasThreaded);
    BOOST_CHECK_LT(edm->getCharacterDataByIndex(villagerIdx).health, villagerHealth);
    BOOST_CHECK(approxEqual(edm->getCharacterDataByIndex(monsterIdx).health, monsterHealth));
    BOOST_CHECK(!edm->hasKnockback(villagerIdx));

    cleanEncounterManagers();
    edm->destroyEntity(monster);
    edm->destroyEntity(villager);
    for (const EntityHandle& guard : guards) {
        edm->destroyEntity(guard);
    }
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHungryWolfCoarseClosesOnDeer) {
    initEncounterManagers();

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->isTrackedActor(wolfIdx));
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 1.0f);
    pinMoveSpeed(*edm, deerIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float startDist = Vector2D::distance(
        edm->getTransform(wolf).position, edm->getTransform(deer).position);
    BOOST_REQUIRE_GT(startDist, 40.0f);
    BOOST_REQUIRE_LE(startDist, Behaviors::HOSTILE_ENGAGE_RANGE);

    runFarSecond(*bgsm);

    const float endDist = Vector2D::distance(
        edm->getTransform(wolf).position, edm->getTransform(deer).position);
    BOOST_CHECK_LT(endDist, startDist);

    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHuntCommitDropsWolfPressure) {
    initEncounterManagers();

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 1.0f);
    pinMoveSpeed(*edm, wolfIdx, 0.0f);
    pinMoveSpeed(*edm, deerIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float deerHealth = edm->getCharacterDataByIndex(deerIdx).health;
    runFarSecond(*bgsm);

    BOOST_CHECK_LT(edm->getCharacterDataByIndex(deerIdx).health, deerHealth);
    BOOST_CHECK_EQUAL(edm->getNpcNeedPressure(wolfIdx), 0.0f);

    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestSatedWolfDoesNotCoarseHuntDeer) {
    initEncounterManagers();

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 0.0f);
    pinMoveSpeed(*edm, wolfIdx, 0.0f);
    pinMoveSpeed(*edm, deerIdx, 0.0f);

    forceFarTiers(*bgsm);
    const float deerHealth = edm->getCharacterDataByIndex(deerIdx).health;
    runFarSecond(*bgsm);

    BOOST_CHECK_EQUAL(edm->getCharacterDataByIndex(deerIdx).health, deerHealth);

    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHuntReadyFleeingWolfDoesNotCloseOnDeer) {
    initEncounterManagers();

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->isTrackedActor(wolfIdx));
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 1.0f);
    pinMoveSpeed(*edm, deerIdx, 0.0f);

    auto& memory = edm->getMemoryData(wolfIdx);
    memory.personality.loyalty = 0.5f;
    memory.personality.bravery = 0.0f;
    memory.personality.aggression = 0.5f;
    memory.emotions.fear = 1.0f;
    memory.emotions.aggression = 0.0f;
    memory.selectorCooldown = Behaviors::SELECTOR_COOLDOWN_SECONDS;

    AIManager::Instance().assignBehavior(wolf, "Flee");
    const BehaviorConfigRef wolfRef = edm->getBehaviorConfigRef(wolfIdx);
    BOOST_REQUIRE(wolfRef.type == BehaviorType::Flee);
    VoidLight::FleeStateData& flee = edm->getFleeState(wolfRef.index);
    flee.hasValidThreat = true;
    flee.lastThreatPosition = edm->getTransform(deer).position;
    flee.isFleeing = true;

    forceFarTiers(*bgsm);
    const float startDist = Vector2D::distance(
        edm->getTransform(wolf).position, edm->getTransform(deer).position);
    BOOST_REQUIRE_GT(startDist, 40.0f);
    BOOST_REQUIRE_LE(startDist, Behaviors::HOSTILE_ENGAGE_RANGE);
    const float startX = edm->getTransform(wolf).position.getX();

    runFarSecond(*bgsm);

    const float endDist = Vector2D::distance(
        edm->getTransform(wolf).position, edm->getTransform(deer).position);
    BOOST_CHECK_GT(endDist, startDist);
    BOOST_CHECK_LT(edm->getTransform(wolf).position.getX(), startX);
    BOOST_CHECK_EQUAL(static_cast<int>(edm->getBehaviorConfigRef(wolfIdx).type),
        static_cast<int>(BehaviorType::Flee));

    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestNonPredatorAnimalHasNoNeedOnCoarseStep) {
    initEncounterManagers();

    ActorIdentitySpec deerSpec{};
    EntityHandle deer = edm->createAnimal(Vector2D(1500.0f, 0.0f), "Deer", "Adult",
        Sex::Unknown, 0xFF, deerSpec);
    BOOST_REQUIRE(deer.isValid());
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->isTrackedActor(deerIdx));
    BOOST_REQUIRE(!edm->hasNpcNeed(deerIdx));

    forceFarTiers(*bgsm);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm->getHotData(deer).tier),
        static_cast<int>(SimulationTier::Hibernated));
    for (int i = 0; i < 3; ++i) {
        runFarSecond(*bgsm);
    }

    BOOST_CHECK(!edm->hasNpcNeed(deerIdx));
    BOOST_CHECK_EQUAL(edm->getNpcNeedPressure(deerIdx), 0.0f);
    BOOST_CHECK(edm->getBehaviorConfigRef(deerIdx).type != BehaviorType::Forage);

    cleanEncounterManagers();
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoarseHungryWolfConsumesFreshDeerDeath) {
    initEncounterManagers();

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 1.0f);
    pinMoveSpeed(*edm, wolfIdx, 0.0f);
    const size_t droppedBefore = edm->getEntityCount(EntityKind::DroppedItem);

    Player player;
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, deer, 10000.0f);
    EventManager::Instance().dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm->processDestructionQueue();
    BOOST_REQUIRE(!edm->deathRecords().empty());

    forceFarTiers(*bgsm);
    runFarSecond(*bgsm);

    BOOST_CHECK_EQUAL(edm->getNpcNeedPressure(wolfIdx), 0.0f);
    BOOST_CHECK_EQUAL(edm->getEntityCount(EntityKind::DroppedItem), droppedBefore);

    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestTwoCoarseHungryWolvesConsumeOneDeerDeath) {
    initEncounterManagers();

    constexpr size_t kThreadedWorkload = 100;
    primeBackgroundThreadingDecision(kThreadedWorkload);

    std::vector<EntityHandle> guards;
    guards.reserve(kThreadedWorkload - 2);
    for (size_t i = 0; i < kThreadedWorkload - 2; ++i) {
        EntityHandle guard = VoidLight::spawnNpc(
            Vector2D(2200.0f, static_cast<float>(i) * 8.0f), "Human", "Guard");
        BOOST_REQUIRE(guard.isValid());
        pinMoveSpeed(*edm, edm->getIndex(guard), 0.0f);
        guards.push_back(guard);
    }

    EntityHandle wolfA = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle wolfB = VoidLight::spawnAnimal(Vector2D(1550.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1600.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolfA.isValid());
    BOOST_REQUIRE(wolfB.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfAIdx = edm->getIndex(wolfA);
    const size_t wolfBIdx = edm->getIndex(wolfB);
    BOOST_REQUIRE(edm->hasNpcNeed(wolfAIdx));
    BOOST_REQUIRE(edm->hasNpcNeed(wolfBIdx));
    edm->setNpcNeedPressure(wolfAIdx, 1.0f);
    edm->setNpcNeedPressure(wolfBIdx, 1.0f);
    pinMoveSpeed(*edm, wolfAIdx, 0.0f);
    pinMoveSpeed(*edm, wolfBIdx, 0.0f);
    const size_t droppedBefore = edm->getEntityCount(EntityKind::DroppedItem);

    Player player;
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, deer, 10000.0f);
    EventManager::Instance().dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm->processDestructionQueue();
    BOOST_REQUIRE(!edm->deathRecords().empty());

    forceFarTiers(*bgsm);
    runFarSecond(*bgsm);

    BOOST_CHECK(bgsm->getPerfStats().lastWasThreaded);
    const float pressureA = edm->getNpcNeedPressure(wolfAIdx);
    const float pressureB = edm->getNpcNeedPressure(wolfBIdx);
    const bool aSated = pressureA == 0.0f;
    const bool bSated = pressureB == 0.0f;
    BOOST_CHECK(aSated != bSated);
    if (aSated) {
        BOOST_CHECK_GE(pressureB, Behaviors::FORAGE_ENTER_THRESHOLD);
    } else {
        BOOST_CHECK_GE(pressureA, Behaviors::FORAGE_ENTER_THRESHOLD);
    }
    BOOST_CHECK(edm->deathRecords().empty());
    BOOST_CHECK_EQUAL(edm->getEntityCount(EntityKind::DroppedItem), droppedBefore);

    cleanEncounterManagers();
    edm->destroyEntity(wolfA);
    edm->destroyEntity(wolfB);
    for (const EntityHandle& guard : guards) {
        edm->destroyEntity(guard);
    }
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(SeasonHerdTests, BackgroundSimManagerTestFixture)

BOOST_AUTO_TEST_CASE(SeasonHerdCoarseAdultMovesWithoutPath) {
    initEncounterManagers();
    GameTimeManager::Instance().setGameDay(31);

    const Vector2D spawn(1500.0f, 0.0f);
    const Vector2D summerHome(1756.0f, 0.0f);
    ActorIdentitySpec adultSpec{};
    EntityHandle adult = edm->createAnimal(spawn, "Deer", "Adult", Sex::Unknown, 0xFF, adultSpec);
    BOOST_REQUIRE(adult.isValid());
    const size_t adultIdx = edm->getIndex(adult);
    BOOST_REQUIRE(edm->isTrackedActor(adultIdx));

    forceFarTiers(*bgsm);
    AIManager::Instance().publishCoarseFrameCaches();
    BOOST_CHECK(AIManager::Instance().getPublishedSeason() == Season::Summer);

    const float startDist = Vector2D::distance(edm->getTransform(adult).position, summerHome);
    bool closed = false;
    for (int i = 0; i < 8 && !closed; ++i) {
        runFarSecond(*bgsm);
        BOOST_CHECK(!edm->getPathData(adultIdx).hasPath);
        BOOST_CHECK_EQUAL(edm->getPathData(adultIdx).pathRequestPending.load(), 0);
        closed = Vector2D::distance(edm->getTransform(adult).position, summerHome) < startDist;
    }
    BOOST_CHECK(closed);

    GameTimeManager::Instance().setGameDay(1);
    cleanEncounterManagers();
    edm->destroyEntity(adult);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(SeasonHerdCoarseMissingRowCoasts) {
    initEncounterManagers();
    GameTimeManager::Instance().setGameDay(31);

    const Vector2D pupSpawn(1500.0f, 0.0f);
    ActorIdentitySpec pupSpec{};
    EntityHandle pup = edm->createAnimal(pupSpawn, "Deer", "Pup", Sex::Unknown, 0xFF, pupSpec);
    BOOST_REQUIRE(pup.isValid());
    const size_t pupIdx = edm->getIndex(pup);
    BOOST_REQUIRE(edm->isTrackedActor(pupIdx));

    forceFarTiers(*bgsm);
    bool wandered = false;
    for (int i = 0; i < 8; ++i) {
        runFarSecond(*bgsm);
        if (edm->getBehaviorConfigRef(pupIdx).type == BehaviorType::Wander) {
            wandered = true;
            break;
        }
    }
    BOOST_REQUIRE(wandered);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(pupIdx, Season::Summer));
    BOOST_CHECK(!edm->getPathData(pupIdx).hasPath);
    BOOST_CHECK_EQUAL(edm->getPathData(pupIdx).pathRequestPending.load(), 0);

    GameTimeManager::Instance().setGameDay(1);
    cleanEncounterManagers();
    edm->destroyEntity(pup);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(SeasonHerdHuntStillOutranks) {
    initEncounterManagers();
    GameTimeManager::Instance().setGameDay(31);

    EntityHandle wolf = VoidLight::spawnAnimal(Vector2D(1500.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm->createAnimal(Vector2D(1420.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm->getIndex(wolf);
    const size_t deerIdx = edm->getIndex(deer);
    BOOST_REQUIRE(edm->hasNpcNeed(wolfIdx));
    edm->setNpcNeedPressure(wolfIdx, 1.0f);
    pinMoveSpeed(*edm, deerIdx, 0.0f);

    forceFarTiers(*bgsm);
    AIManager::Instance().publishCoarseFrameCaches();
    const float startDist = Vector2D::distance(
        edm->getTransform(wolf).position, edm->getTransform(deer).position);
    BOOST_REQUIRE_GT(startDist, 40.0f);
    BOOST_REQUIRE_LE(startDist, Behaviors::HOSTILE_ENGAGE_RANGE);
    const float startHome = Vector2D::distance(
        edm->getTransform(wolf).position, Vector2D(1756.0f, 0.0f));

    runFarSecond(*bgsm);

    const float endDist = Vector2D::distance(
        edm->getTransform(wolf).position, edm->getTransform(deer).position);
    BOOST_CHECK_LT(endDist, startDist);
    BOOST_CHECK_GE(Vector2D::distance(edm->getTransform(wolf).position, Vector2D(1756.0f, 0.0f)),
        startHome - 1.0f);

    GameTimeManager::Instance().setGameDay(1);
    cleanEncounterManagers();
    edm->destroyEntity(wolf);
    edm->destroyEntity(deer);
    edm->processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()
