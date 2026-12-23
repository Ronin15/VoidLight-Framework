/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

/**
 * @file AIManagerEDMIntegrationTests.cpp
 * @brief Tests for AIManager's integration with EntityDataManager
 *
 * These tests verify AI Manager-specific EDM integration:
 * - Sparse behavior vector (m_behaviorsByEdmIndex) management
 * - EDM index caching in EntityStorage
 * - Batch processing using EDM indices
 * - State transition cleanup of AI-specific data
 *
 * NOTE: Handle generation, slot reuse, and tier management are tested
 * in EntityDataManagerTests.cpp - these tests focus on AI Manager's
 * specific use of EDM data.
 */

#define BOOST_TEST_MODULE AIManagerEDMIntegrationTests
#include <boost/test/unit_test.hpp>

#include "core/ThreadSystem.hpp"
#include "ai/AICommandBus.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "collisions/CollisionBody.hpp"
#include "entities/Player.hpp"
#include "events/EntityEvents.hpp"
#include "events/ResourceChangeEvent.hpp"
#include "events/StanceChangedEvent.hpp"
#include "events/WeatherEvent.hpp"
#include "controllers/world/WeatherController.hpp"
#include "managers/AIManager.hpp"
#include "managers/SaveGameManager.hpp"
#include "world/WorldPopulation.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

struct ThreadSystemFixture {
    ThreadSystemFixture() {
        if (!VoidLight::ThreadSystem::Instance().init()) {
            throw std::runtime_error("Failed to initialize ThreadSystem for AIManager EDM tests");
        }
    }
    ~ThreadSystemFixture() {
        VoidLight::ThreadSystem::Instance().clean();
    }
};
BOOST_GLOBAL_FIXTURE(ThreadSystemFixture);

// Test helper for data-driven NPCs (NPCs are purely data, no Entity class)
class AITestNPC {
public:
    explicit AITestNPC(const Vector2D& pos = Vector2D(0, 0)) {
        auto& edm = EntityDataManager::Instance();
        m_handle = edm.createNPCWithRaceClass(pos, "Human", "Guard");
        m_initialPosition = pos;
    }

    static std::shared_ptr<AITestNPC> create(const Vector2D& pos = Vector2D(0, 0)) {
        return std::make_shared<AITestNPC>(pos);
    }

    [[nodiscard]] EntityHandle getHandle() const { return m_handle; }

    // Check if position changed in EDM (AIManager writes directly to EDM)
    [[nodiscard]] bool hasPositionChanged() const {
        if (!m_handle.isValid()) return false;

        auto& edm = EntityDataManager::Instance();
        size_t index = edm.getIndex(m_handle);
        if (index == SIZE_MAX) return false;

        auto& transform = edm.getTransformByIndex(index);
        return (transform.position - m_initialPosition).length() > 0.01f ||
            transform.velocity.length() > 0.01f;
    }

    void resetInitialPosition() {
        if (m_handle.isValid()) {
            auto& edm = EntityDataManager::Instance();
            size_t index = edm.getIndex(m_handle);
            if (index != SIZE_MAX) {
                m_initialPosition = edm.getTransformByIndex(index).position;
            }
        }
    }

private:
    EntityHandle m_handle;
    Vector2D m_initialPosition;
};

// Test fixture that initializes all required managers
struct AIManagerEDMFixture {
    AIManagerEDMFixture() {
        BOOST_REQUIRE(GameTimeManager::Instance().init());
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(AIManager::Instance().init());
        BOOST_REQUIRE(BackgroundSimulationManager::Instance().init());
    }

    ~AIManagerEDMFixture() {
        BackgroundSimulationManager::Instance().clean();
        AIManager::Instance().clean();
        EventManager::Instance().clean();
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        EntityDataManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
    }
};

// ============================================================================
// SPARSE BEHAVIOR VECTOR TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(SparseBehaviorVectorTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestBehaviorAssignmentCreatesEdmIndexMapping) {
    // Create entity and get its EDM index
    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    EntityHandle handle = entity->getHandle();
    BOOST_REQUIRE(handle.isValid());

    size_t edmIndex = EntityDataManager::Instance().getIndex(handle);
    BOOST_REQUIRE(edmIndex != SIZE_MAX);

    // Assign behavior using data-oriented API
    AIManager::Instance().assignBehavior(handle, "Idle");

    // Verify behavior is assigned
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));
}

BOOST_AUTO_TEST_CASE(TestRangedAttackCommitFailureQueuesBehaviorOwnedReset) {
    auto& edm = EntityDataManager::Instance();
    auto& rtm = ResourceTemplateManager::Instance();
    auto& aiMgr = AIManager::Instance();
    VoidLight::AICommandBus::Instance().clearAll();

    auto attacker = AITestNPC::create(Vector2D(100.0f, 100.0f));
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    aiMgr.unassignBehavior(attackerHandle);
    aiMgr.assignBehavior(attackerHandle, "Attack");
    BOOST_REQUIRE(aiMgr.hasBehavior(attackerHandle));
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    const auto bow = rtm.getHandleById("bow");
    BOOST_REQUIRE(bow.isValid());
    auto& charData = edm.getCharacterDataByIndex(attackerIdx);
    BOOST_REQUIRE(charData.hasInventory());
    BOOST_REQUIRE(edm.addToInventory(charData.inventoryIndex, bow, 1));
    BOOST_REQUIRE(edm.equipCharacterItem(attackerHandle, bow));

    auto& attackState = edm.getAttackState(ref.index);
    attackState.currentState = 4;
    attackState.stateChangeTimer = 0.0f;
    attackState.canAttack = false;
    attackState.lastAttackHit = true;

    VoidLight::AICommandBus::Instance().enqueueRangedAttack(
        attackerHandle, attackerIdx, Vector2D(100.0f, 100.0f),
        Vector2D(140.0f, 100.0f), 10.0f, 160.0f, 180.0f);

    aiMgr.update(0.0f);
    BOOST_CHECK_EQUAL(static_cast<int>(attackState.currentState), 4);

    aiMgr.update(0.0f);
    BOOST_CHECK_EQUAL(static_cast<int>(attackState.currentState), 0);
    BOOST_CHECK(attackState.canAttack);
    BOOST_CHECK(!attackState.lastAttackHit);
}

BOOST_AUTO_TEST_CASE(TestSparseBehaviorVectorHandlesGaps) {
    // Create entities at different positions (will get different EDM indices)
    // Note: NPCs created via createNPCWithRaceClass auto-register with their
    // class's suggestedBehavior (e.g., "Guard"), so we must unassign first
    std::vector<std::shared_ptr<AITestNPC>> entities;
    std::vector<EntityHandle> handles;

    for (int i = 0; i < 10; ++i) {
        auto entity = AITestNPC::create(Vector2D(i * 100.0f, 0.0f));
        entities.push_back(entity);
        handles.push_back(entity->getHandle());
        // Unassign auto-registered behavior to start with clean slate
        AIManager::Instance().unassignBehavior(entity->getHandle());
    }

    // Assign behaviors to only odd-indexed entities (creates gaps)
    for (size_t i = 1; i < handles.size(); i += 2) {
        AIManager::Instance().assignBehavior(handles[i], "Wander");
    }

    // Verify correct entities have behaviors
    for (size_t i = 0; i < handles.size(); ++i) {
        bool shouldHaveBehavior = (i % 2 == 1);
        BOOST_CHECK_EQUAL(AIManager::Instance().hasBehavior(handles[i]), shouldHaveBehavior);
    }
}

BOOST_AUTO_TEST_CASE(TestBehaviorUnassignmentClearsSparseBehavior) {
    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    EntityHandle handle = entity->getHandle();

    // Assign then unassign
    AIManager::Instance().assignBehavior(handle, "Chase");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    AIManager::Instance().unassignBehavior(handle);
    BOOST_CHECK(!AIManager::Instance().hasBehavior(handle));
}

BOOST_AUTO_TEST_CASE(TestBehaviorReassignmentUpdatesSparseBehavior) {
    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    EntityHandle handle = entity->getHandle();

    // Assign, unassign, then reassign
    AIManager::Instance().assignBehavior(handle, "Patrol");
    AIManager::Instance().unassignBehavior(handle);
    AIManager::Instance().assignBehavior(handle, "Guard");

    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// COMBAT EVENT ROUTING TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(CombatEventRoutingTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestEventManagerCombatHandlerMutatesPlayerHealth) {
    auto& edm = EntityDataManager::Instance();
    EntityHandle playerHandle = edm.registerPlayer(9001, Vector2D(100.0f, 100.0f));
    BOOST_REQUIRE(playerHandle.isValid());

    auto& playerData = edm.getCharacterData(playerHandle);
    playerData.maxHealth = 100.0f;
    playerData.health = 100.0f;
    playerData.mass = 1.0f;

    auto damageEvent = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent,
        EntityHandle{},
        playerHandle,
        25.0f,
        Vector2D(5.0f, 0.0f));

    EventData data;
    data.typeId = EventTypeId::Combat;
    data.setActive(true);
    data.event = damageEvent;

    EventManager::Instance().dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);

    BOOST_CHECK_CLOSE(edm.getCharacterData(playerHandle).health, 75.0f, 0.01f);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// BATCH PROCESSING WITH EDM INDICES TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(BatchProcessingEDMTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestBatchProcessingWritesToEDMTransform) {
    // Create entity and assign behavior
    auto entity = AITestNPC::create(Vector2D(500.0f, 500.0f));
    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Wander");

    // Get EDM index
    auto& edm = EntityDataManager::Instance();
    size_t index = edm.getIndex(handle);
    BOOST_REQUIRE(index != SIZE_MAX);

    // Verify entity is registered with EDM and has behavior
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Verify the entity's transform is accessible via EDM
    auto& transform = edm.getTransformByIndex(index);
    BOOST_CHECK_CLOSE(transform.position.getX(), 500.0f, 0.01f);
    BOOST_CHECK_CLOSE(transform.position.getY(), 500.0f, 0.01f);

    // Note: Actual batch processing depends on tier updates and threading
    // which is tested more thoroughly in AIScalingBenchmark and ThreadSafeAIManagerTests
}

BOOST_AUTO_TEST_CASE(TestMultipleEntitiesProcessedViaBatch) {
    const size_t ENTITY_COUNT = 50;
    std::vector<std::shared_ptr<AITestNPC>> entities;
    std::vector<EntityHandle> handles;

    // Create and assign behaviors to many entities
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        auto entity = AITestNPC::create(Vector2D(100.0f + i * 50.0f, 100.0f));
        // Alternate between different behavior types to test variety
        const char* behaviorName = (i % 3 == 0) ? "Wander" : (i % 3 == 1) ? "Idle"
                                                                          : "Patrol";
        AIManager::Instance().assignBehavior(entity->getHandle(), behaviorName);
        entities.push_back(entity);
        handles.push_back(entity->getHandle());
    }

    // Verify all entities are registered with behaviors
    auto& edm = EntityDataManager::Instance();
    size_t registeredCount = 0;
    for (const auto& handle : handles) {
        if (AIManager::Instance().hasBehavior(handle)) {
            size_t index = edm.getIndex(handle);
            if (index != SIZE_MAX) {
                registeredCount++;
            }
        }
    }

    // All entities should be registered with behaviors and have EDM indices
    BOOST_CHECK_EQUAL(registeredCount, ENTITY_COUNT);

    // Note: Actual batch processing execution is tested in AIScalingBenchmark
    // and ThreadSafeAIManagerTests which properly set up threading and tiers
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// STATE TRANSITION TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(StateTransitionTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestPrepareForStateTransitionClearsAIData) {
    // Create entities with behaviors
    std::vector<std::shared_ptr<AITestNPC>> entities;
    for (int i = 0; i < 10; ++i) {
        auto entity = AITestNPC::create(Vector2D(i * 100.0f, 0.0f));
        AIManager::Instance().assignBehavior(entity->getHandle(), "Idle");
        entities.push_back(entity);
    }

    // Verify behaviors exist
    for (const auto& entity : entities) {
        BOOST_CHECK(AIManager::Instance().hasBehavior(entity->getHandle()));
    }

    // Trigger state transition
    AIManager::Instance().prepareForStateTransition();

    // Verify all AI data is cleared (behaviors should no longer exist)
    for (const auto& entity : entities) {
        BOOST_CHECK(!AIManager::Instance().hasBehavior(entity->getHandle()));
    }
}

BOOST_AUTO_TEST_CASE(TestStateTransitionWhileBatchProcessing) {
    // Create many entities to ensure batch processing is used
    std::vector<std::shared_ptr<AITestNPC>> entities;
    for (int i = 0; i < 100; ++i) {
        auto entity = AITestNPC::create(Vector2D(i * 50.0f, 100.0f));
        AIManager::Instance().assignBehavior(entity->getHandle(), "Wander");
        entities.push_back(entity);
    }

    // Set world bounds and trigger tier update
    CollisionManager::Instance().setWorldBounds(0, 0, 10000.0f, 10000.0f);
    BackgroundSimulationManager::Instance().update(Vector2D(500.0f, 500.0f), 0.016f);

    // Start an update (may trigger batch processing)
    AIManager::Instance().update(0.016f);

    // Immediately request state transition
    AIManager::Instance().prepareForStateTransition();

    // Should not crash and all data should be cleared
    for (const auto& entity : entities) {
        BOOST_CHECK(!AIManager::Instance().hasBehavior(entity->getHandle()));
    }
}

BOOST_AUTO_TEST_CASE(TestAIManagerReinitAfterStateTransition) {
    // Create entity and assign behavior
    auto entity1 = AITestNPC::create(Vector2D(100.0f, 100.0f));
    AIManager::Instance().assignBehavior(entity1->getHandle(), "Chase");
    BOOST_CHECK(AIManager::Instance().hasBehavior(entity1->getHandle()));

    // State transition clears everything
    AIManager::Instance().prepareForStateTransition();
    EntityDataManager::Instance().prepareForStateTransition();

    // Create new entity after transition
    auto entity2 = AITestNPC::create(Vector2D(200.0f, 200.0f));
    AIManager::Instance().assignBehavior(entity2->getHandle(), "Flee");

    // New entity should have behavior
    BOOST_CHECK(AIManager::Instance().hasBehavior(entity2->getHandle()));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// EDM INDEX CACHING TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(EDMIndexCachingTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestEdmIndexCachedOnBehaviorAssignment) {
    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    EntityHandle handle = entity->getHandle();

    size_t expectedIndex = EntityDataManager::Instance().getIndex(handle);
    BOOST_REQUIRE(expectedIndex != SIZE_MAX);

    // Assign behavior
    AIManager::Instance().assignBehavior(handle, "Guard");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // The index should be cached internally (verified indirectly via successful batch processing)
}

BOOST_AUTO_TEST_CASE(TestEntityDestructionDoesNotAffectOtherEntities) {
    // Create multiple entities
    auto entity1 = AITestNPC::create(Vector2D(100.0f, 100.0f));
    auto entity2 = AITestNPC::create(Vector2D(200.0f, 200.0f));
    auto entity3 = AITestNPC::create(Vector2D(300.0f, 300.0f));

    EntityHandle handle1 = entity1->getHandle();
    EntityHandle handle2 = entity2->getHandle();
    EntityHandle handle3 = entity3->getHandle();

    // Assign behaviors to all
    AIManager::Instance().assignBehavior(handle1, "Follow");
    AIManager::Instance().assignBehavior(handle2, "Attack");
    AIManager::Instance().assignBehavior(handle3, "Patrol");

    // Unassign middle entity's behavior
    AIManager::Instance().unassignBehavior(handle2);

    // Other entities should still have behaviors
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle1));
    BOOST_CHECK(!AIManager::Instance().hasBehavior(handle2));
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle3));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// BEHAVIOR DATA-DRIVEN TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(BehaviorDataDrivenTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestMultipleEntitiesShareBehaviorType) {
    auto entity1 = AITestNPC::create(Vector2D(100.0f, 100.0f));
    auto entity2 = AITestNPC::create(Vector2D(200.0f, 200.0f));

    AIManager::Instance().assignBehavior(entity1->getHandle(), "Wander");
    AIManager::Instance().assignBehavior(entity2->getHandle(), "Wander");

    // Both should have behaviors (data-driven, not separate instances)
    BOOST_CHECK(AIManager::Instance().hasBehavior(entity1->getHandle()));
    BOOST_CHECK(AIManager::Instance().hasBehavior(entity2->getHandle()));

    // Unassigning one should not affect the other
    AIManager::Instance().unassignBehavior(entity1->getHandle());
    BOOST_CHECK(!AIManager::Instance().hasBehavior(entity1->getHandle()));
    BOOST_CHECK(AIManager::Instance().hasBehavior(entity2->getHandle()));
}

BOOST_AUTO_TEST_CASE(TestAllBehaviorTypesCanBeAssigned) {
    // Test all available behavior types
    const char* behaviorTypes[] = {"Idle", "Wander", "Chase", "Patrol", "Guard", "Attack", "Flee", "Follow", "Forage"};

    std::vector<std::shared_ptr<AITestNPC>> entities;
    std::vector<EntityHandle> handles;

    for (const char* behaviorName : behaviorTypes) {
        auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
        handles.push_back(entity->getHandle());
        entities.push_back(entity);

        // Assign behavior
        AIManager::Instance().assignBehavior(entity->getHandle(), behaviorName);
        BOOST_CHECK(AIManager::Instance().hasBehavior(entity->getHandle()));
    }

    // All entities should have their behaviors
    for (const auto& handle : handles) {
        BOOST_CHECK(AIManager::Instance().hasBehavior(handle));
    }
}

BOOST_AUTO_TEST_CASE(TestBehaviorSwitching) {
    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    EntityHandle handle = entity->getHandle();

    // Assign initial behavior
    AIManager::Instance().assignBehavior(handle, "Idle");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Switch to different behavior (unassign + reassign)
    AIManager::Instance().unassignBehavior(handle);
    AIManager::Instance().assignBehavior(handle, "Chase");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Switch again
    AIManager::Instance().unassignBehavior(handle);
    AIManager::Instance().assignBehavior(handle, "Flee");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));
}

BOOST_AUTO_TEST_CASE(TestAssignBehaviorSetsHomeRoleAndHomeConfig) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();

    auto named = AITestNPC::create(Vector2D(100.0f, 100.0f));
    const EntityHandle namedHandle = named->getHandle();
    const size_t namedIdx = edm.getIndex(namedHandle);
    BOOST_REQUIRE(namedIdx != SIZE_MAX);

    ai.assignBehavior(namedHandle, "Wander");
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(namedIdx).homeRole,
        static_cast<uint8_t>(BehaviorType::Wander));
    BOOST_CHECK(ai.getHomeConfig(namedIdx).type == BehaviorType::Wander);
    BOOST_CHECK(ai.homeWasDefaultConfig(namedIdx));

    auto preset = AITestNPC::create(Vector2D(150.0f, 100.0f));
    const EntityHandle presetHandle = preset->getHandle();
    const size_t presetIdx = edm.getIndex(presetHandle);
    BOOST_REQUIRE(presetIdx != SIZE_MAX);

    ai.assignBehavior(presetHandle, "SmallWander");
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(presetIdx).homeRole,
        static_cast<uint8_t>(BehaviorType::Wander));
    const auto home = ai.getHomeConfig(presetIdx);
    BOOST_CHECK(home.type == BehaviorType::Wander);
    BOOST_CHECK_CLOSE(home.params.wander.changeDirectionIntervalMin,
        VoidLight::WanderBehaviorConfig::createSmallWander().changeDirectionIntervalMin, 0.01f);
    BOOST_CHECK(!ai.homeWasDefaultConfig(presetIdx));

    auto explicitNpc = AITestNPC::create(Vector2D(200.0f, 100.0f));
    const EntityHandle explicitHandle = explicitNpc->getHandle();
    const size_t explicitIdx = edm.getIndex(explicitHandle);
    BOOST_REQUIRE(explicitIdx != SIZE_MAX);

    const auto idleConfig = VoidLight::IdleBehaviorConfig::createStationary();
    ai.assignBehavior(explicitHandle, VoidLight::BehaviorConfigData::makeIdle(idleConfig));
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(explicitIdx).homeRole,
        static_cast<uint8_t>(BehaviorType::Idle));
    BOOST_CHECK(ai.getHomeConfig(explicitIdx).type == BehaviorType::Idle);
    BOOST_CHECK_EQUAL(static_cast<int>(ai.getHomeConfig(explicitIdx).params.idle.mode),
        static_cast<int>(VoidLight::IdleBehaviorConfig::IdleMode::STATIONARY));
    BOOST_CHECK(!ai.homeWasDefaultConfig(explicitIdx));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// GUARD AND FACTION INDEX TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(GuardFactionIndexTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(GuardIndexPopulatedOnAssignment) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto guard = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = guard->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Unassign auto-assigned behavior, verify guard index is empty for this entity
    aiMgr.unassignBehavior(handle);
    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());

    // Assign Guard — should appear in guard index
    aiMgr.assignBehavior(handle, "Guard");
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) != results.end());
}

BOOST_AUTO_TEST_CASE(GuardIndexNotPopulatedForNonGuards) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = npc->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Assign non-Guard behavior
    aiMgr.unassignBehavior(handle);
    aiMgr.assignBehavior(handle, "Idle");

    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());
}

BOOST_AUTO_TEST_CASE(GuardIndexRemovedOnUnassign) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto guard = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = guard->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    aiMgr.unassignBehavior(handle);
    aiMgr.assignBehavior(handle, "Guard");

    // Verify present
    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_REQUIRE(std::find(results.begin(), results.end(), idx) != results.end());

    // Unassign — should be removed
    aiMgr.unassignBehavior(handle);
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());
}

BOOST_AUTO_TEST_CASE(GuardIndexRemovedOnUnregister) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto guard = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = guard->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Auto-assigned Guard from createNPCWithRaceClass — verify present
    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_REQUIRE(std::find(results.begin(), results.end(), idx) != results.end());

    // Unregister — should be removed
    aiMgr.unregisterEntity(handle);
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());
}

BOOST_AUTO_TEST_CASE(GuardRadiusFilterExcludesDistantGuards) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto near = AITestNPC::create(Vector2D(300.0f, 300.0f));
    auto far = AITestNPC::create(Vector2D(2000.0f, 2000.0f));

    // Both auto-assigned Guard from "Human"/"Guard" class
    size_t nearIdx = edm.getIndex(near->getHandle());
    size_t farIdx = edm.getIndex(far->getHandle());
    BOOST_REQUIRE(nearIdx != SIZE_MAX);
    BOOST_REQUIRE(farIdx != SIZE_MAX);

    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 500.0f, results, false);

    BOOST_CHECK(std::find(results.begin(), results.end(), nearIdx) != results.end());
    BOOST_CHECK(std::find(results.begin(), results.end(), farIdx) == results.end());
}

BOOST_AUTO_TEST_CASE(FactionIndexPopulatedOnAssignment) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = npc->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Read the faction assigned by createNPCWithRaceClass
    uint8_t faction = edm.getCharacterDataByIndex(idx).faction;

    // Should be in faction index after auto-assignment
    std::vector<size_t> results;
    aiMgr.scanAlliedInRadius(faction, Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) != results.end());

    // Should NOT be in a different faction's Allied scan (default Neutral off-diagonal)
    uint8_t otherFaction = (faction == 0) ? 1 : 0;
    results.clear();
    aiMgr.scanAlliedInRadius(otherFaction, Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());
}

BOOST_AUTO_TEST_CASE(FactionIndexRemovedOnUnassign) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = npc->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    uint8_t faction = edm.getCharacterDataByIndex(idx).faction;

    // Verify present
    std::vector<size_t> results;
    aiMgr.scanAlliedInRadius(faction, Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_REQUIRE(std::find(results.begin(), results.end(), idx) != results.end());

    // Unassign — should be removed from faction index
    aiMgr.unassignBehavior(handle);
    results.clear();
    aiMgr.scanAlliedInRadius(faction, Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());
}

BOOST_AUTO_TEST_CASE(FactionRadiusFilterExcludesDistantEntities) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto near = AITestNPC::create(Vector2D(300.0f, 300.0f));
    auto far = AITestNPC::create(Vector2D(2000.0f, 2000.0f));

    size_t nearIdx = edm.getIndex(near->getHandle());
    size_t farIdx = edm.getIndex(far->getHandle());
    BOOST_REQUIRE(nearIdx != SIZE_MAX);
    BOOST_REQUIRE(farIdx != SIZE_MAX);

    // Both should have same faction (same race/class)
    uint8_t faction = edm.getCharacterDataByIndex(nearIdx).faction;
    BOOST_REQUIRE(edm.getCharacterDataByIndex(farIdx).faction == faction);

    std::vector<size_t> results;
    aiMgr.scanAlliedInRadius(faction, Vector2D(300.0f, 300.0f), 500.0f, results, false);

    BOOST_CHECK(std::find(results.begin(), results.end(), nearIdx) != results.end());
    BOOST_CHECK(std::find(results.begin(), results.end(), farIdx) == results.end());
}

BOOST_AUTO_TEST_CASE(ScanHostileInRadiusReturnsOnlyHostileFactionMembers) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto self = AITestNPC::create(Vector2D(300.0f, 300.0f));
    auto hostile = AITestNPC::create(Vector2D(340.0f, 300.0f));
    auto farHostile = AITestNPC::create(Vector2D(2000.0f, 2000.0f));
    auto neutral = AITestNPC::create(Vector2D(360.0f, 300.0f));
    auto allied = AITestNPC::create(Vector2D(380.0f, 300.0f));
    const size_t selfIdx = edm.getIndex(self->getHandle());
    const size_t hostileIdx = edm.getIndex(hostile->getHandle());
    const size_t farHostileIdx = edm.getIndex(farHostile->getHandle());
    const size_t neutralIdx = edm.getIndex(neutral->getHandle());
    const size_t alliedIdx = edm.getIndex(allied->getHandle());
    BOOST_REQUIRE(selfIdx != SIZE_MAX);
    BOOST_REQUIRE(hostileIdx != SIZE_MAX);
    BOOST_REQUIRE(farHostileIdx != SIZE_MAX);
    BOOST_REQUIRE(neutralIdx != SIZE_MAX);
    BOOST_REQUIRE(alliedIdx != SIZE_MAX);

    edm.setFaction(self->getHandle(), 3);
    edm.setFaction(hostile->getHandle(), 4);
    edm.setFaction(farHostile->getHandle(), 4);
    edm.setFaction(neutral->getHandle(), 5);
    edm.setFaction(allied->getHandle(), 6);
    aiMgr.update(0.016f); // Commit queued faction changes into the faction index

    const Vector2D center(300.0f, 300.0f);
    std::vector<size_t> results;

    // No Hostile cell in the row: early return, empty result.
    BOOST_REQUIRE(!aiMgr.factionRowHasHostile(3));
    results.push_back(selfIdx); // Stale content must be cleared
    aiMgr.scanHostileInRadius(3, center, 1000.0f, results);
    BOOST_CHECK(results.empty());

    aiMgr.setStance(3, 4, FactionStance::Hostile);
    aiMgr.setStance(3, 6, FactionStance::Allied);
    aiMgr.scanHostileInRadius(3, center, 500.0f, results);
    BOOST_CHECK_EQUAL(results.size(), 1u);
    BOOST_CHECK(std::find(results.begin(), results.end(), hostileIdx) != results.end());
    BOOST_CHECK(std::find(results.begin(), results.end(), farHostileIdx) == results.end());
    BOOST_CHECK(std::find(results.begin(), results.end(), neutralIdx) == results.end());
    BOOST_CHECK(std::find(results.begin(), results.end(), alliedIdx) == results.end());
    BOOST_CHECK(std::find(results.begin(), results.end(), selfIdx) == results.end());

    // Directed: faction 4's row is still Neutral toward 3.
    aiMgr.scanHostileInRadius(4, center, 1000.0f, results);
    BOOST_CHECK(results.empty());

    // Out-of-range faction is a no-op.
    aiMgr.scanHostileInRadius(AIManager::MAX_FACTIONS, center, 1000.0f, results);
    BOOST_CHECK(results.empty());
}

BOOST_AUTO_TEST_CASE(LiveGridFactionScanMatchesLinearWalkOrder) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    // Create higher factions first so EDM index order differs from faction-index
    // emit order. Place the later, lower-faction hostiles in a higher grid cell
    // so an unsorted live query would emit a different first Hostile hit.
    const EntityHandle alliedHigh = edm.createNPCWithRaceClass(
        Vector2D(420.0f, 300.0f), "Human", "Guard", Sex::Unknown, 6);
    const EntityHandle hostileHigh = edm.createNPCWithRaceClass(
        Vector2D(300.0f, 300.0f), "Human", "Guard", Sex::Unknown, 5);
    const EntityHandle alliedLow = edm.createNPCWithRaceClass(
        Vector2D(280.0f, 300.0f), "Human", "Guard", Sex::Unknown, 2);
    const EntityHandle hostileLow = edm.createNPCWithRaceClass(
        Vector2D(430.0f, 300.0f), "Human", "Guard", Sex::Unknown, 4);
    const EntityHandle farHostile = edm.createNPCWithRaceClass(
        Vector2D(2000.0f, 2000.0f), "Human", "Guard", Sex::Unknown, 4);
    const EntityHandle neutral = edm.createNPCWithRaceClass(
        Vector2D(310.0f, 300.0f), "Human", "Guard", Sex::Unknown, 7);
    const EntityHandle self = edm.createNPCWithRaceClass(
        Vector2D(300.0f, 320.0f), "Human", "Guard", Sex::Unknown, 3);
    BOOST_REQUIRE(alliedHigh.isValid());
    BOOST_REQUIRE(hostileHigh.isValid());
    BOOST_REQUIRE(alliedLow.isValid());
    BOOST_REQUIRE(hostileLow.isValid());
    BOOST_REQUIRE(farHostile.isValid());
    BOOST_REQUIRE(neutral.isValid());
    BOOST_REQUIRE(self.isValid());

    const size_t alliedHighIdx = edm.getIndex(alliedHigh);
    const size_t hostileHighIdx = edm.getIndex(hostileHigh);
    const size_t alliedLowIdx = edm.getIndex(alliedLow);
    const size_t hostileLowIdx = edm.getIndex(hostileLow);
    const size_t farHostileIdx = edm.getIndex(farHostile);
    const size_t neutralIdx = edm.getIndex(neutral);
    const size_t selfIdx = edm.getIndex(self);
    BOOST_REQUIRE(alliedHighIdx != SIZE_MAX);
    BOOST_REQUIRE(hostileHighIdx != SIZE_MAX);
    BOOST_REQUIRE(alliedLowIdx != SIZE_MAX);
    BOOST_REQUIRE(hostileLowIdx != SIZE_MAX);
    BOOST_REQUIRE(farHostileIdx != SIZE_MAX);
    BOOST_REQUIRE(neutralIdx != SIZE_MAX);
    BOOST_REQUIRE(selfIdx != SIZE_MAX);

    aiMgr.setStance(3, 2, FactionStance::Allied);
    aiMgr.setStance(3, 6, FactionStance::Allied);
    aiMgr.setStance(3, 4, FactionStance::Hostile);
    aiMgr.setStance(3, 5, FactionStance::Hostile);

    const Vector2D center(300.0f, 300.0f);
    constexpr float radius = 250.0f;
    std::vector<size_t> linearAllied;
    std::vector<size_t> linearHostile;
    aiMgr.scanAlliedInRadius(3, center, radius, linearAllied, false);
    aiMgr.scanHostileInRadius(3, center, radius, linearHostile, false);

    BOOST_REQUIRE_EQUAL(linearAllied.size(), 3u);
    BOOST_CHECK_EQUAL(linearAllied[0], alliedLowIdx);
    BOOST_CHECK_EQUAL(linearAllied[1], selfIdx);
    BOOST_CHECK_EQUAL(linearAllied[2], alliedHighIdx);
    BOOST_REQUIRE_EQUAL(linearHostile.size(), 2u);
    BOOST_CHECK_EQUAL(linearHostile[0], hostileLowIdx);
    BOOST_CHECK_EQUAL(linearHostile[1], hostileHighIdx);
    BOOST_CHECK(std::find(linearHostile.begin(), linearHostile.end(), farHostileIdx) ==
        linearHostile.end());
    BOOST_CHECK(std::find(linearAllied.begin(), linearAllied.end(), neutralIdx) ==
        linearAllied.end());
    BOOST_CHECK(std::find(linearHostile.begin(), linearHostile.end(), alliedLowIdx) ==
        linearHostile.end());

    aiMgr.publishCoarseFrameCaches();

    std::vector<size_t> liveAllied;
    std::vector<size_t> liveHostile;
    aiMgr.scanAlliedInRadius(3, center, radius, liveAllied, false);
    aiMgr.scanHostileInRadius(3, center, radius, liveHostile, false);

    BOOST_REQUIRE_EQUAL(liveAllied.size(), linearAllied.size());
    BOOST_CHECK_EQUAL_COLLECTIONS(
        liveAllied.begin(), liveAllied.end(), linearAllied.begin(), linearAllied.end());
    BOOST_REQUIRE_EQUAL(liveHostile.size(), linearHostile.size());
    BOOST_CHECK_EQUAL_COLLECTIONS(
        liveHostile.begin(), liveHostile.end(), linearHostile.begin(), linearHostile.end());
    BOOST_REQUIRE(!liveHostile.empty());
    BOOST_CHECK_EQUAL(liveHostile.front(), linearHostile.front());
    BOOST_CHECK_EQUAL(liveHostile.front(), hostileLowIdx);
}

BOOST_AUTO_TEST_CASE(IndicesClearedOnStateTransition) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto guard = AITestNPC::create(Vector2D(300.0f, 300.0f));
    size_t idx = edm.getIndex(guard->getHandle());
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Verify guard is in indices
    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_REQUIRE(!results.empty());

    // State transition should clear all indices
    aiMgr.prepareForStateTransition();
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(results.empty());
}

BOOST_AUTO_TEST_CASE(BehaviorReassignmentUpdatesGuardIndex) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle handle = npc->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Auto-assigned Guard — should be in guard index
    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_REQUIRE(std::find(results.begin(), results.end(), idx) != results.end());

    // Reassign to Idle — should be removed from guard index
    aiMgr.assignBehavior(handle, "Idle");
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());

    // Reassign back to Guard — should be back in guard index
    aiMgr.assignBehavior(handle, "Guard");
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) != results.end());
}

BOOST_AUTO_TEST_CASE(RuntimeSwitchBehaviorUpdatesGuardQueries) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = AITestNPC::create(Vector2D(300.0f, 300.0f));
    size_t idx = edm.getIndex(npc->getHandle());
    BOOST_REQUIRE(idx != SIZE_MAX);

    std::vector<size_t> results;
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_REQUIRE(std::find(results.begin(), results.end(), idx) != results.end());

    // Runtime Attack must stick against selector home-restore: keep a Hostile
    // player in engage range so attackRaw stays 1 (Slice 7 holdAttack).
    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(320.0f, 300.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);
    edm.setFaction(npc->getHandle(), 1);
    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);

    Behaviors::switchBehavior(idx, BehaviorType::Attack);
    aiMgr.update(0.016f); // Commit queued transition
    BOOST_REQUIRE(edm.getBehaviorConfigRef(idx).type == BehaviorType::Attack);
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) == results.end());

    Behaviors::switchBehavior(idx, BehaviorType::Guard);
    aiMgr.update(0.016f); // Commit queued transition
    results.clear();
    aiMgr.scanGuardsInRadius(Vector2D(300.0f, 300.0f), 1000.0f, results, false);
    BOOST_CHECK(std::find(results.begin(), results.end(), idx) != results.end());
}

BOOST_AUTO_TEST_CASE(StaleHigherSequenceTransitionDoesNotSuppressValidTransition) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto original = AITestNPC::create(Vector2D(300.0f, 300.0f));
    EntityHandle staleHandle = original->getHandle();
    const size_t reusedIndex = edm.getIndex(staleHandle);
    BOOST_REQUIRE(reusedIndex != SIZE_MAX);

    aiMgr.assignBehavior(staleHandle, "Idle");
    BOOST_REQUIRE(edm.getBehaviorConfigRef(reusedIndex).type == BehaviorType::Idle);

    aiMgr.unregisterEntity(staleHandle);
    edm.destroyEntity(staleHandle);
    edm.processDestructionQueue();
    BOOST_REQUIRE(edm.getIndex(staleHandle) == SIZE_MAX);

    std::vector<std::shared_ptr<AITestNPC>> keepAlive;
    keepAlive.reserve(8);

    EntityHandle currentHandle{};
    bool slotReused = false;
    for (int i = 0; i < 8; ++i) {
        auto spawned = AITestNPC::create(Vector2D(400.0f + i * 10.0f, 300.0f));
        const size_t idx = edm.getIndex(spawned->getHandle());
        keepAlive.push_back(spawned);
        if (idx == reusedIndex) {
            currentHandle = spawned->getHandle();
            slotReused = true;
            break;
        }
    }
    BOOST_REQUIRE(slotReused);
    BOOST_REQUIRE(currentHandle.isValid());
    BOOST_REQUIRE(edm.getIndex(currentHandle) == reusedIndex);

    aiMgr.assignBehavior(currentHandle, "Idle");
    BOOST_REQUIRE(edm.getBehaviorConfigRef(reusedIndex).type == BehaviorType::Idle);

    // Keep Attack against selector home-restore for this commit check.
    auto player = std::make_shared<Player>();
    player->setPosition(edm.getTransformByIndex(reusedIndex).position + Vector2D(20.0f, 0.0f));
    aiMgr.setPlayerHandle(player->getHandle());
    edm.setFaction(currentHandle, 1);
    aiMgr.adjustPlayerStanding(player->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);

    // Valid transition first (older sequence): should still apply even if a stale
    // command with newer sequence is enqueued after it.
    Behaviors::switchBehavior(reusedIndex, BehaviorType::Attack);

    VoidLight::BehaviorConfigData staleConfig{};
    staleConfig.type = BehaviorType::Flee;
    VoidLight::AICommandBus::Instance().enqueueBehaviorTransition(
        staleHandle, reusedIndex, staleConfig);

    aiMgr.update(0.016f);
    BOOST_CHECK(edm.getBehaviorConfigRef(reusedIndex).type == BehaviorType::Attack);
}

BOOST_AUTO_TEST_CASE(StaleTransitionSuppressionStressLoop) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    aiMgr.setPlayerHandle(player->getHandle());

    for (int iter = 0; iter < 8; ++iter) {
        auto original = AITestNPC::create(Vector2D(300.0f + iter * 5.0f, 300.0f));
        EntityHandle staleHandle = original->getHandle();
        const size_t reusedIndex = edm.getIndex(staleHandle);
        BOOST_REQUIRE(reusedIndex != SIZE_MAX);

        aiMgr.assignBehavior(staleHandle, "Idle");
        BOOST_REQUIRE(edm.getBehaviorConfigRef(reusedIndex).type == BehaviorType::Idle);

        aiMgr.unregisterEntity(staleHandle);
        edm.destroyEntity(staleHandle);
        edm.processDestructionQueue();
        BOOST_REQUIRE(edm.getIndex(staleHandle) == SIZE_MAX);

        std::vector<std::shared_ptr<AITestNPC>> keepAlive;
        keepAlive.reserve(16);
        EntityHandle currentHandle{};
        bool slotReused = false;
        for (int i = 0; i < 16; ++i) {
            auto spawned = AITestNPC::create(Vector2D(420.0f + i * 10.0f, 320.0f + iter * 5.0f));
            keepAlive.push_back(spawned);
            if (edm.getIndex(spawned->getHandle()) == reusedIndex) {
                currentHandle = spawned->getHandle();
                slotReused = true;
                break;
            }
        }
        BOOST_REQUIRE(slotReused);

        aiMgr.assignBehavior(currentHandle, "Idle");
        BOOST_REQUIRE(edm.getBehaviorConfigRef(reusedIndex).type == BehaviorType::Idle);

        player->setPosition(edm.getTransformByIndex(reusedIndex).position + Vector2D(20.0f, 0.0f));
        edm.setFaction(currentHandle, 1);
        aiMgr.adjustPlayerStanding(player->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);

        Behaviors::switchBehavior(reusedIndex, BehaviorType::Attack);

        VoidLight::BehaviorConfigData staleConfig{};
        staleConfig.type = BehaviorType::Flee;
        VoidLight::AICommandBus::Instance().enqueueBehaviorTransition(
            staleHandle, reusedIndex, staleConfig);

        aiMgr.update(0.016f);
        BOOST_CHECK(edm.getBehaviorConfigRef(reusedIndex).type == BehaviorType::Attack);
    }
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// FACTION STANCE TABLE TESTS
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(FactionStanceTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestFactionStanceDefaultsSameAlliedOthersNeutral) {
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    int stanceEvents = 0;
    eventMgr.registerHandler(EventTypeId::StanceChanged,
        [&](const EventData&) { ++stanceEvents; });

    auto expectDefault = [&]() {
        for (uint8_t from = 0; from < AIManager::MAX_FACTIONS; ++from) {
            const bool monsterRow = from == kMonsterFactionId;
            BOOST_CHECK_EQUAL(aiMgr.factionRowHasHostile(from), monsterRow);
            for (uint8_t toward = 0; toward < AIManager::MAX_FACTIONS; ++toward) {
                FactionStance expected = FactionStance::Neutral;
                if (from == toward) {
                    expected = FactionStance::Allied;
                } else if (monsterRow && toward != kAnimalFactionId) {
                    expected = FactionStance::Hostile;
                }
                BOOST_CHECK(aiMgr.getStance(from, toward) == expected);
                BOOST_CHECK_EQUAL(aiMgr.isAlliedTo(from, toward),
                    expected == FactionStance::Allied);
                BOOST_CHECK_EQUAL(aiMgr.isHostileTo(from, toward),
                    expected == FactionStance::Hostile);
            }
        }
        BOOST_CHECK(!aiMgr.factionRowHasHostile(AIManager::MAX_FACTIONS));
    };

    expectDefault();

    aiMgr.setStance(kMonsterFactionId, 1, FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 1) == FactionStance::Neutral);
    BOOST_CHECK_EQUAL(stanceEvents, 1);

    aiMgr.resetFactionStances();
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 1) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(stanceEvents, 1);
    expectDefault();
}

BOOST_AUTO_TEST_CASE(TestFactionStanceSetGetAndBounds) {
    auto& aiMgr = AIManager::Instance();

    aiMgr.setStance(0, 1, FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(0, 1) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(1, 0) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.isHostileTo(0, 1));
    BOOST_CHECK(!aiMgr.isHostileTo(1, 0));
    BOOST_CHECK(aiMgr.factionRowHasHostile(0));
    BOOST_CHECK(!aiMgr.factionRowHasHostile(1));

    aiMgr.setStance(0, 1, FactionStance::Neutral);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(0));

    aiMgr.setStance(0, 1, FactionStance::Hostile);
    aiMgr.setStance(0, 2, FactionStance::Hostile);
    BOOST_CHECK(aiMgr.factionRowHasHostile(0));
    aiMgr.setStance(0, 1, FactionStance::Neutral);
    BOOST_CHECK(aiMgr.factionRowHasHostile(0));
    aiMgr.setStance(0, 2, FactionStance::Allied);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(0));

    aiMgr.setStance(0, 0, FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(0, 0) == FactionStance::Allied);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(0));

    BOOST_CHECK(aiMgr.getStance(AIManager::MAX_FACTIONS, 0) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(0, AIManager::MAX_FACTIONS) == FactionStance::Neutral);
    BOOST_CHECK(!aiMgr.isHostileTo(AIManager::MAX_FACTIONS, 1));
    BOOST_CHECK(!aiMgr.isAlliedTo(AIManager::MAX_FACTIONS, 1));
    BOOST_CHECK(!aiMgr.factionRowHasHostile(AIManager::MAX_FACTIONS));

    aiMgr.setStance(AIManager::MAX_FACTIONS, 1, FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(AIManager::MAX_FACTIONS, 1) == FactionStance::Neutral);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(AIManager::MAX_FACTIONS));

    aiMgr.setStance(2, 3, FactionStance::Allied);
    aiMgr.worsenStance(2, 3);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(2));
    aiMgr.worsenStance(2, 3);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.factionRowHasHostile(2));
    aiMgr.worsenStance(2, 3);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    aiMgr.setStance(2, 3, FactionStance::Neutral);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(2));
    aiMgr.worsenStance(2, 2);
    BOOST_CHECK(aiMgr.getStance(2, 2) == FactionStance::Allied);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(2));
}

BOOST_AUTO_TEST_CASE(TestFactionStanceResetsOnPrepareForStateTransition) {
    auto& aiMgr = AIManager::Instance();
    aiMgr.setStance(0, 1, FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.isHostileTo(0, 1));

    aiMgr.prepareForStateTransition();

    BOOST_CHECK(aiMgr.getStance(0, 1) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(0, 0) == FactionStance::Allied);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(0));
}

BOOST_AUTO_TEST_CASE(TestFactionStanceResetsOnResetBehaviors) {
    auto& aiMgr = AIManager::Instance();
    aiMgr.setStance(4, 5, FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.isHostileTo(4, 5));

    aiMgr.resetBehaviors();

    BOOST_CHECK(aiMgr.getStance(4, 5) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(4, 4) == FactionStance::Allied);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(4));
}

BOOST_AUTO_TEST_CASE(TestSetStanceNoOpDoesNotEmitAndRealChangeDoes) {
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    int stanceEvents = 0;
    uint8_t fromFaction = 255;
    uint8_t towardFaction = 255;
    FactionStance oldStance = FactionStance::Allied;
    FactionStance newStance = FactionStance::Allied;
    uint32_t settlementId = 99;
    bool towardPlayer = true;
    eventMgr.registerHandler(EventTypeId::StanceChanged,
        [&](const EventData& data) {
            const auto* event =
                dynamic_cast<const StanceChangedEvent*>(data.event.get());
            if (!event) {
                return;
            }
            ++stanceEvents;
            fromFaction = event->getFromFaction();
            towardFaction = event->getTowardFaction();
            oldStance = event->getOldStance();
            newStance = event->getNewStance();
            settlementId = event->getSettlementId();
            towardPlayer = event->isTowardPlayer();
        });

    aiMgr.setStance(0, 1, FactionStance::Neutral);
    BOOST_CHECK_EQUAL(stanceEvents, 0);

    aiMgr.setStance(0, 1, FactionStance::Hostile);
    BOOST_CHECK_EQUAL(stanceEvents, 1);
    BOOST_CHECK_EQUAL(fromFaction, 0);
    BOOST_CHECK_EQUAL(towardFaction, 1);
    BOOST_CHECK(oldStance == FactionStance::Neutral);
    BOOST_CHECK(newStance == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(settlementId, 0u);
    BOOST_CHECK(!towardPlayer);

    aiMgr.setStance(0, 1, FactionStance::Hostile);
    BOOST_CHECK_EQUAL(stanceEvents, 1);

    aiMgr.setStance(0, 0, FactionStance::Hostile);
    aiMgr.setStance(AIManager::MAX_FACTIONS, 1, FactionStance::Hostile);
    aiMgr.worsenStance(2, 2);
    BOOST_CHECK_EQUAL(stanceEvents, 1);

    aiMgr.resetFactionStances();
    BOOST_CHECK_EQUAL(stanceEvents, 1);
}

BOOST_AUTO_TEST_CASE(TestCollisionFollowsPlayerRelation) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9101, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle warrior = edm.createNPCWithRaceClass(
        Vector2D(100.0f, 100.0f), "Human", "Warrior");
    BOOST_REQUIRE(warrior.isValid());
    const size_t warriorIdx = edm.getIndex(warrior);
    BOOST_REQUIRE(warriorIdx != SIZE_MAX);
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(warriorIdx).faction, 1);

    const auto& hot = edm.getHotDataByIndex(warriorIdx);
    BOOST_CHECK_NE(hot.collisionLayers, CollisionLayer::Layer_Enemy);

    // The stance table is NPC-faction only: it never drives player collision.
    aiMgr.setStance(1, 0, FactionStance::Hostile);
    BOOST_CHECK_NE(hot.collisionLayers, CollisionLayer::Layer_Enemy);
    aiMgr.resetFactionStances();

    // Standing crossing the Hostile threshold groups the faction as Enemy.
    aiMgr.adjustPlayerStanding(player, 1, AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(hot.collisionLayers, CollisionLayer::Layer_Enemy);

    // A gift de-escalates below Hostile and clears it.
    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, warrior);
    BOOST_CHECK(aiMgr.getPlayerRelation(1) == FactionStance::Neutral);
    BOOST_CHECK_NE(hot.collisionLayers, CollisionLayer::Layer_Enemy);

    // setPlayerHandle resyncs every faction toward the new player.
    aiMgr.adjustPlayerStanding(player, 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE_EQUAL(hot.collisionLayers, CollisionLayer::Layer_Enemy);
    EntityHandle otherPlayer = edm.registerPlayer(9102, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(otherPlayer.isValid());
    aiMgr.setPlayerHandle(otherPlayer);
    BOOST_CHECK_NE(hot.collisionLayers, CollisionLayer::Layer_Enemy);
    aiMgr.setPlayerHandle(player);
    BOOST_CHECK_EQUAL(hot.collisionLayers, CollisionLayer::Layer_Enemy);
}

BOOST_AUTO_TEST_CASE(TestPlayerFactionStandingSidecarLifetime) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9001, Vector2D(100.0f, 100.0f));
    BOOST_REQUIRE(player.isValid());
    const size_t playerIdx = edm.getIndex(player);
    BOOST_REQUIRE(playerIdx != SIZE_MAX);

    aiMgr.adjustPlayerStanding(player, 1, AIManager::PLAYER_STANDING_THEFT_DELTA);
    BOOST_CHECK_EQUAL(edm.getPlayerFactionStanding(playerIdx, 1),
        AIManager::PLAYER_STANDING_THEFT_DELTA);

    edm.destroyEntity(player);
    edm.processDestructionQueue();
    BOOST_CHECK_EQUAL(edm.getPlayerFactionStanding(playerIdx, 1), 0);

    EntityHandle reused = edm.registerPlayer(9002, Vector2D(120.0f, 120.0f));
    BOOST_REQUIRE(reused.isValid());
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(reused, 1), 0);

    aiMgr.adjustPlayerStanding(reused, 1, AIManager::PLAYER_STANDING_GIFT_DELTA);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(reused, 1),
        AIManager::PLAYER_STANDING_GIFT_DELTA);
    aiMgr.resetFactionStances();
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(reused, 1),
        AIManager::PLAYER_STANDING_GIFT_DELTA);

    const size_t reusedIdx = edm.getIndex(reused);
    BOOST_REQUIRE(reusedIdx != SIZE_MAX);
    edm.prepareForStateTransition();
    BOOST_CHECK_EQUAL(edm.getPlayerFactionStanding(reusedIdx, 1), 0);
}

BOOST_AUTO_TEST_CASE(TestRestorePlayerStandingReplacesSeedForMatchingWorld) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9301, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.adjustPlayerStanding(player, 1, -50);
    aiMgr.adjustPlayerStanding(player, 0, 15);

    std::array<int8_t, 16> scores{};
    for (uint8_t faction = 0; faction < 16; ++faction) {
        scores[faction] = aiMgr.getPlayerStanding(player, faction);
    }

    edm.destroyEntity(player);
    edm.processDestructionQueue();

    EntityHandle newPlayer = edm.registerPlayer(9302, Vector2D(10.0f, 10.0f));
    BOOST_REQUIRE(newPlayer.isValid());
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(newPlayer, 1), 0);

    aiMgr.restorePlayerFactionStanding(newPlayer, "world_a", scores, "world_a");
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(newPlayer, 1), -50);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(newPlayer, 0), 15);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(newPlayer, 2), 0);

    aiMgr.restorePlayerFactionStanding(newPlayer, "world_a", scores, "world_a");
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(newPlayer, 1), -50);
}

BOOST_AUTO_TEST_CASE(TestRestorePlayerStandingMismatchWorldStartsAtZero) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9303, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.adjustPlayerStanding(player, 1, -50);

    std::array<int8_t, 16> scores{};
    for (uint8_t faction = 0; faction < 16; ++faction) {
        scores[faction] = aiMgr.getPlayerStanding(player, faction);
    }
    BOOST_REQUIRE_EQUAL(scores[1], -50);

    EntityHandle mismatched = edm.registerPlayer(9304, Vector2D(20.0f, 20.0f));
    BOOST_REQUIRE(mismatched.isValid());
    aiMgr.restorePlayerFactionStanding(mismatched, "world_a", scores, "world_b");
    for (uint8_t faction = 0; faction < 16; ++faction) {
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(mismatched, faction), 0);
    }

    EntityHandle emptyId = edm.registerPlayer(9305, Vector2D(30.0f, 30.0f));
    BOOST_REQUIRE(emptyId.isValid());
    aiMgr.restorePlayerFactionStanding(emptyId, "", scores, "world_a");
    for (uint8_t faction = 0; faction < 16; ++faction) {
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(emptyId, faction), 0);
    }
}

BOOST_AUTO_TEST_CASE(TestRestoreDoesNotWriteWildlifeScores) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9306, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle wolf = edm.createAnimal(Vector2D(40.0f, 0.0f), "Wolf", "Adult");
    EntityHandle deer = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    aiMgr.assignBehavior(wolf, "Wander");
    aiMgr.assignBehavior(deer, "Wander");

    const size_t wolfIdx = edm.getIndex(wolf);
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(wolfIdx != SIZE_MAX);
    BOOST_REQUIRE(deerIdx != SIZE_MAX);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfIdx) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerIdx) == FactionStance::Neutral);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, wolf);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfIdx) == FactionStance::Neutral);

    std::array<int8_t, 16> scores{};
    for (uint8_t faction = 0; faction < 16; ++faction) {
        scores[faction] = aiMgr.getPlayerStanding(player, faction);
    }

    edm.destroyEntity(wolf);
    edm.processDestructionQueue();

    EntityHandle newWolf = edm.createAnimal(Vector2D(40.0f, 0.0f), "Wolf", "Adult");
    BOOST_REQUIRE(newWolf.isValid());
    aiMgr.assignBehavior(newWolf, "Wander");
    const size_t newWolfIdx = edm.getIndex(newWolf);
    BOOST_REQUIRE(newWolfIdx != SIZE_MAX);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(newWolfIdx) == FactionStance::Hostile);

    aiMgr.restorePlayerFactionStanding(player, "world_a", scores, "world_a");
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), scores[1]);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(newWolfIdx) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerIdx) == FactionStance::Neutral);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kMonsterFactionId), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 15), 0);
}

BOOST_AUTO_TEST_CASE(TestRestoreThenSetPlayerHandleResyncsCollision) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle playerA = edm.registerPlayer(9307, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(playerA.isValid());
    aiMgr.setPlayerHandle(playerA);

    EntityHandle warrior = edm.createNPCWithRaceClass(
        Vector2D(100.0f, 100.0f), "Human", "Warrior");
    BOOST_REQUIRE(warrior.isValid());
    const size_t warriorIdx = edm.getIndex(warrior);
    BOOST_REQUIRE(warriorIdx != SIZE_MAX);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(warriorIdx).faction, 1);

    aiMgr.adjustPlayerStanding(playerA, 1, AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);

    std::array<int8_t, 16> scores{};
    for (uint8_t faction = 0; faction < 16; ++faction) {
        scores[faction] = aiMgr.getPlayerStanding(playerA, faction);
    }

    EntityHandle playerB = edm.registerPlayer(9308, Vector2D(8.0f, 8.0f));
    BOOST_REQUIRE(playerB.isValid());
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerB, 1), 0);

    aiMgr.restorePlayerFactionStanding(playerB, "world_a", scores, "world_a");
    aiMgr.setPlayerHandle(playerB);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(warriorIdx).collisionLayers,
        CollisionLayer::Layer_Enemy);

    aiMgr.restorePlayerFactionStanding(playerB, "world_a", scores, "world_b");
    aiMgr.setPlayerHandle(playerB);
    BOOST_CHECK_NE(edm.getHotDataByIndex(warriorIdx).collisionLayers,
        CollisionLayer::Layer_Enemy);
}

BOOST_AUTO_TEST_CASE(TestPreSliceStandingBlobLeavesDefaults) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9309, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());

    std::array<int8_t, 16> emptyScores{};
    aiMgr.restorePlayerFactionStanding(player, "", emptyScores, "world_a");
    for (uint8_t faction = 0; faction < 16; ++faction) {
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, faction), 0);
    }
}

BOOST_AUTO_TEST_CASE(TestKillingMonsterOrAnimalLeavesHumanoidStandingUnchanged) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    EntityHandle player = edm.registerPlayer(9103, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle goblin = edm.createMonster(Vector2D(40.0f, 0.0f), "Goblin", "Scout");
    EntityHandle overrideGoblin = edm.createMonster(
        Vector2D(80.0f, 0.0f), "Goblin", "Scout", Sex::Unknown, 1);
    EntityHandle deer = edm.createAnimal(Vector2D(120.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(goblin.isValid());
    BOOST_REQUIRE(overrideGoblin.isValid());
    BOOST_REQUIRE(deer.isValid());

    const size_t goblinIdx = edm.getIndex(goblin);
    const size_t overrideIdx = edm.getIndex(overrideGoblin);
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(goblinIdx != SIZE_MAX);
    BOOST_REQUIRE(overrideIdx != SIZE_MAX);
    BOOST_REQUIRE(deerIdx != SIZE_MAX);

    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(goblinIdx).faction, kMonsterFactionId);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(goblinIdx).category == CreatureCategory::Monster);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(overrideIdx).faction, 1);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(overrideIdx).category == CreatureCategory::Monster);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(deerIdx).faction, kAnimalFactionId);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(deerIdx).category == CreatureCategory::Animal);

    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 1) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(1, kMonsterFactionId) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(1, 0) == FactionStance::Neutral);

    auto& deerChar = edm.getCharacterDataByIndex(deerIdx);
    deerChar.health = 1000.0f;
    deerChar.maxHealth = 1000.0f;
    deerChar.armorDefense = 0.0f;
    auto assault = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, player, deer, 10.0f);
    eventMgr.dispatchEvent(assault, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(!assault->wasLethal());

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Theft, player, deer);
    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, deer);

    auto standingUnchanged = [&]() {
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), 0);
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 2), 0);
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kMonsterFactionId), 0);
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kAnimalFactionId), 0);
    };
    standingUnchanged();
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(goblinIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(overrideIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    // One Assault lands the deer on Hostile, so that deer is now Layer_Enemy.
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT + AIManager::PLAYER_STANDING_THEFT_DELTA +
            AIManager::PLAYER_STANDING_GIFT_DELTA);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(deerIdx).collisionLayers, CollisionLayer::Layer_Enemy);

    auto lethalHit = [&](EntityHandle victim) {
        const size_t idx = edm.getIndex(victim);
        BOOST_REQUIRE(idx != SIZE_MAX);
        auto& character = edm.getCharacterDataByIndex(idx);
        character.health = 5.0f;
        character.armorDefense = 0.0f;
        auto damage = std::make_shared<DamageEvent>(
            EntityEventType::DamageIntent, player, victim, 50.0f);
        eventMgr.dispatchEvent(damage, EventManager::DispatchMode::Immediate);
        BOOST_REQUIRE(damage->wasLethal());
    };

    lethalHit(goblin);
    lethalHit(overrideGoblin);
    lethalHit(deer);
    standingUnchanged();
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 1) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(1, kMonsterFactionId) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(1, 0) == FactionStance::Neutral);

    EntityHandle warrior = edm.createNPCWithRaceClass(
        Vector2D(160.0f, 0.0f), "Human", "Warrior");
    BOOST_REQUIRE(warrior.isValid());
    const size_t warriorIdx = edm.getIndex(warrior);
    BOOST_REQUIRE(warriorIdx != SIZE_MAX);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(warriorIdx).faction, 1);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(warriorIdx).category == CreatureCategory::NPC);

    lethalHit(warrior);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), AIManager::PLAYER_STANDING_KILL_DELTA);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 2), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kMonsterFactionId), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kAnimalFactionId), 0);
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 1) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(1, kMonsterFactionId) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(1, 0) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestWildlifeScoreSeedsAndMovesPerCreature) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9201, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    const float farOffset = AIManager::PLAYER_INCIDENT_WITNESS_RADIUS + 50.0f;
    EntityHandle wolfA = edm.createAnimal(Vector2D(40.0f, 0.0f), "Wolf", "Adult");
    EntityHandle wolfB = edm.createAnimal(Vector2D(40.0f + farOffset, 0.0f), "Wolf", "Adult");
    EntityHandle deerA = edm.createAnimal(Vector2D(120.0f, 0.0f), "Deer", "Adult");
    EntityHandle deerB = edm.createAnimal(Vector2D(120.0f, farOffset), "Deer", "Adult");
    EntityHandle goblin = edm.createMonster(Vector2D(200.0f, 0.0f), "Goblin", "Scout");
    EntityHandle overrideGoblin = edm.createMonster(
        Vector2D(200.0f, farOffset), "Goblin", "Scout", Sex::Unknown, 1);
    BOOST_REQUIRE(wolfA.isValid());
    BOOST_REQUIRE(wolfB.isValid());
    BOOST_REQUIRE(deerA.isValid());
    BOOST_REQUIRE(deerB.isValid());
    BOOST_REQUIRE(goblin.isValid());
    BOOST_REQUIRE(overrideGoblin.isValid());

    const size_t wolfAIdx = edm.getIndex(wolfA);
    const size_t wolfBIdx = edm.getIndex(wolfB);
    const size_t deerAIdx = edm.getIndex(deerA);
    const size_t deerBIdx = edm.getIndex(deerB);
    const size_t goblinIdx = edm.getIndex(goblin);
    const size_t overrideIdx = edm.getIndex(overrideGoblin);
    BOOST_REQUIRE(wolfAIdx != SIZE_MAX);
    BOOST_REQUIRE(wolfBIdx != SIZE_MAX);
    BOOST_REQUIRE(deerAIdx != SIZE_MAX);
    BOOST_REQUIRE(deerBIdx != SIZE_MAX);
    BOOST_REQUIRE(goblinIdx != SIZE_MAX);
    BOOST_REQUIRE(overrideIdx != SIZE_MAX);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfAIdx) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx), 0);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerAIdx) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(goblinIdx) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(goblinIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_NE(edm.getHotDataByIndex(deerAIdx).collisionLayers, CollisionLayer::Layer_Enemy);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, wolfA);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfAIdx) == FactionStance::Neutral);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT + AIManager::PLAYER_STANDING_GIFT_DELTA);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfBIdx) == FactionStance::Hostile);
    BOOST_CHECK_NE(edm.getHotDataByIndex(wolfAIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(wolfBIdx).collisionLayers, CollisionLayer::Layer_Enemy);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Assault, player, deerA);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerAIdx) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerBIdx) == FactionStance::Neutral);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(deerAIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_NE(edm.getHotDataByIndex(deerBIdx).collisionLayers, CollisionLayer::Layer_Enemy);

    auto standingUnchanged = [&]() {
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), 0);
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 2), 0);
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kMonsterFactionId), 0);
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kAnimalFactionId), 0);
    };

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Kill, player, goblin);
    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Theft, player, deerB);
    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, deerB);
    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Assault, player, deerB);
    standingUnchanged();

    const int8_t overrideScoreBefore = aiMgr.getPlayerCreatureScore(overrideIdx);
    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, overrideGoblin);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(overrideIdx),
        static_cast<int8_t>(overrideScoreBefore + AIManager::PLAYER_STANDING_GIFT_DELTA));
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(overrideIdx) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestWitnessedKillMovesNearbySameKindScore) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9401, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle victimDeer = edm.createAnimal(Vector2D(40.0f, 0.0f), "Deer", "Adult");
    EntityHandle nearbyDeer = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    EntityHandle farDeer = edm.createAnimal(
        Vector2D(40.0f + AIManager::PLAYER_INCIDENT_WITNESS_RADIUS + 50.0f, 0.0f),
        "Deer", "Adult");
    EntityHandle nearbyWolf = edm.createAnimal(Vector2D(40.0f, 40.0f), "Wolf", "Adult");
    EntityHandle warrior = edm.createNPCWithRaceClass(
        Vector2D(120.0f, 0.0f), "Human", "Warrior");
    BOOST_REQUIRE(victimDeer.isValid());
    BOOST_REQUIRE(nearbyDeer.isValid());
    BOOST_REQUIRE(farDeer.isValid());
    BOOST_REQUIRE(nearbyWolf.isValid());
    BOOST_REQUIRE(warrior.isValid());

    const size_t nearbyDeerIdx = edm.getIndex(nearbyDeer);
    const size_t farDeerIdx = edm.getIndex(farDeer);
    const size_t nearbyWolfIdx = edm.getIndex(nearbyWolf);
    BOOST_REQUIRE(nearbyDeerIdx != SIZE_MAX);
    BOOST_REQUIRE(farDeerIdx != SIZE_MAX);
    BOOST_REQUIRE(nearbyWolfIdx != SIZE_MAX);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(edm.getIndex(warrior)).faction, 1);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Kill, player, victimDeer);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyDeerIdx),
        AIManager::PLAYER_STANDING_KILL_DELTA / 2);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(nearbyDeerIdx) == FactionStance::Neutral);
    BOOST_CHECK_NE(edm.getHotDataByIndex(nearbyDeerIdx).collisionLayers,
        CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(farDeerIdx), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyWolfIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 2), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kMonsterFactionId), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, kAnimalFactionId), 0);
    BOOST_CHECK(aiMgr.getStance(1, 0) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 1) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(1, kMonsterFactionId) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(kAnimalFactionId, 1) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestWitnessedGiftMovesNearbyWolfCollision) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9402, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle wolfA = edm.createAnimal(Vector2D(40.0f, 0.0f), "Wolf", "Adult");
    EntityHandle wolfB = edm.createAnimal(Vector2D(80.0f, 0.0f), "Wolf", "Adult");
    EntityHandle wolfFar = edm.createAnimal(
        Vector2D(40.0f + AIManager::PLAYER_INCIDENT_WITNESS_RADIUS + 50.0f, 0.0f),
        "Wolf", "Adult");
    BOOST_REQUIRE(wolfA.isValid());
    BOOST_REQUIRE(wolfB.isValid());
    BOOST_REQUIRE(wolfFar.isValid());

    const size_t wolfAIdx = edm.getIndex(wolfA);
    const size_t wolfBIdx = edm.getIndex(wolfB);
    const size_t wolfFarIdx = edm.getIndex(wolfFar);
    BOOST_REQUIRE(wolfAIdx != SIZE_MAX);
    BOOST_REQUIRE(wolfBIdx != SIZE_MAX);
    BOOST_REQUIRE(wolfFarIdx != SIZE_MAX);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfBIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfAIdx) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfBIdx) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(wolfAIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(wolfBIdx).collisionLayers, CollisionLayer::Layer_Enemy);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, wolfA);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT + AIManager::PLAYER_STANDING_GIFT_DELTA);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfAIdx) == FactionStance::Neutral);
    BOOST_CHECK_NE(edm.getHotDataByIndex(wolfAIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfBIdx),
        static_cast<int8_t>(AIManager::PLAYER_STANDING_HOSTILE_AT +
            AIManager::PLAYER_STANDING_GIFT_DELTA / 2));
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfBIdx) == FactionStance::Neutral);
    BOOST_CHECK_NE(edm.getHotDataByIndex(wolfBIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfFarIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(wolfFarIdx) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(wolfFarIdx).collisionLayers,
        CollisionLayer::Layer_Enemy);
}

BOOST_AUTO_TEST_CASE(TestWitnessedAssaultUsesAppliedWildlifeDelta) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9403, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle deerA = edm.createAnimal(Vector2D(40.0f, 0.0f), "Deer", "Adult");
    EntityHandle deerB = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(deerA.isValid());
    BOOST_REQUIRE(deerB.isValid());

    const size_t deerAIdx = edm.getIndex(deerA);
    const size_t deerBIdx = edm.getIndex(deerB);
    BOOST_REQUIRE(deerAIdx != SIZE_MAX);
    BOOST_REQUIRE(deerBIdx != SIZE_MAX);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerBIdx), 0);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Assault, player, deerA);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerAIdx) == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(edm.getHotDataByIndex(deerAIdx).collisionLayers, CollisionLayer::Layer_Enemy);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerBIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT / 2);
    BOOST_CHECK(aiMgr.getPlayerCreatureRelation(deerBIdx) == FactionStance::Neutral);
    BOOST_CHECK_NE(edm.getHotDataByIndex(deerBIdx).collisionLayers, CollisionLayer::Layer_Enemy);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Assault, player, deerA);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerBIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT / 2);
}

BOOST_AUTO_TEST_CASE(TestWitnessedAssaultAfterGiftKeepsTrueAppliedDrop) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9407, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle deerA = edm.createAnimal(Vector2D(40.0f, 0.0f), "Deer", "Adult");
    EntityHandle deerB = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(deerA.isValid());
    BOOST_REQUIRE(deerB.isValid());

    const size_t deerAIdx = edm.getIndex(deerA);
    const size_t deerBIdx = edm.getIndex(deerB);
    BOOST_REQUIRE(deerAIdx != SIZE_MAX);
    BOOST_REQUIRE(deerBIdx != SIZE_MAX);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerBIdx), 0);

    for (int gift = 0; gift < 8; ++gift) {
        if (aiMgr.getPlayerCreatureScore(deerAIdx) > 78) {
            break;
        }
        aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, deerA);
    }
    const int victimBefore = aiMgr.getPlayerCreatureScore(deerAIdx);
    BOOST_REQUIRE_GT(victimBefore, 78);

    const int nearbyBefore = aiMgr.getPlayerCreatureScore(deerBIdx);
    const int applied = static_cast<int>(AIManager::PLAYER_STANDING_HOSTILE_AT) - victimBefore;
    const int witnessDelta =
        (applied * AIManager::PLAYER_INCIDENT_WITNESS_NUMERATOR) /
        AIManager::PLAYER_INCIDENT_WITNESS_DENOMINATOR;

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Assault, player, deerA);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerAIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerBIdx), nearbyBefore + witnessDelta);
    BOOST_CHECK_LT(witnessDelta, 0);
}

BOOST_AUTO_TEST_CASE(TestWitnessedIncidentReachesHibernatedWithoutWaking) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9404, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle victimDeer = edm.createAnimal(Vector2D(40.0f, 0.0f), "Deer", "Adult");
    EntityHandle nearbyDeer = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(victimDeer.isValid());
    BOOST_REQUIRE(nearbyDeer.isValid());

    const size_t nearbyDeerIdx = edm.getIndex(nearbyDeer);
    BOOST_REQUIRE(nearbyDeerIdx != SIZE_MAX);
    edm.setSimulationTier(nearbyDeer, SimulationTier::Hibernated);
    BOOST_REQUIRE(edm.getHotDataByIndex(nearbyDeerIdx).tier == SimulationTier::Hibernated);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Kill, player, victimDeer);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyDeerIdx),
        AIManager::PLAYER_STANDING_KILL_DELTA / 2);
    BOOST_CHECK(edm.getHotDataByIndex(nearbyDeerIdx).tier == SimulationTier::Hibernated);
}

BOOST_AUTO_TEST_CASE(TestWitnessedKillFromCombatHandler) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    EntityHandle player = edm.registerPlayer(9405, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle victimDeer = edm.createAnimal(Vector2D(40.0f, 0.0f), "Deer", "Adult");
    EntityHandle nearbyDeer = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    EntityHandle farDeer = edm.createAnimal(
        Vector2D(40.0f + AIManager::PLAYER_INCIDENT_WITNESS_RADIUS + 50.0f, 0.0f),
        "Deer", "Adult");
    EntityHandle nearbyWolf = edm.createAnimal(Vector2D(40.0f, 40.0f), "Wolf", "Adult");
    EntityHandle warrior = edm.createNPCWithRaceClass(
        Vector2D(120.0f, 0.0f), "Human", "Warrior");
    BOOST_REQUIRE(victimDeer.isValid());
    BOOST_REQUIRE(nearbyDeer.isValid());
    BOOST_REQUIRE(farDeer.isValid());
    BOOST_REQUIRE(nearbyWolf.isValid());
    BOOST_REQUIRE(warrior.isValid());

    const size_t victimIdx = edm.getIndex(victimDeer);
    const size_t nearbyDeerIdx = edm.getIndex(nearbyDeer);
    const size_t farDeerIdx = edm.getIndex(farDeer);
    const size_t nearbyWolfIdx = edm.getIndex(nearbyWolf);
    BOOST_REQUIRE(victimIdx != SIZE_MAX);
    BOOST_REQUIRE(nearbyDeerIdx != SIZE_MAX);
    BOOST_REQUIRE(farDeerIdx != SIZE_MAX);
    BOOST_REQUIRE(nearbyWolfIdx != SIZE_MAX);

    auto& victimChar = edm.getCharacterDataByIndex(victimIdx);
    victimChar.health = 5.0f;
    victimChar.armorDefense = 0.0f;
    auto damage = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, player, victimDeer, 50.0f);
    eventMgr.dispatchEvent(damage, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(damage->wasLethal());

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyDeerIdx),
        AIManager::PLAYER_STANDING_KILL_DELTA / 2);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(farDeerIdx), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyWolfIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1), 0);
}

BOOST_AUTO_TEST_CASE(TestHumanoidIncidentDoesNotWitnessWildlife) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    EntityHandle player = edm.registerPlayer(9406, Vector2D(0.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    aiMgr.setPlayerHandle(player);

    EntityHandle warrior = edm.createNPCWithRaceClass(
        Vector2D(40.0f, 0.0f), "Human", "Warrior");
    EntityHandle nearbyDeer = edm.createAnimal(Vector2D(80.0f, 0.0f), "Deer", "Adult");
    EntityHandle nearbyWolf = edm.createAnimal(Vector2D(40.0f, 40.0f), "Wolf", "Adult");
    BOOST_REQUIRE(warrior.isValid());
    BOOST_REQUIRE(nearbyDeer.isValid());
    BOOST_REQUIRE(nearbyWolf.isValid());

    const size_t deerIdx = edm.getIndex(nearbyDeer);
    const size_t wolfIdx = edm.getIndex(nearbyWolf);
    BOOST_REQUIRE(deerIdx != SIZE_MAX);
    BOOST_REQUIRE(wolfIdx != SIZE_MAX);

    aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, warrior);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(deerIdx), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(wolfIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(player, 1),
        AIManager::PLAYER_STANDING_GIFT_DELTA);
}

namespace {

void bumpNpcHealth(EntityHandle handle) {
    auto& edm = EntityDataManager::Instance();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);
    auto& character = edm.getCharacterDataByIndex(idx);
    character.health = 1000.0f;
    character.maxHealth = 1000.0f;
    character.armorDefense = 0.0f;
}

void dispatchNpcHit(EntityHandle attacker, EntityHandle victim) {
    bumpNpcHealth(victim);
    auto damage = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, attacker, victim, 10.0f);
    EventManager::Instance().dispatchEvent(damage, EventManager::DispatchMode::Immediate);
}

void spawnFactionPair(EntityHandle& npcA, EntityHandle& npcB) {
    auto& edm = EntityDataManager::Instance();
    npcA = edm.createNPCWithRaceClass(Vector2D(40.0f, 0.0f), "Human", "Warrior");
    npcB = edm.createNPCWithRaceClass(Vector2D(80.0f, 0.0f), "Human", "Warrior");
    BOOST_REQUIRE(npcA.isValid());
    BOOST_REQUIRE(npcB.isValid());
    edm.setFaction(npcA, 2);
    edm.setFaction(npcB, 3);
    BOOST_REQUIRE_EQUAL(edm.getCharacterData(npcA).faction, 2);
    BOOST_REQUIRE_EQUAL(edm.getCharacterData(npcB).faction, 3);
}

} // namespace

BOOST_AUTO_TEST_CASE(TestStanceRecoveryQuietHourMakesHostileNeutral) {
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    EntityHandle npcA;
    EntityHandle npcB;
    spawnFactionPair(npcA, npcB);
    dispatchNpcHit(npcA, npcB);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(3, 2) == FactionStance::Hostile);

    int stanceEvents = 0;
    eventMgr.registerHandler(EventTypeId::StanceChanged,
        [&](const EventData& data) {
            const auto* event =
                dynamic_cast<const StanceChangedEvent*>(data.event.get());
            if (!event) {
                return;
            }
            ++stanceEvents;
        });

    GameTimeManager::Instance().update(AIManager::STANCE_RECOVERY_QUIET_GAME_SECONDS);
    aiMgr.update(0.016f);

    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Neutral);
    BOOST_CHECK_EQUAL(stanceEvents, 2);
}

BOOST_AUTO_TEST_CASE(TestStanceRecoverySecondQuietHourMakesAllied) {
    auto& aiMgr = AIManager::Instance();

    EntityHandle npcA;
    EntityHandle npcB;
    spawnFactionPair(npcA, npcB);
    dispatchNpcHit(npcA, npcB);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(3, 2) == FactionStance::Hostile);

    GameTimeManager::Instance().update(AIManager::STANCE_RECOVERY_QUIET_GAME_SECONDS);
    aiMgr.update(0.016f);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Neutral);
    BOOST_REQUIRE(aiMgr.getStance(3, 2) == FactionStance::Neutral);

    GameTimeManager::Instance().update(AIManager::STANCE_RECOVERY_QUIET_GAME_SECONDS);
    aiMgr.update(0.016f);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Allied);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Allied);
    BOOST_CHECK(aiMgr.getStance(2, 2) == FactionStance::Allied);
    BOOST_CHECK(aiMgr.getStance(3, 3) == FactionStance::Allied);
}

BOOST_AUTO_TEST_CASE(TestStanceRecoveryPeaceActStepsOnce) {
    auto& aiMgr = AIManager::Instance();

    EntityHandle npcA;
    EntityHandle npcB;
    spawnFactionPair(npcA, npcB);
    dispatchNpcHit(npcA, npcB);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(3, 2) == FactionStance::Hostile);

    aiMgr.noteFactionPeaceAct(2, 3);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Neutral);

    aiMgr.noteFactionPeaceAct(2, 3);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Allied);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Allied);

    aiMgr.noteFactionPeaceAct(2, 3);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Allied);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Allied);
}

BOOST_AUTO_TEST_CASE(TestStanceRecoveryAssaultDuringIntervalKeepsHostile) {
    auto& aiMgr = AIManager::Instance();

    EntityHandle npcA;
    EntityHandle npcB;
    spawnFactionPair(npcA, npcB);
    dispatchNpcHit(npcA, npcB);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(3, 2) == FactionStance::Hostile);

    GameTimeManager::Instance().update(1800.0f);
    dispatchNpcHit(npcA, npcB);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(3, 2) == FactionStance::Hostile);

    // 3600s from the first hit is only 1800s from the second hit.
    GameTimeManager::Instance().update(1800.0f);
    aiMgr.update(0.016f);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Hostile);

    GameTimeManager::Instance().update(1800.0f);
    aiMgr.update(0.016f);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(3, 2) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestStanceRecoveryDefaultMonsterHostileStaysWithoutDisturb) {
    auto& aiMgr = AIManager::Instance();

    BOOST_REQUIRE(aiMgr.getStance(kMonsterFactionId, 0) == FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(0, 1) == FactionStance::Neutral);

    GameTimeManager::Instance().update(AIManager::STANCE_RECOVERY_QUIET_GAME_SECONDS);
    aiMgr.update(0.016f);

    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 0) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(0, 1) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestStanceRecoveryTheftDoesNotHealAndRestartsQuiet) {
    auto& aiMgr = AIManager::Instance();

    aiMgr.worsenStance(1, 2);
    BOOST_REQUIRE(aiMgr.getStance(1, 2) == FactionStance::Hostile);

    GameTimeManager::Instance().update(1800.0f);
    aiMgr.worsenStance(1, 2);
    BOOST_CHECK(aiMgr.getStance(1, 2) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(1, 2) != FactionStance::Neutral);

    GameTimeManager::Instance().update(1800.0f);
    aiMgr.update(0.016f);
    BOOST_CHECK(aiMgr.getStance(1, 2) == FactionStance::Hostile);

    GameTimeManager::Instance().update(1800.0f);
    aiMgr.update(0.016f);
    BOOST_CHECK(aiMgr.getStance(1, 2) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestStanceRecoveryClearsOnPrepareForStateTransition) {
    auto& aiMgr = AIManager::Instance();

    aiMgr.setStance(0, 1, FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(0, 1) == FactionStance::Hostile);

    aiMgr.prepareForStateTransition();

    BOOST_CHECK(aiMgr.getStance(0, 1) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 0) == FactionStance::Hostile);

    GameTimeManager::Instance().update(AIManager::STANCE_RECOVERY_QUIET_GAME_SECONDS);
    aiMgr.tickFactionStanceRecovery();
    BOOST_CHECK(aiMgr.getStance(0, 1) == FactionStance::Neutral);
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 0) == FactionStance::Hostile);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// NPC NEED SIDECAR TESTS (Slice 6)
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(NpcNeedSidecarTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(NpcNeedGetterDefaultsWhenAbsent) {
    auto& edm = EntityDataManager::Instance();
    auto npc = AITestNPC::create(Vector2D(100.0f, 100.0f));
    BOOST_REQUIRE(npc->getHandle().isValid());
    const size_t idx = edm.getIndex(npc->getHandle());
    BOOST_REQUIRE(idx != SIZE_MAX);

    BOOST_CHECK(!edm.hasNpcNeed(idx));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(idx), 0.0f);
    BOOST_CHECK(edm.npcNeedSidecar().get(static_cast<uint32_t>(idx)) == nullptr);
    // Out-of-range index reads as absent, never grows storage.
    BOOST_CHECK(!edm.hasNpcNeed(idx + 100000));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(idx + 100000), 0.0f);

    NpcNeedData& need = edm.ensureNpcNeed(idx);
    BOOST_CHECK(edm.hasNpcNeed(idx));
    BOOST_CHECK_EQUAL(need.pressure, 0.0f);
    BOOST_CHECK_EQUAL(need.retryCooldown, 0.0f);
    BOOST_CHECK_EQUAL(need.failCount, 0);
    BOOST_CHECK(need.returnBehavior == BehaviorType::Idle);

    edm.setNpcNeedPressure(idx, 0.4f);
    BOOST_CHECK_CLOSE(edm.getNpcNeedPressure(idx), 0.4f, 0.001f);
    edm.setNpcNeedPressure(idx, 2.0f);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(idx), 1.0f);
    edm.setNpcNeedPressure(idx, -1.0f);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(idx), 0.0f);

    // ensureNpcNeed returns the existing entry rather than resetting it.
    edm.setNpcNeedPressure(idx, 0.6f);
    BOOST_CHECK_CLOSE(edm.ensureNpcNeed(idx).pressure, 0.6f, 0.001f);
    BOOST_CHECK_EQUAL(edm.npcNeedSidecar().activeCount(), 1u);
}

BOOST_AUTO_TEST_CASE(NpcNeedSidecarClearedOnDestroyAndReuse) {
    auto& edm = EntityDataManager::Instance();
    auto npc = AITestNPC::create(Vector2D(100.0f, 100.0f));
    const EntityHandle handle = npc->getHandle();
    BOOST_REQUIRE(handle.isValid());
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    edm.setNpcNeedPressure(idx, 0.8f);
    BOOST_REQUIRE(edm.hasNpcNeed(idx));

    edm.destroyEntity(handle);
    edm.processDestructionQueue();
    BOOST_CHECK(!edm.hasNpcNeed(idx));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(idx), 0.0f);
    BOOST_CHECK_EQUAL(edm.npcNeedSidecar().activeCount(), 0u);

    // A new entity in the (possibly reused) slot starts without a need entry.
    auto reused = AITestNPC::create(Vector2D(120.0f, 120.0f));
    BOOST_REQUIRE(reused->getHandle().isValid());
    const size_t reusedIdx = edm.getIndex(reused->getHandle());
    BOOST_REQUIRE(reusedIdx != SIZE_MAX);
    BOOST_CHECK(!edm.hasNpcNeed(reusedIdx));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(reusedIdx), 0.0f);
}

BOOST_AUTO_TEST_CASE(NpcNeedSidecarClearedOnPrepareForStateTransition) {
    auto& edm = EntityDataManager::Instance();
    auto npcA = AITestNPC::create(Vector2D(100.0f, 100.0f));
    auto npcB = AITestNPC::create(Vector2D(200.0f, 200.0f));
    const size_t idxA = edm.getIndex(npcA->getHandle());
    const size_t idxB = edm.getIndex(npcB->getHandle());
    BOOST_REQUIRE(idxA != SIZE_MAX);
    BOOST_REQUIRE(idxB != SIZE_MAX);

    edm.setNpcNeedPressure(idxA, 0.5f);
    edm.setNpcNeedPressure(idxB, 0.9f);
    BOOST_REQUIRE_EQUAL(edm.npcNeedSidecar().activeCount(), 2u);

    edm.prepareForStateTransition();
    BOOST_CHECK_EQUAL(edm.npcNeedSidecar().activeCount(), 0u);
    BOOST_CHECK(!edm.hasNpcNeed(idxA));
    BOOST_CHECK(!edm.hasNpcNeed(idxB));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(idxA), 0.0f);
}

BOOST_AUTO_TEST_CASE(ForageAssignmentCreatesNeedEntry) {
    auto& edm = EntityDataManager::Instance();
    auto npc = AITestNPC::create(Vector2D(100.0f, 100.0f));
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    AIManager::Instance().assignBehavior(handle, "Forage");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));
    BOOST_CHECK(edm.getBehaviorConfigRef(idx).type == BehaviorType::Forage);
    BOOST_CHECK(edm.hasNpcNeed(idx));
}

BOOST_AUTO_TEST_CASE(NeedEnabledOnlyForCivilianRoles) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();

    // Civilian NPC roles from classes.json suggestedBehavior.
    const EntityHandle villager =
        edm.createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Villager");
    const EntityHandle blacksmith =
        edm.createNPCWithRaceClass(Vector2D(150.0f, 100.0f), "Human", "Blacksmith");
    // Non-civilian roles and a Wander animal.
    const EntityHandle guard =
        edm.createNPCWithRaceClass(Vector2D(200.0f, 100.0f), "Human", "Guard");
    const EntityHandle warrior =
        edm.createNPCWithRaceClass(Vector2D(250.0f, 100.0f), "Human", "Warrior");
    const EntityHandle deer = edm.createAnimal(Vector2D(300.0f, 100.0f), "Deer", "Adult");
    for (const EntityHandle h : {villager, blacksmith, guard, warrior, deer}) {
        BOOST_REQUIRE(h.isValid());
        BOOST_REQUIRE(edm.getIndex(h) != SIZE_MAX);
    }

    const size_t villagerIdx = edm.getIndex(villager);
    const size_t blacksmithIdx = edm.getIndex(blacksmith);
    const size_t guardIdx = edm.getIndex(guard);
    const size_t warriorIdx = edm.getIndex(warrior);
    const size_t deerIdx = edm.getIndex(deer);

    BOOST_REQUIRE(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(blacksmithIdx).type == BehaviorType::Idle);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(guardIdx).type == BehaviorType::Guard);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(warriorIdx).type == BehaviorType::Chase);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(deerIdx).type == BehaviorType::Wander);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(deerIdx).category == CreatureCategory::Animal);

    BOOST_CHECK(edm.hasNpcNeed(villagerIdx));
    BOOST_CHECK(edm.hasNpcNeed(blacksmithIdx));
    BOOST_CHECK(!edm.hasNpcNeed(guardIdx));
    BOOST_CHECK(!edm.hasNpcNeed(warriorIdx));
    BOOST_CHECK(!edm.hasNpcNeed(deerIdx));

    // Explicit role assignment follows the same rule: Patrol never gets a need,
    // Idle does.
    ai.assignBehavior(warrior, "Patrol");
    BOOST_CHECK(!edm.hasNpcNeed(warriorIdx));
    ai.assignBehavior(guard, "Idle");
    BOOST_CHECK(edm.hasNpcNeed(guardIdx));
    ai.assignBehavior(deer, "Idle");
    BOOST_CHECK(!edm.hasNpcNeed(deerIdx));

    // Preset and explicit configs are assigned intent: Forage would return through
    // the default config and discard them, so they carry no need entry.
    ai.assignBehavior(villager, "SmallWander");
    BOOST_REQUIRE(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);
    BOOST_CHECK(!edm.hasNpcNeed(villagerIdx));
    ai.assignBehavior(blacksmith, Behaviors::getDefaultConfig(BehaviorType::Idle));
    BOOST_CHECK(!edm.hasNpcNeed(blacksmithIdx));
    // Back to the base role by name: need re-enabled with a fresh, staggered entry.
    ai.assignBehavior(villager, "Wander");
    BOOST_CHECK(edm.hasNpcNeed(villagerIdx));
    BOOST_CHECK_LT(edm.getNpcNeedPressure(villagerIdx), Behaviors::FORAGE_ENTER_THRESHOLD);
}

BOOST_AUTO_TEST_CASE(NeedEntrySeedStaggersSameFrameCivilians) {
    auto& edm = EntityDataManager::Instance();

    // Two civilians created on the same frame: role assignment seeds each need
    // entry from its entity id, so their entry pressures differ.
    const EntityHandle first =
        edm.createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Villager");
    const EntityHandle second =
        edm.createNPCWithRaceClass(Vector2D(150.0f, 100.0f), "Human", "Villager");
    BOOST_REQUIRE(first.isValid());
    BOOST_REQUIRE(second.isValid());
    const size_t firstIdx = edm.getIndex(first);
    const size_t secondIdx = edm.getIndex(second);
    BOOST_REQUIRE(firstIdx != SIZE_MAX);
    BOOST_REQUIRE(secondIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.hasNpcNeed(firstIdx));
    BOOST_REQUIRE(edm.hasNpcNeed(secondIdx));
    BOOST_REQUIRE_NE(first.getId() % 1024, second.getId() % 1024);

    const auto expectedSeed = [](EntityHandle::IDType id) {
        return Behaviors::NEED_PRESSURE_PER_SECOND * Behaviors::NEED_ENTRY_STAGGER_SECONDS *
            static_cast<float>(id % 1024) / 1024.0f;
    };
    const float firstPressure = edm.getNpcNeedPressure(firstIdx);
    const float secondPressure = edm.getNpcNeedPressure(secondIdx);
    BOOST_CHECK_CLOSE(firstPressure, expectedSeed(first.getId()), 0.01f);
    BOOST_CHECK_CLOSE(secondPressure, expectedSeed(second.getId()), 0.01f);
    BOOST_CHECK_NE(firstPressure, secondPressure);
    BOOST_CHECK_LT(firstPressure, Behaviors::FORAGE_ENTER_THRESHOLD);
    BOOST_CHECK_LT(secondPressure, Behaviors::FORAGE_ENTER_THRESHOLD);
}

BOOST_AUTO_TEST_CASE(MerchantNeedEntryCarriesHomeLeash) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const auto samePosition = [](const Vector2D& a, const Vector2D& b) {
        return a.getX() == b.getX() && a.getY() == b.getY();
    };

    // Role assignment (AIManager::syncNeedForRole) anchors at the creation position.
    const Vector2D merchantPos(150.0f, 100.0f);
    const Vector2D villagerPos(100.0f, 100.0f);
    const EntityHandle merchant =
        edm.createNPCWithRaceClass(merchantPos, "Human", "Blacksmith");
    const EntityHandle villager = edm.createNPCWithRaceClass(villagerPos, "Human", "Villager");
    BOOST_REQUIRE(merchant.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t merchantIdx = edm.getIndex(merchant);
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(merchantIdx).isMerchant());
    BOOST_REQUIRE(!edm.getCharacterDataByIndex(villagerIdx).isMerchant());

    const NpcNeedData* merchantNeed = edm.npcNeedSidecar().get(static_cast<uint32_t>(merchantIdx));
    const NpcNeedData* villagerNeed = edm.npcNeedSidecar().get(static_cast<uint32_t>(villagerIdx));
    BOOST_REQUIRE(merchantNeed != nullptr);
    BOOST_REQUIRE(villagerNeed != nullptr);
    BOOST_CHECK_EQUAL(merchantNeed->leashRadius, Behaviors::MERCHANT_FORAGE_LEASH_RADIUS);
    BOOST_CHECK(samePosition(merchantNeed->home, merchantPos));
    BOOST_CHECK_EQUAL(villagerNeed->leashRadius, 0.0f);
    BOOST_CHECK(samePosition(villagerNeed->home, villagerPos));

    // Reassigning the same role keeps the existing entry and its anchor.
    edm.getTransformByIndex(merchantIdx).position = Vector2D(900.0f, 900.0f);
    ai.assignBehavior(merchant, "Idle");
    merchantNeed = edm.npcNeedSidecar().get(static_cast<uint32_t>(merchantIdx));
    BOOST_REQUIRE(merchantNeed != nullptr);
    BOOST_CHECK(samePosition(merchantNeed->home, merchantPos));

    // initForage seeds a new entry the same way (merchant without a prior entry).
    const Vector2D guardPos(300.0f, 200.0f);
    const EntityHandle guard = edm.createNPCWithRaceClass(guardPos, "Human", "Guard");
    BOOST_REQUIRE(guard.isValid());
    const size_t guardIdx = edm.getIndex(guard);
    BOOST_REQUIRE(!edm.hasNpcNeed(guardIdx));
    BOOST_REQUIRE(edm.initNPCAsMerchant(guard));
    ai.assignBehavior(guard, "Forage");
    const NpcNeedData* guardNeed = edm.npcNeedSidecar().get(static_cast<uint32_t>(guardIdx));
    BOOST_REQUIRE(guardNeed != nullptr);
    BOOST_CHECK_EQUAL(guardNeed->leashRadius, Behaviors::MERCHANT_FORAGE_LEASH_RADIUS);
    BOOST_CHECK(samePosition(guardNeed->home, guardPos));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// HARVESTABLE SNAPSHOT TESTS (Slice 6)
// ============================================================================

namespace {

struct AIManagerHarvestFixture : AIManagerEDMFixture {
    inline static const std::string WORLD_ID = "ai_snapshot_world";

    AIManagerHarvestFixture() {
        BOOST_REQUIRE(WorldResourceManager::Instance().init());
        auto& wrm = WorldResourceManager::Instance();
        BOOST_REQUIRE(wrm.createWorld(WORLD_ID));
        wrm.setActiveWorld(WORLD_ID);
        oreHandle = ResourceTemplateManager::Instance().getHandleById("iron_ore");
        BOOST_REQUIRE(oreHandle.isValid());
        CollisionManager::Instance().setWorldBounds(0, 0, 4000.0f, 4000.0f);
    }

    ~AIManagerHarvestFixture() {
        WorldResourceManager::Instance().clean();
    }

    AIManagerHarvestFixture(const AIManagerHarvestFixture&) = delete;
    AIManagerHarvestFixture& operator=(const AIManagerHarvestFixture&) = delete;

    EntityHandle createNode(const Vector2D& position) {
        EntityHandle handle = EntityDataManager::Instance().createHarvestable(
            position, oreHandle, 2, 2, 30.0f, WORLD_ID);
        BOOST_REQUIRE(handle.isValid());
        return handle;
    }

    static bool isDepleted(EntityHandle node) {
        const auto& edm = EntityDataManager::Instance();
        const size_t index = edm.getIndex(node);
        BOOST_REQUIRE(index != SIZE_MAX);
        return edm.getHarvestableData(edm.getStaticHotDataByIndex(index).typeLocalIndex).isDepleted;
    }

    static void step() {
        BackgroundSimulationManager::Instance().invalidateTiers();
        BackgroundSimulationManager::Instance().update(Vector2D(100.0f, 100.0f), 0.016f);
        AIManager::Instance().update(0.016f);
    }

    void fillInventoryWithOre(EntityHandle npc) const {
        auto& edm = EntityDataManager::Instance();
        const uint32_t inventory =
            edm.getCharacterDataByIndex(edm.getIndex(npc)).inventoryIndex;
        BOOST_REQUIRE(inventory != INVALID_INVENTORY_INDEX);
        for (int chunk = 4096; chunk > 0; chunk /= 2) {
            while (edm.canAddToInventory(inventory, oreHandle, chunk)) {
                BOOST_REQUIRE(edm.addToInventory(inventory, oreHandle, chunk));
            }
        }
        BOOST_REQUIRE(!edm.canAddToInventory(inventory, oreHandle, 1));
    }

    VoidLight::ResourceHandle oreHandle{};
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(HarvestableSnapshotTests, AIManagerHarvestFixture)

BOOST_AUTO_TEST_CASE(HarvestableSnapshotClearedOnStateTransition) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& bus = VoidLight::AICommandBus::Instance();

    const EntityHandle nodeNear = createNode(Vector2D(130.0f, 100.0f));
    const EntityHandle nodeFar = createNode(Vector2D(400.0f, 100.0f));
    const EntityHandle villager =
        edm.createNPCWithRaceClass(Vector2D(100.0f, 100.0f), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE(villagerIdx != SIZE_MAX);
    const size_t nearIdx = edm.getIndex(nodeNear);
    BOOST_REQUIRE(nearIdx != SIZE_MAX);

    // First update builds the snapshot; a second update with an unchanged WRM
    // version does not rebuild.
    const size_t rebuilds0 = ai.getHarvestableSnapshotRebuildCount();
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshot().size(), 2u);
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds0 + 1);
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds0 + 1);

    // A harvest command pending across the transition is dropped with the snapshot.
    bus.enqueueHarvest(villager, villagerIdx, nodeNear, static_cast<uint32_t>(nearIdx));
    ai.prepareForStateTransition();
    BOOST_CHECK(ai.getHarvestableSnapshot().empty());

    // The next update rebuilds even though the WRM version did not change.
    ai.assignBehavior(villager, "Wander");
    edm.getTransformByIndex(villagerIdx).position = Vector2D(100.0f, 100.0f);
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshot().size(), 2u);
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds0 + 2);
    BOOST_CHECK(!isDepleted(nodeNear));
    BOOST_CHECK(!isDepleted(nodeFar));

    // Positive control: the same command committed without a transition depletes
    // the node, resets need, and restores the assign-time home role (Wander).
    // Pressure stays below FORAGE_ENTER_THRESHOLD so the Wander executor does not
    // start foraging in the same frame.
    NpcNeedData& need = edm.ensureNpcNeed(villagerIdx);
    need.pressure = 0.5f;
    need.failCount = 2;
    need.returnBehavior = BehaviorType::Idle; // diagnostic only; restore uses homeRole
    edm.getTransformByIndex(villagerIdx).position = Vector2D(100.0f, 100.0f);
    bus.enqueueHarvest(villager, villagerIdx, nodeNear, static_cast<uint32_t>(nearIdx));
    step();
    BOOST_CHECK(isDepleted(nodeNear));
    BOOST_CHECK(!isDepleted(nodeFar));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(villagerIdx), 0.0f);
    BOOST_CHECK_EQUAL(edm.npcNeedSidecar().get(static_cast<uint32_t>(villagerIdx))->failCount, 0);
    BOOST_CHECK(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);
    const uint32_t invIdx = edm.getCharacterDataByIndex(villagerIdx).inventoryIndex;
    BOOST_REQUIRE(invIdx != INVALID_INVENTORY_INDEX);
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(invIdx, oreHandle), 2);

    // Depletion bumps the WRM version: next update rebuilds and excludes the node.
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds0 + 3);
    BOOST_REQUIRE_EQUAL(ai.getHarvestableSnapshot().size(), 1u);
    BOOST_CHECK(ai.getHarvestableSnapshot()[0].handle == nodeFar);
}

BOOST_AUTO_TEST_CASE(ActiveFullInventoryConsumesThenHarvests) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& bus = VoidLight::AICommandBus::Instance();
    auto& events = EventManager::Instance();

    struct ResourceRecord {
        EntityHandle owner;
        VoidLight::ResourceHandle resource;
        int delta;
        std::string reason;
    };
    std::vector<ResourceRecord> resourceEvents;
    events.registerHandler(EventTypeId::ResourceChange, [&](const EventData& data) {
        if (const auto* change = dynamic_cast<const ResourceChangeEvent*>(data.event.get())) {
            resourceEvents.push_back({change->getOwnerHandle(), change->getResourceHandle(),
                change->getQuantityChange(), change->getChangeReason()});
        }
    });

    const Vector2D nodePos(200.0f, 200.0f);
    const EntityHandle node = createNode(nodePos);
    const EntityHandle reserve = createNode(nodePos + Vector2D(200.0f, 0.0f));
    const EntityHandle villager = edm.createNPCWithRaceClass(nodePos, "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE(villagerIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);

    fillInventoryWithOre(villager);
    const uint32_t inventory = edm.getCharacterDataByIndex(villagerIdx).inventoryIndex;
    const int oreFull = edm.getInventoryQuantity(inventory, oreHandle);

    NpcNeedData& need = edm.ensureNpcNeed(villagerIdx);
    need.pressure = 0.95f;
    need.failCount = 4;
    need.retryCooldown = 240.0f;

    const size_t nodeIdx = edm.getIndex(node);
    BOOST_REQUIRE(nodeIdx != SIZE_MAX);
    bus.enqueueHarvest(villager, villagerIdx, node, static_cast<uint32_t>(nodeIdx));
    ai.update(0.016f);
    events.update();

    BOOST_CHECK(isDepleted(node));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(inventory, oreHandle), oreFull);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(villagerIdx), 0.0f);
    const NpcNeedData* after = edm.npcNeedSidecar().get(static_cast<uint32_t>(villagerIdx));
    BOOST_REQUIRE(after != nullptr);
    BOOST_CHECK_EQUAL(after->failCount, 0);
    BOOST_CHECK_EQUAL(after->retryCooldown, 0.0f);
    BOOST_CHECK(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);

    std::vector<ResourceRecord> oreEvents;
    for (const auto& record : resourceEvents) {
        if (record.owner == villager && record.resource == oreHandle) {
            oreEvents.push_back(record);
        }
    }
    BOOST_REQUIRE_EQUAL(oreEvents.size(), 2u);
    BOOST_CHECK_EQUAL(oreEvents[0].reason, "consumed");
    BOOST_CHECK_EQUAL(oreEvents[0].delta, -2);
    BOOST_CHECK_EQUAL(oreEvents[1].reason, "harvested");
    BOOST_CHECK_EQUAL(oreEvents[1].delta, 2);
}

BOOST_AUTO_TEST_CASE(BackgroundFullInventoryDoesNotConsume) {
    auto& edm = EntityDataManager::Instance();
    auto& background = BackgroundSimulationManager::Instance();

    const float activeRadius = background.getActiveRadius();
    const float backgroundRadius = background.getBackgroundRadius();
    BOOST_REQUIRE_LT(activeRadius, backgroundRadius);
    const Vector2D reference(0.0f, 0.0f);
    const Vector2D npcPos((activeRadius + backgroundRadius) * 0.5f, 0.0f);
    BOOST_REQUIRE_GT(npcPos.getX(), activeRadius);
    BOOST_REQUIRE_LT(npcPos.getX(), backgroundRadius);

    const EntityHandle node = createNode(npcPos);
    const EntityHandle reserve = createNode(npcPos + Vector2D(200.0f, 0.0f));
    const EntityHandle villager = edm.createNPCWithRaceClass(npcPos, "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE(villagerIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);

    fillInventoryWithOre(villager);
    const uint32_t inventory = edm.getCharacterDataByIndex(villagerIdx).inventoryIndex;
    const int oreFull = edm.getInventoryQuantity(inventory, oreHandle);

    NpcNeedData& need = edm.ensureNpcNeed(villagerIdx);
    const float seededPressure = 0.50f;
    const float seededCooldown = 12.0f;
    need.pressure = seededPressure;
    need.retryCooldown = seededCooldown;

    const float tick = 1.0f / background.getUpdateRate();
    background.invalidateTiers();
    background.update(reference, tick);

    BOOST_CHECK(edm.getHotDataByIndex(villagerIdx).tier == SimulationTier::Background);
    BOOST_CHECK(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);
    BOOST_CHECK(!isDepleted(node));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(inventory, oreHandle), oreFull);
    const float expectedPressure = std::min(
        1.0f, seededPressure + Behaviors::NEED_PRESSURE_PER_SECOND * tick);
    BOOST_CHECK_CLOSE(need.pressure, expectedPressure, 0.01f);
    BOOST_CHECK_CLOSE(need.retryCooldown, seededCooldown - tick, 0.01f);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(EnvironmentSnapshotTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestDeferredWeatherFillsSnapshotBeforeBatch) {
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    aiMgr.assignBehavior(entity->getHandle(), "Wander");

    // Production WeatherController path: Deferred dispatch, drained by
    // EventManager::update() before AIManager::update() builds the snapshot.
    BOOST_REQUIRE(eventMgr.changeWeather("Stormy", 1.0f, EventManager::DispatchMode::Deferred));
    BOOST_CHECK_EQUAL(eventMgr.getPendingEventCount(), 1u);
    eventMgr.update();
    BOOST_CHECK_EQUAL(eventMgr.getPendingEventCount(), 0u);

    aiMgr.update(0.016f);

    const auto& snap = aiMgr.getEnvironmentSnapshot();
    BOOST_CHECK_CLOSE(snap.detectionScale, 0.55f, 0.01);
    BOOST_CHECK_CLOSE(snap.moveSpeedScale, 0.75f, 0.01);
    BOOST_CHECK_CLOSE(snap.cautionScale, 1.40f, 0.01);
}

BOOST_AUTO_TEST_CASE(TestNightSnapshotFromGameHour) {
    auto& aiMgr = AIManager::Instance();
    GameTimeManager::Instance().setGameHour(22.0f);

    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    aiMgr.assignBehavior(entity->getHandle(), "Wander");

    aiMgr.update(0.016f);

    const auto& snap = aiMgr.getEnvironmentSnapshot();
    BOOST_CHECK_CLOSE(snap.detectionScale, 0.55f, 0.01);
    BOOST_CHECK_CLOSE(snap.moveSpeedScale, 0.90f, 0.01);
}

BOOST_AUTO_TEST_CASE(TestPrepareForStateTransitionResetsWeatherKeepsHandler) {
    auto& aiMgr = AIManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    aiMgr.assignBehavior(entity->getHandle(), "Wander");
    BOOST_REQUIRE(EventManager::Instance().changeWeather(
        "Stormy", 1.0f, EventManager::DispatchMode::Immediate));
    aiMgr.update(0.016f);
    BOOST_CHECK_CLOSE(aiMgr.getEnvironmentSnapshot().moveSpeedScale, 0.75f, 0.01);

    aiMgr.prepareForStateTransition();
    const auto& resetSnap = aiMgr.getEnvironmentSnapshot();
    BOOST_CHECK_CLOSE(resetSnap.detectionScale, 1.0f, 0.01);
    BOOST_CHECK_CLOSE(resetSnap.moveSpeedScale, 1.0f, 0.01);
    BOOST_CHECK_CLOSE(resetSnap.cautionScale, 1.0f, 0.01);

    BOOST_REQUIRE(EventManager::Instance().changeWeather(
        "Stormy", 1.0f, EventManager::DispatchMode::Immediate));
    auto entityAfter = AITestNPC::create(Vector2D(200.0f, 200.0f));
    aiMgr.assignBehavior(entityAfter->getHandle(), "Wander");
    aiMgr.update(0.016f);
    BOOST_CHECK_CLOSE(aiMgr.getEnvironmentSnapshot().moveSpeedScale, 0.75f, 0.01);
    BOOST_CHECK_CLOSE(aiMgr.getEnvironmentSnapshot().detectionScale, 0.55f, 0.01);
}

BOOST_AUTO_TEST_CASE(TestChangeWeatherStormyIsNotCustom) {
    auto& aiMgr = AIManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    aiMgr.assignBehavior(entity->getHandle(), "Wander");
    BOOST_REQUIRE(EventManager::Instance().changeWeather(
        "Stormy", 1.0f, EventManager::DispatchMode::Immediate));

    aiMgr.update(0.016f);

    const auto& snap = aiMgr.getEnvironmentSnapshot();
    BOOST_CHECK_CLOSE(snap.moveSpeedScale, 0.75f, 0.01);
    BOOST_CHECK_CLOSE(snap.detectionScale, 0.55f, 0.01);
    BOOST_CHECK_CLOSE(snap.cautionScale, 1.40f, 0.01);
}

BOOST_AUTO_TEST_CASE(TestFoggySnapshotIgnoresWeatherParams) {
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    aiMgr.assignBehavior(entity->getHandle(), "Wander");

    // Foggy carries visibility 0.2, but the Foggy row already encodes
    // visibility: detection must be the table value (0.45 at noon), not
    // multiplied again by the event's visibility.
    BOOST_REQUIRE(eventMgr.changeWeather("Foggy", 1.0f, EventManager::DispatchMode::Immediate));
    aiMgr.update(0.016f);
    BOOST_CHECK_CLOSE(aiMgr.getEnvironmentSnapshot().detectionScale, 0.45f, 0.01);

    // Switching away and back must restore the same table value.
    BOOST_REQUIRE(eventMgr.changeWeather("Clear", 1.0f, EventManager::DispatchMode::Immediate));
    aiMgr.update(0.016f);
    BOOST_CHECK_CLOSE(aiMgr.getEnvironmentSnapshot().detectionScale, 1.0f, 0.01);

    BOOST_REQUIRE(eventMgr.changeWeather("Foggy", 1.0f, EventManager::DispatchMode::Immediate));
    aiMgr.update(0.016f);
    BOOST_CHECK_CLOSE(aiMgr.getEnvironmentSnapshot().detectionScale, 0.45f, 0.01);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(Slice29RestoreTests, AIManagerEDMFixture)

BOOST_AUTO_TEST_CASE(TestRestoreFactionStanceKeepsHostileAndQuietTimer) {
    auto& aiMgr = AIManager::Instance();
    auto& gameTime = GameTimeManager::Instance();

    aiMgr.setStance(2, 3, FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);
    gameTime.update(1800.0f);

    StanceSaveBlob captured;
    aiMgr.captureFactionStances("generated_99", captured);
    BOOST_CHECK_EQUAL(captured.cells[2][3], static_cast<uint8_t>(FactionStance::Hostile));
    BOOST_CHECK_EQUAL(captured.recovery[2][3].armed, 1);

    aiMgr.prepareForStateTransition();
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);

    float const savedHour = gameTime.getGameHour();
    int const savedDay = gameTime.getGameDay();
    float const savedTotal =
        captured.recovery[2][3].lastDisturbGameTime + 1800.0f;

    // Move the live clock so setGameDay/setGameHour would not reproduce savedTotal.
    gameTime.setGameHour(23.0f);
    BOOST_REQUIRE(std::abs(gameTime.getTotalGameTimeSeconds() - savedTotal) > 0.001f);

    gameTime.restoreSessionClock(savedHour, savedDay, savedTotal);
    BOOST_CHECK_CLOSE(gameTime.getTotalGameTimeSeconds(), savedTotal, 0.001f);
    aiMgr.restoreFactionStances(captured, "generated_99");
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Hostile);

    gameTime.update(1800.0f);
    aiMgr.tickFactionStanceRecovery();
    aiMgr.update(0.016f);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestRestoreFactionStanceMismatchLeavesResetTable) {
    auto& aiMgr = AIManager::Instance();

    aiMgr.setStance(2, 3, FactionStance::Hostile);
    StanceSaveBlob captured;
    aiMgr.captureFactionStances("generated_99", captured);

    aiMgr.prepareForStateTransition();
    aiMgr.restoreFactionStances(captured, "generated_99");
    BOOST_REQUIRE(aiMgr.getStance(2, 3) == FactionStance::Hostile);

    aiMgr.prepareForStateTransition();
    aiMgr.restoreFactionStances(captured, "generated_other");
    BOOST_CHECK(aiMgr.getStance(kMonsterFactionId, 0) == FactionStance::Hostile);
    BOOST_CHECK(aiMgr.getStance(2, 3) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestRestoreCurrentWeatherRainyFillsSnapshot) {
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    auto entity = AITestNPC::create(Vector2D(100.0f, 100.0f));
    aiMgr.assignBehavior(entity->getHandle(), "Wander");

    aiMgr.setCurrentWeather(WeatherType::Rainy);
    BOOST_REQUIRE(eventMgr.changeWeather("Rainy", 1.0f, EventManager::DispatchMode::Immediate));
    aiMgr.update(0.016f);

    BOOST_CHECK(aiMgr.getCurrentWeather() == WeatherType::Rainy);
    const auto& snap = aiMgr.getEnvironmentSnapshot();
    BOOST_CHECK_CLOSE(snap.detectionScale, 0.80f, 0.01);
    BOOST_CHECK_CLOSE(snap.moveSpeedScale, 0.90f, 0.01);
    BOOST_CHECK_CLOSE(snap.cautionScale, 1.15f, 0.01);
}

BOOST_AUTO_TEST_CASE(TestWeatherControllerViewRestoreRainy) {
    WeatherController view;
    BOOST_CHECK(view.getCurrentWeather() == WeatherType::Clear);
    view.setCurrentWeather(WeatherType::Rainy);
    BOOST_CHECK(view.getCurrentWeather() == WeatherType::Rainy);

    BOOST_REQUIRE(EventManager::Instance().changeWeather(
        "Rainy", 1.0f, EventManager::DispatchMode::Immediate));
    WeatherController fresh;
    BOOST_CHECK(fresh.getCurrentWeather() == WeatherType::Clear);
}

BOOST_AUTO_TEST_CASE(TestRestorePlayerHealthHalf) {
    Player player;
    BOOST_CHECK_CLOSE(player.getHealth(), 100.0f, 0.001f);

    HealthSaveBlob health;
    health.hasPlayer = 1;
    health.playerHealth = 50.0f;
    VoidLight::restorePlayerHealth(health, player.getHandle());
    BOOST_CHECK_CLOSE(player.getHealth(), 50.0f, 0.001f);
}

BOOST_AUTO_TEST_SUITE_END()
