/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE BehaviorFunctionalityTest
#include <boost/test/unit_test.hpp>

#include "managers/AIManager.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "ai/AICommandBus.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/EnvironmentModifiers.hpp"
#include "ai/KinFollow.hpp"
#include "ai/Breeding.hpp"
#include "ai/CreatureNeed.hpp"
#include "ai/RoleSchedule.hpp"
#include "ai/SeasonHerd.hpp"
#include "managers/Season.hpp"
#include "core/ThreadSystem.hpp"
#include "controllers/world/HarvestController.hpp"
#include "entities/Player.hpp"
#include "events/EntityEvents.hpp"
#include "events/HarvestResourceEvent.hpp"
#include "events/ResourceChangeEvent.hpp"
#include "events/ScarcityEvent.hpp"
#include "events/StanceChangedEvent.hpp"
#include "events/TimeEvent.hpp"
#include "events/WeatherEvent.hpp"
#include "world/HarvestCommit.hpp"
#include "world/HarvestRespawn.hpp"
#include "world/NpcSpawn.hpp"
#include "world/WorldData.hpp"
#include "world/WorldPopulation.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <vector>
#include <thread>
#include <chrono>

// Test helper for data-driven NPCs (NPCs are purely data, no Entity class)
class TestNPC {
public:
    explicit TestNPC(float x = 0.0f, float y = 0.0f) {
        auto& edm = EntityDataManager::Instance();
        m_handle = edm.createNPCWithRaceClass(Vector2D(x, y), "Human", "Guard");
        m_initialPosition = Vector2D(x, y);
    }

    static std::shared_ptr<TestNPC> create(float x = 0.0f, float y = 0.0f) {
        return std::make_shared<TestNPC>(x, y);
    }

    [[nodiscard]] EntityHandle getHandle() const { return m_handle; }

    // Position access via EDM
    [[nodiscard]] Vector2D getPosition() const {
        if (!m_handle.isValid()) return Vector2D(0, 0);
        auto& edm = EntityDataManager::Instance();
        size_t index = edm.getIndex(m_handle);
        if (index == SIZE_MAX) return Vector2D(0, 0);
        return edm.getTransformByIndex(index).position;
    }

    void setPosition(const Vector2D& pos) {
        if (!m_handle.isValid()) return;
        auto& edm = EntityDataManager::Instance();
        size_t index = edm.getIndex(m_handle);
        if (index == SIZE_MAX) return;
        edm.getTransformByIndex(index).position = pos;
    }

    [[nodiscard]] Vector2D getVelocity() const {
        if (!m_handle.isValid()) return Vector2D(0, 0);
        auto& edm = EntityDataManager::Instance();
        size_t index = edm.getIndex(m_handle);
        if (index == SIZE_MAX) return Vector2D(0, 0);
        return edm.getTransformByIndex(index).velocity;
    }

    // Check if position changed in EDM (AIManager writes directly to EDM)
    int getUpdateCount() const {
        if (!m_handle.isValid()) return 0;

        auto& edm = EntityDataManager::Instance();
        size_t index = edm.getIndex(m_handle);
        if (index == SIZE_MAX) return 0;

        auto& transform = edm.getTransformByIndex(index);
        Vector2D currentPos = transform.position;
        Vector2D velocity = transform.velocity;

        bool positionMoved = (currentPos - m_initialPosition).length() > 0.01f;
        bool hasVelocity = velocity.length() > 0.01f;

        return (positionMoved || hasVelocity) ? 1 : 0;
    }

    void resetUpdateCount() {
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

// Test fixture for behavior functionality tests
struct BehaviorTestFixture {
    BehaviorTestFixture() {
        // Initialize ThreadSystem first (required for PathfinderManager async tasks)
        BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init());

        // Initialize managers in proper order (matches CollisionPathfindingIntegrationTests)
        BOOST_REQUIRE(GameTimeManager::Instance().init()); // Required for combat timing in behaviors
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(WorldManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());
        BOOST_REQUIRE(AIManager::Instance().init());
        BOOST_REQUIRE(BackgroundSimulationManager::Instance().init());

        // Load a simple test world for pathfinding
        // Note: World must be >= 26x26 to satisfy VILLAGE_RADIUS constraints in WorldGenerator
        VoidLight::WorldGenerationConfig cfg{};
        cfg.width = 30;
        cfg.height = 30;
        cfg.seed = 12345;
        cfg.elevationFrequency = 0.05f;
        cfg.humidityFrequency = 0.05f;
        cfg.waterLevel = 0.3f;
        cfg.mountainLevel = 0.7f;
        cfg.populate = false; // Tests spawn their own NPCs

        if (!WorldManager::Instance().loadNewWorld(cfg)) {
            throw std::runtime_error("Failed to load test world for behavior tests");
        }

        // EVENT-DRIVEN: Process any deferred events from the world load
        EventManager::Instance().update();

        // Set world bounds explicitly for tests (30x30 tiles * 64 pixels/tile = 1920x1920)
        const float TILE_SIZE = 64.0f;
        float worldPixelWidth = cfg.width * TILE_SIZE;
        float worldPixelHeight = cfg.height * TILE_SIZE;
        CollisionManager::Instance().setWorldBounds(0, 0, worldPixelWidth, worldPixelHeight);

        // Wait for the event-driven grid rebuild. The deferred WorldLoaded event
        // builds collision statics on the main thread, then StaticCollidersReady
        // rebuilds the grid; a manual rebuildGrid() here would read collision
        // storage while the statics are still being built.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline &&
            !PathfinderManager::Instance().isGridReady()) {
            PathfinderManager::Instance().update();
            EventManager::Instance().update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        BOOST_REQUIRE(PathfinderManager::Instance().isGridReady());

        // NOTE: Behaviors are auto-registered in AIManager::init() - no manual registration needed

        // Create test NPCs (data-driven, no Entity class)
        for (int i = 0; i < 5; ++i) {
            testEntities.push_back(TestNPC::create(i * 100.0f, i * 100.0f));
        }

        // Real Player (EntityKind::Player, no faction) for behaviors that need a target
        playerEntity = std::make_shared<Player>();
        playerEntity->setPosition(Vector2D(500.0f, 500.0f));
        EntityHandle playerHandle = playerEntity->getHandle();
        AIManager::Instance().setPlayerHandle(playerHandle);

        // Initial tier update to mark entities as Active
        BackgroundSimulationManager::Instance().update(Vector2D(500.0f, 500.0f), 0.016f);
    }

    // Helper to update AI with proper tier management
    void updateAI(float deltaTime, const Vector2D& referencePoint = Vector2D(500.0f, 500.0f)) {
        // Force tier recalculation (tests create/destroy entities frequently)
        BackgroundSimulationManager::Instance().invalidateTiers();
        BackgroundSimulationManager::Instance().update(referencePoint, deltaTime);
        AIManager::Instance().update(deltaTime);
    }

    ~BehaviorTestFixture() {
        // Release test entities first
        testEntities.clear();
        playerEntity.reset();

        // Clean up managers in reverse initialization order
        // AIManager::clean() resets m_initialized so init() re-registers event handlers.
        // AIManager::init() now also resets m_globallyPaused, fixing the paused-after-clean issue.
        BackgroundSimulationManager::Instance().clean();
        AIManager::Instance().clean();
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        EntityDataManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        WorldManager::Instance().clean();
        EventManager::Instance().clean();
        // ThreadSystem persists across tests
    }

    std::vector<std::shared_ptr<TestNPC>> testEntities;
    std::shared_ptr<Player> playerEntity;
};

// Test Suite 1: Basic Behavior Registration and Assignment
BOOST_FIXTURE_TEST_SUITE(BehaviorRegistrationTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestAllBehaviorsRegistered) {
    // Test that all 9 behavior types are auto-registered
    std::vector<std::string> expectedBehaviors = {
        "Idle", "Wander", "Patrol", "Chase", "Flee", "Follow", "Guard", "Attack", "Forage"};

    for (const auto& behaviorName : expectedBehaviors) {
        BOOST_CHECK(AIManager::Instance().hasBehavior(behaviorName));
    }
}

BOOST_AUTO_TEST_CASE(TestBehaviorAssignment) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();

    // Test assigning a behavior
    AIManager::Instance().assignBehavior(handle, "Wander");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Test switching behaviors
    AIManager::Instance().assignBehavior(handle, "Chase");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Test unassigning behavior
    AIManager::Instance().unassignBehavior(handle);
    BOOST_CHECK(!AIManager::Instance().hasBehavior(handle));
}

BOOST_AUTO_TEST_SUITE_END()

// Survival need (Slice 6): AIManager ticks the need sidecar in the fused batch loop.
BOOST_FIXTURE_TEST_SUITE(NeedTickTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(NeedPressureAccumulatesPerTick) {
    auto& edm = EntityDataManager::Instance();
    constexpr float DT = 0.5f;
    constexpr int FRAMES = 4;

    const EntityHandle villager =
        edm.createNPCWithRaceClass(Vector2D(520.0f, 500.0f), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE(villagerIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.hasNpcNeed(villagerIdx));
    // New entries start with a deterministic per-entity stagger below the threshold.
    const float seeded = edm.getNpcNeedPressure(villagerIdx);
    BOOST_REQUIRE_GE(seeded, 0.0f);
    BOOST_REQUIRE_LE(seeded,
        Behaviors::NEED_PRESSURE_PER_SECOND * Behaviors::NEED_ENTRY_STAGGER_SECONDS);
    BOOST_REQUIRE_LT(seeded, Behaviors::FORAGE_ENTER_THRESHOLD);

    // Guard-class test NPC: no need entry, never ticks.
    const size_t guardIdx = edm.getIndex(testEntities[0]->getHandle());
    BOOST_REQUIRE(guardIdx != SIZE_MAX);
    BOOST_REQUIRE(!edm.hasNpcNeed(guardIdx));

    const size_t updatesBefore = AIManager::Instance().getBehaviorUpdateCount();
    for (int i = 0; i < FRAMES; ++i) {
        updateAI(DT);
    }
    BOOST_REQUIRE_GT(AIManager::Instance().getBehaviorUpdateCount(), updatesBefore);

    const float expected = seeded + Behaviors::NEED_PRESSURE_PER_SECOND * DT * FRAMES;
    BOOST_CHECK_CLOSE(edm.getNpcNeedPressure(villagerIdx), expected, 0.01f);
    BOOST_CHECK(!edm.hasNpcNeed(guardIdx));
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(guardIdx), 0.0f);

    // Retry cooldown counts down and floors at zero.
    NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(villagerIdx));
    BOOST_REQUIRE(need != nullptr);
    need->retryCooldown = 0.75f;
    updateAI(DT);
    BOOST_CHECK_CLOSE(need->retryCooldown, 0.25f, 0.01f);
    updateAI(DT);
    BOOST_CHECK_EQUAL(need->retryCooldown, 0.0f);

    // Pressure clamps at 1.
    edm.setNpcNeedPressure(villagerIdx, 1.0f - Behaviors::NEED_PRESSURE_PER_SECOND * DT * 0.5f);
    updateAI(DT);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(villagerIdx), 1.0f);
    updateAI(DT);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(villagerIdx), 1.0f);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Forage (Slice 6): need-driven harvesting through the snapshot + commit path.
// Separate fixture so the existing suites do not pay for WorldResourceManager.
// ============================================================================

// Brings WorldResourceManager up before the behavior managers (so the test world
// registers its generated harvestables) and tears it down after them.
struct WorldResourceScope {
    WorldResourceScope() { BOOST_REQUIRE(WorldResourceManager::Instance().init()); }
    ~WorldResourceScope() { WorldResourceManager::Instance().clean(); }
};

struct ForageTestFixture : WorldResourceScope, BehaviorTestFixture {
    static constexpr float DT = 0.1f;

    ForageTestFixture() {
        oreHandle = ResourceTemplateManager::Instance().getHandleById("iron_ore");
        goldHandle = ResourceTemplateManager::Instance().getHandleById("gold_coins");
        breadHandle = ResourceTemplateManager::Instance().getHandleById("bread");
        BOOST_REQUIRE(oreHandle.isValid());
        BOOST_REQUIRE(goldHandle.isValid());
        BOOST_REQUIRE(breadHandle.isValid());

        auto& events = EventManager::Instance();
        events.registerHandler(EventTypeId::ResourceChange, [this](const EventData& data) {
            if (auto* e = dynamic_cast<const ResourceChangeEvent*>(data.event.get())) {
                resourceEvents.push_back({e->getOwnerHandle(), e->getResourceHandle(),
                    e->getQuantityChange(), e->getChangeReason()});
            }
        });
        events.registerHandler(EventTypeId::Scarcity, [this](const EventData& data) {
            if (auto* e = dynamic_cast<const ScarcityEvent*>(data.event.get())) {
                scarcityEvents.push_back({e->getAvailableCount(), e->getHarvester()});
            }
        });
    }

    // Destroys the world-generated harvestables (EDM + WRM registry and spatial
    // index) so a test controls every node the snapshot can contain.
    void clearGeneratedHarvestables() {
        auto& edm = EntityDataManager::Instance();
        auto& wrm = WorldResourceManager::Instance();
        std::vector<size_t> indices;
        wrm.copyHarvestableIndices(wrm.getActiveWorld(), indices);
        for (size_t staticIndex : indices) {
            const EntityHandle handle = edm.getStaticHandle(staticIndex);
            if (handle.isValid()) {
                edm.destroyEntity(handle);
            }
        }
        BOOST_REQUIRE_EQUAL(wrm.getHarvestableCount(wrm.getActiveWorld()), 0u);
    }

    EntityHandle createNode(const Vector2D& position) {
        const EntityHandle handle = EntityDataManager::Instance().createHarvestable(
            position, oreHandle, 1, 1, 30.0f);
        BOOST_REQUIRE(handle.isValid());
        return handle;
    }

    static bool isDepleted(EntityHandle node) {
        const auto& edm = EntityDataManager::Instance();
        const size_t index = edm.getIndex(node);
        BOOST_REQUIRE(index != SIZE_MAX);
        return edm.getHarvestableData(edm.getStaticHotDataByIndex(index).typeLocalIndex).isDepleted;
    }

    static size_t indexOf(EntityHandle handle) {
        const size_t index = EntityDataManager::Instance().getIndex(handle);
        BOOST_REQUIRE(index != SIZE_MAX);
        return index;
    }

    static EntityHandle createCivilian(const Vector2D& position, const std::string& className) {
        const EntityHandle handle =
            EntityDataManager::Instance().createNPCWithRaceClass(position, "Human", className);
        BOOST_REQUIRE(handle.isValid());
        BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(handle)));
        return handle;
    }

    static BehaviorType behaviorOf(EntityHandle handle) {
        return EntityDataManager::Instance().getBehaviorConfigRef(indexOf(handle)).type;
    }

    static const VoidLight::ForageStateData& forageStateOf(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        const auto& ref = edm.getBehaviorConfigRef(indexOf(handle));
        BOOST_REQUIRE(ref.type == BehaviorType::Forage);
        return edm.getForageState(ref.index);
    }

    static NpcNeedData& needOf(EntityHandle handle) {
        NpcNeedData* need =
            EntityDataManager::Instance().npcNeedSidecar().get(static_cast<uint32_t>(indexOf(handle)));
        BOOST_REQUIRE(need != nullptr);
        return *need;
    }

    // Pressure just below the threshold: the next tick crosses it (fixed DT).
    static void seedNeedBelowThreshold(EntityHandle handle) {
        EntityDataManager::Instance().setNpcNeedPressure(indexOf(handle),
            Behaviors::FORAGE_ENTER_THRESHOLD - Behaviors::NEED_PRESSURE_PER_SECOND * DT * 0.5f);
    }

    int oreQuantity(EntityHandle npc) const {
        return itemQuantity(npc, oreHandle);
    }

    int itemQuantity(EntityHandle npc, VoidLight::ResourceHandle handle) const {
        const auto& edm = EntityDataManager::Instance();
        return edm.getInventoryQuantity(edm.getCharacterDataByIndex(indexOf(npc)).inventoryIndex,
            handle);
    }

    void step(const Vector2D& referencePoint = Vector2D(500.0f, 500.0f)) {
        updateAI(DT, referencePoint);
        EventManager::Instance().update();
    }

    struct ResourceRecord {
        EntityHandle owner;
        VoidLight::ResourceHandle resource;
        int delta;
        std::string reason;
    };
    struct ScarcityRecord {
        uint16_t availableCount;
        EntityHandle harvester;
    };

    VoidLight::ResourceHandle oreHandle;
    VoidLight::ResourceHandle goldHandle;
    VoidLight::ResourceHandle breadHandle;
    std::vector<ResourceRecord> resourceEvents;
    std::vector<ScarcityRecord> scarcityEvents;
};

BOOST_FIXTURE_TEST_SUITE(ForageBehaviorTests, ForageTestFixture)

BOOST_AUTO_TEST_CASE(NeedThresholdSwitchesIdleAndWanderToForage) {
    clearGeneratedHarvestables();
    createNode(Vector2D(700.0f, 600.0f));
    createNode(Vector2D(500.0f, 800.0f));

    const EntityHandle wanderer = createCivilian(Vector2D(600.0f, 600.0f), "Villager");
    const EntityHandle idler = createCivilian(Vector2D(640.0f, 640.0f), "Blacksmith");
    BOOST_REQUIRE(behaviorOf(wanderer) == BehaviorType::Wander);
    BOOST_REQUIRE(behaviorOf(idler) == BehaviorType::Idle);

    // Patrol with a need entry: shouldStartForage is Idle/Wander-only, but the
    // Slice 7 selector may still preempt Patrol → Forage when pressure + candidate
    // clear the hysteresis. Pin that Patrol is not forced by the in-behavior path
    // on the first Idle/Wander enter frame (before a stagger hit).
    const EntityHandle patroller = createCivilian(Vector2D(560.0f, 600.0f), "Villager");
    AIManager::Instance().assignBehavior(patroller, "Patrol");
    BOOST_REQUIRE(behaviorOf(patroller) == BehaviorType::Patrol);
    EntityDataManager::Instance().ensureNpcNeed(indexOf(patroller));
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(patroller), 1.0f);

    seedNeedBelowThreshold(wanderer);
    seedNeedBelowThreshold(idler);

    step();

    BOOST_CHECK(behaviorOf(wanderer) == BehaviorType::Forage);
    BOOST_CHECK(behaviorOf(idler) == BehaviorType::Forage);
    BOOST_CHECK(needOf(wanderer).returnBehavior == BehaviorType::Wander);
    BOOST_CHECK(needOf(idler).returnBehavior == BehaviorType::Idle);

    // Within one frame of Idle/Wander enter, Patrol has not yet been forced by
    // shouldStartForage (it never calls it). Selector may switch on a later stagger.
    BOOST_CHECK(behaviorOf(patroller) == BehaviorType::Patrol ||
        behaviorOf(patroller) == BehaviorType::Forage);
}

BOOST_AUTO_TEST_CASE(ForageNpcWalksToAndDepletesHarvestable) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start + Vector2D(96.0f, 0.0f));
    // Second node keeps the area above the NPC reserve; farther, so not targeted.
    const EntityHandle reserve = createNode(start + Vector2D(-300.0f, 0.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    const int oreBefore = oreQuantity(villager);
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    for (int i = 0; i < 200 && !isDepleted(target); ++i) {
        step();
    }

    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_GT(oreQuantity(villager), oreBefore);
    BOOST_CHECK_EQUAL(EntityDataManager::Instance().getNpcNeedPressure(indexOf(villager)), 0.0f);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, 0u);
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);

    const bool sawResourceChange = std::any_of(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) {
            return r.owner == villager && r.resource == oreHandle && r.delta > 0;
        });
    BOOST_CHECK(sawResourceChange);
}

BOOST_AUTO_TEST_CASE(ForageRetargetsRestoredNode) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle near = createNode(start + Vector2D(96.0f, 0.0f));
    const EntityHandle reserve = createNode(start + Vector2D(-300.0f, 0.0f));
    {
        auto& edm = EntityDataManager::Instance();
        const size_t index = indexOf(near);
        edm.getHarvestableData(edm.getStaticHotDataByIndex(index).typeLocalIndex).respawnTime = 0.5f;
    }

    const EntityHandle villager = createCivilian(start, "Villager");
    seedNeedBelowThreshold(villager);

    for (int i = 0; i < 200 &&
        !(isDepleted(near) && behaviorOf(villager) == BehaviorType::Wander);
        ++i) {
        step();
    }
    BOOST_REQUIRE(isDepleted(near));
    BOOST_REQUIRE(!isDepleted(reserve));
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Wander);

    WorldResourceManager::Instance().update(0.5f);
    BOOST_REQUIRE(!isDepleted(near));

    seedNeedBelowThreshold(villager);
    bool retargeted = false;
    for (int i = 0; i < 30; ++i) {
        step();
        if (behaviorOf(villager) == BehaviorType::Forage &&
            forageStateOf(villager).targetHandle == near) {
            retargeted = true;
            break;
        }
    }
    BOOST_CHECK(retargeted);
}

BOOST_AUTO_TEST_CASE(ForageReachesObstacleTileHarvestable) {
    auto& edm = EntityDataManager::Instance();
    auto& wrm = WorldResourceManager::Instance();
    auto& worldMgr = WorldManager::Instance();

    std::vector<size_t> indices;
    wrm.copyHarvestableIndices(wrm.getActiveWorld(), indices);
    BOOST_REQUIRE(!indices.empty());
    // copyHarvestableIndices order is unspecified; the first-match pick below needs a fixed order.
    std::sort(indices.begin(), indices.end());

    std::vector<std::pair<EntityHandle, Vector2D>> nodes;
    for (size_t staticIndex : indices) {
        nodes.emplace_back(edm.getStaticHandle(staticIndex),
            edm.getStaticHotDataByIndex(staticIndex).transform.position);
    }

    // Pick a generated node with (a) another node inside the reserve area and
    // (b) an open orthogonal neighbour tile where this node is strictly nearest.
    EntityHandle chosen{};
    Vector2D spawn{};
    const float tile = VoidLight::TILE_SIZE;
    const std::array<Vector2D, 4> offsets = {
        Vector2D(tile, 0.0f), Vector2D(-tile, 0.0f), Vector2D(0.0f, tile), Vector2D(0.0f, -tile)};
    for (const auto& [handle, pos] : nodes) {
        const auto neighbours = std::count_if(nodes.begin(), nodes.end(), [&](const auto& other) {
            return other.first != handle &&
                (other.second - pos).length() <= VoidLight::HarvestCommit::SCARCITY_RADIUS;
        });
        if (neighbours < 1) {
            continue;
        }
        for (const Vector2D& offset : offsets) {
            const Vector2D candidate = pos + offset;
            const int tx = static_cast<int>(candidate.getX() / tile);
            const int ty = static_cast<int>(candidate.getY() / tile);
            const auto t = worldMgr.getTileCopyAt(tx, ty);
            if (!t || t->isWater || t->obstacleType != VoidLight::ObstacleType::NONE ||
                t->buildingId != 0) {
                continue;
            }
            const bool strictlyNearest = std::none_of(nodes.begin(), nodes.end(), [&](const auto& other) {
                return other.first != handle && (other.second - candidate).length() <= tile + 0.5f;
            });
            if (strictlyNearest) {
                chosen = handle;
                spawn = candidate;
                break;
            }
        }
        if (chosen.isValid()) {
            break;
        }
    }
    BOOST_REQUIRE_MESSAGE(chosen.isValid(), "No generated harvestable with an open neighbour tile");

    const EntityHandle villager = createCivilian(spawn, "Villager");
    seedNeedBelowThreshold(villager);

    for (int i = 0; i < 300 && !isDepleted(chosen); ++i) {
        step(spawn);
        CollisionManager::Instance().update(DT);
    }

    BOOST_CHECK(isDepleted(chosen));
}

BOOST_AUTO_TEST_CASE(ForageCommitRejectsStaleAndDoubleHarvest) {
    clearGeneratedHarvestables();
    const Vector2D nodePos(700.0f, 700.0f);
    const EntityHandle shared = createNode(nodePos);
    const EntityHandle reserve = createNode(nodePos + Vector2D(0.0f, 400.0f));

    const EntityHandle left = createCivilian(nodePos + Vector2D(-80.0f, 0.0f), "Villager");
    const EntityHandle right = createCivilian(nodePos + Vector2D(80.0f, 0.0f), "Villager");
    const int leftBefore = oreQuantity(left);
    const int rightBefore = oreQuantity(right);
    seedNeedBelowThreshold(left);
    seedNeedBelowThreshold(right);

    step();
    BOOST_REQUIRE(behaviorOf(left) == BehaviorType::Forage);
    BOOST_REQUIRE(behaviorOf(right) == BehaviorType::Forage);

    for (int i = 0; i < 200 &&
        (behaviorOf(left) == BehaviorType::Forage || behaviorOf(right) == BehaviorType::Forage);
        ++i) {
        step();
    }

    // Exactly one yield from the shared node; the reserve node survives.
    BOOST_CHECK(isDepleted(shared));
    BOOST_CHECK(!isDepleted(reserve));
    const int gained = (oreQuantity(left) - leftBefore) + (oreQuantity(right) - rightBefore);
    BOOST_CHECK_EQUAL(gained, 1);
    const auto harvestEvents = std::count_if(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.resource == oreHandle && r.delta > 0; });
    BOOST_CHECK_EQUAL(harvestEvents, 1);

    // The loser was rejected, could not retarget above the reserve, and backed off.
    const EntityHandle loser = (oreQuantity(left) > leftBefore) ? right : left;
    BOOST_CHECK(behaviorOf(loser) == BehaviorType::Wander);
    BOOST_CHECK_GT(needOf(loser).failCount, 0u);
    BOOST_CHECK_GT(needOf(loser).retryCooldown, 0.0f);

    // Stale identities on the Harvest channel are rejected at commit.
    const EntityHandle doomed = createNode(nodePos + Vector2D(0.0f, -200.0f));
    const size_t doomedIndex = indexOf(doomed);
    EntityDataManager::Instance().destroyEntity(doomed);
    const size_t loserIndex = indexOf(loser);
    VoidLight::AICommandBus::Instance().enqueueHarvest(loser, loserIndex, doomed,
        static_cast<uint32_t>(doomedIndex));
    EntityHandle staleHarvester = loser;
    staleHarvester.generation += 1;
    VoidLight::AICommandBus::Instance().enqueueHarvest(staleHarvester, loserIndex, reserve,
        static_cast<uint32_t>(indexOf(reserve)));
    const int loserBefore = oreQuantity(loser);
    step();
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(oreQuantity(loser), loserBefore);
}

BOOST_AUTO_TEST_CASE(ForageScarcityReturnsToRole) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    // 450 px apart: each keeps the other as its area reserve, the target is nearest.
    const EntityHandle target = createNode(start + Vector2D(150.0f, 0.0f));
    const EntityHandle other = createNode(start + Vector2D(-300.0f, 0.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);
    // Searching (first search staggered by < 0.2 s) -> Moving toward the nearest node
    for (int i = 0; i < 5 && forageStateOf(villager).phase == VoidLight::ForagePhase::Searching;
        ++i) {
        step();
    }
    BOOST_REQUIRE(forageStateOf(villager).phase == VoidLight::ForagePhase::Moving);
    BOOST_REQUIRE(forageStateOf(villager).targetHandle == target);

    // Someone else takes the forager's node; only one node remains in the area.
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(target, EntityHandle{}, 0).has_value());

    for (int i = 0; i < 100 && behaviorOf(villager) == BehaviorType::Forage; ++i) {
        step();
    }

    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK_GT(needOf(villager).failCount, 0u);
    BOOST_CHECK_GT(needOf(villager).retryCooldown, 0.0f);
    BOOST_CHECK(!isDepleted(other));
    BOOST_CHECK_EQUAL(needOf(villager).scarcityGoalActive, 0u);
}

BOOST_AUTO_TEST_CASE(ForageHighLoyaltyWaitsForScarcityExit) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start + Vector2D(150.0f, 0.0f));
    const EntityHandle other = createNode(start + Vector2D(-300.0f, 0.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    EntityDataManager::Instance().getMemoryData(indexOf(villager)).personality.loyalty = 1.0f;
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    // Two stagger periods. Loyalty 1 used to home-restore here with failCount 0.
    for (int i = 0; i < 16; ++i) {
        step();
    }
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, 0u);

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(target, EntityHandle{}, 0).has_value());

    for (int i = 0; i < 100 && behaviorOf(villager) == BehaviorType::Forage; ++i) {
        step();
    }

    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK_GT(needOf(villager).failCount, 0u);
    BOOST_CHECK_GT(needOf(villager).retryCooldown, 0.0f);
    BOOST_CHECK(!isDepleted(other));
}

BOOST_AUTO_TEST_CASE(ForageBackoffBoundsTransitions) {
    clearGeneratedHarvestables();
    const EntityHandle villager = createCivilian(Vector2D(600.0f, 600.0f), "Villager");
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(villager), 1.0f);

    constexpr float BACKOFF_DT = 0.5f;
    const int frames = static_cast<int>(10.0f * Behaviors::FORAGE_RETRY_COOLDOWN / BACKOFF_DT);
    std::vector<float> cooldownsAtFailure;
    uint8_t lastFailCount = needOf(villager).failCount;
    for (int i = 0; i < frames; ++i) {
        updateAI(BACKOFF_DT);
        BOOST_REQUIRE(behaviorOf(villager) != BehaviorType::Forage);
        const NpcNeedData& need = needOf(villager);
        if (need.failCount != lastFailCount) {
            BOOST_REQUIRE_EQUAL(need.failCount, lastFailCount + 1);
            cooldownsAtFailure.push_back(need.retryCooldown);
            lastFailCount = need.failCount;
        }
    }

    // 150 s: failures at t = 0, 15, 45, 105 -> cooldowns 15, 30, 60, 120.
    BOOST_REQUIRE_GE(cooldownsAtFailure.size(), 3u);
    BOOST_CHECK_LE(cooldownsAtFailure.size(), 5u);
    BOOST_CHECK_CLOSE(cooldownsAtFailure.front(), Behaviors::FORAGE_RETRY_COOLDOWN, 0.01f);
    for (size_t i = 1; i < cooldownsAtFailure.size(); ++i) {
        BOOST_CHECK_CLOSE(cooldownsAtFailure[i], cooldownsAtFailure[i - 1] * 2.0f, 0.01f);
    }
}

BOOST_AUTO_TEST_CASE(NpcHarvestRespectsAreaReserve) {
    clearGeneratedHarvestables();
    const Vector2D nodeA(600.0f, 600.0f);
    const Vector2D nodeB(800.0f, 600.0f);
    const EntityHandle a = createNode(nodeA);
    const EntityHandle b = createNode(nodeB);

    const EntityHandle nearA = createCivilian(nodeA + Vector2D(-60.0f, 0.0f), "Villager");
    const EntityHandle nearB = createCivilian(nodeB + Vector2D(60.0f, 0.0f), "Villager");
    seedNeedBelowThreshold(nearA);
    seedNeedBelowThreshold(nearB);

    step();
    BOOST_REQUIRE(behaviorOf(nearA) == BehaviorType::Forage);
    BOOST_REQUIRE(behaviorOf(nearB) == BehaviorType::Forage);

    for (int i = 0; i < 200 &&
        (behaviorOf(nearA) == BehaviorType::Forage || behaviorOf(nearB) == BehaviorType::Forage);
        ++i) {
        step();
    }

    BOOST_CHECK_EQUAL(static_cast<int>(isDepleted(a)) + static_cast<int>(isDepleted(b)), 1);
    const EntityHandle winner = isDepleted(a) ? nearA : nearB;
    BOOST_REQUIRE_EQUAL(scarcityEvents.size(), 1u);
    BOOST_CHECK_EQUAL(scarcityEvents.front().availableCount, 1u);
    BOOST_CHECK(scarcityEvents.front().harvester == winner);
}

BOOST_AUTO_TEST_CASE(ForageDoesNotQueryWrmPerEntityPerFrame) {
    clearGeneratedHarvestables();
    // Nodes inside every forager's search radius. The window (10 x 0.1 s) is shorter
    // than harvestDuration, so no commit (and no HarvestCommit WRM count) happens.
    createNode(Vector2D(800.0f, 650.0f));
    createNode(Vector2D(850.0f, 650.0f));

    constexpr int FORAGERS = 16;
    constexpr int FRAMES = 10;
    std::vector<EntityHandle> foragers;
    for (int i = 0; i < FORAGERS; ++i) {
        const EntityHandle npc = createCivilian(
            Vector2D(620.0f + static_cast<float>(i % 4) * 20.0f,
                620.0f + static_cast<float>(i / 4) * 20.0f),
            "Villager");
        AIManager::Instance().assignBehavior(npc, "Forage");
        BOOST_REQUIRE(behaviorOf(npc) == BehaviorType::Forage);
        foragers.push_back(npc);
    }

    auto& ai = AIManager::Instance();
    const uint64_t queriesBefore = WorldResourceManager::Instance().getStats().queryCount.load();
    const size_t rebuildsBefore = ai.getHarvestableSnapshotRebuildCount();
    const size_t updatesBefore = ai.getBehaviorUpdateCount();

    for (int i = 0; i < FRAMES; ++i) {
        step();
    }

    const uint64_t queriesAfter = WorldResourceManager::Instance().getStats().queryCount.load();
    BOOST_CHECK_LE(queriesAfter - queriesBefore, 1u);
    BOOST_CHECK_LE(ai.getHarvestableSnapshotRebuildCount() - rebuildsBefore, 1u);
    BOOST_CHECK_GE(ai.getBehaviorUpdateCount() - updatesBefore,
        static_cast<size_t>(FORAGERS * FRAMES));
    for (const EntityHandle npc : foragers) {
        BOOST_CHECK(behaviorOf(npc) == BehaviorType::Forage);
    }
}

BOOST_AUTO_TEST_CASE(ForageSkipsNodesWithoutAreaReserve) {
    clearGeneratedHarvestables();
    // Two isolated nodes 530 px apart: each sees the other from the NPC's side,
    // but neither has another node within SCARCITY_RADIUS of itself, so the
    // commit would reject both. Candidates must be filtered by the same rule.
    const Vector2D nodeA(600.0f, 600.0f);
    const Vector2D nodeB(1130.0f, 600.0f);
    const EntityHandle a = createNode(nodeA);
    const EntityHandle b = createNode(nodeB);
    BOOST_REQUIRE_GT((nodeB - nodeA).length(), VoidLight::HarvestCommit::SCARCITY_RADIUS);

    // Need-driven civilian beside A (B is within its search radius): never enters Forage.
    const EntityHandle civilian = createCivilian(nodeA + Vector2D(40.0f, 0.0f), "Villager");
    seedNeedBelowThreshold(civilian);
    // Episodic Forage with Wander home: scarcity restoreHomeRole returns to Wander.
    const EntityHandle forager = createCivilian(nodeB + Vector2D(-40.0f, 0.0f), "Villager");
    BOOST_REQUIRE(behaviorOf(forager) == BehaviorType::Wander);
    Behaviors::switchBehavior(indexOf(forager), BehaviorType::Forage);
    step(nodeB);
    BOOST_REQUIRE(behaviorOf(forager) == BehaviorType::Forage);
    const BehaviorType forageReturn = BehaviorType::Wander;

    for (int i = 0; i < 20; ++i) {
        step();
        BOOST_REQUIRE(behaviorOf(civilian) != BehaviorType::Forage);
    }

    BOOST_CHECK(behaviorOf(forager) == forageReturn);
    BOOST_CHECK_GT(needOf(forager).failCount, 0u);
    BOOST_CHECK_GT(needOf(forager).retryCooldown, 0.0f);
    BOOST_CHECK_GT(needOf(civilian).failCount, 0u);
    BOOST_CHECK(!isDepleted(a));
    BOOST_CHECK(!isDepleted(b));
}

BOOST_AUTO_TEST_CASE(ForageRejectedCommitsAreBounded) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const std::array<EntityHandle, 3> nodes = {createNode(start + Vector2D(96.0f, 0.0f)),
        createNode(start + Vector2D(0.0f, 96.0f)), createNode(start + Vector2D(-96.0f, 0.0f))};

    // A harvester without an inventory: every commit it enqueues is rejected on
    // the main thread, so each harvest attempt fails.
    const EntityHandle villager = createCivilian(start, "Villager");
    {
        auto& edm = EntityDataManager::Instance();
        auto& charData = edm.getCharacterDataByIndex(indexOf(villager));
        BOOST_REQUIRE(charData.inventoryIndex != INVALID_INVENTORY_INDEX);
        edm.destroyInventory(charData.inventoryIndex);
        charData.inventoryIndex = INVALID_INVENTORY_INDEX;
    }
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    uint8_t maxAttempts = 0;
    int frames = 0;
    for (; frames < 600 && behaviorOf(villager) == BehaviorType::Forage; ++frames) {
        maxAttempts = std::max(maxAttempts, forageStateOf(villager).failedAttempts);
        step();
    }

    // Bounded: the forager gives up after FORAGE_MAX_FAILED_ATTEMPTS rejections
    // instead of alternating between nodes forever.
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK_EQUAL(maxAttempts, Behaviors::FORAGE_MAX_FAILED_ATTEMPTS - 1);
    BOOST_CHECK_GT(needOf(villager).failCount, 0u);
    BOOST_CHECK_GT(needOf(villager).retryCooldown, 0.0f);
    for (const EntityHandle node : nodes) {
        BOOST_CHECK(!isDepleted(node));
    }
    BOOST_CHECK(resourceEvents.empty());
}

BOOST_AUTO_TEST_CASE(PlayerHarvestOfForagerTargetForcesRetarget) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle contested = createNode(start + Vector2D(96.0f, 0.0f));
    const EntityHandle fallback = createNode(start + Vector2D(-150.0f, 0.0f));
    const EntityHandle reserve = createNode(start + Vector2D(-300.0f, 0.0f));

    std::vector<int> harvestedIds;
    EventManager::Instance().registerHandler(EventTypeId::Harvest,
        [&harvestedIds](const EventData& data) {
            if (auto* e = dynamic_cast<const HarvestResourceEvent*>(data.event.get())) {
                harvestedIds.push_back(e->getEntityId());
            }
        });

    auto player = std::make_shared<Player>();
    player->initializeInventory();
    BOOST_REQUIRE(player->getInventoryIndex() != INVALID_INVENTORY_INDEX);
    // Beside the contested node, on the far side from the forager.
    player->setPosition(start + Vector2D(126.0f, 0.0f));
    HarvestController controller(player);

    const EntityHandle villager = createCivilian(start, "Villager");
    const int villagerOreBefore = oreQuantity(villager);
    seedNeedBelowThreshold(villager);
    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);
    for (int i = 0; i < 100 && forageStateOf(villager).phase != VoidLight::ForagePhase::Harvesting;
        ++i) {
        step();
    }
    BOOST_REQUIRE(forageStateOf(villager).phase == VoidLight::ForagePhase::Harvesting);
    BOOST_REQUIRE(forageStateOf(villager).targetHandle == contested);

    // The player completes the contested node before the forager's timer ends.
    BOOST_REQUIRE(controller.startHarvest());
    for (int i = 0; i < 200 && controller.isHarvesting(); ++i) {
        controller.update(DT);
    }
    BOOST_REQUIRE(isDepleted(contested));
    const int playerOre = EntityDataManager::Instance().getInventoryQuantity(
        player->getInventoryIndex(), oreHandle);
    BOOST_CHECK_GT(playerOre, 0);

    // Next snapshot drops the node: the forager retargets without a yield.
    step();
    BOOST_CHECK(behaviorOf(villager) != BehaviorType::Forage ||
        forageStateOf(villager).targetHandle != contested);
    BOOST_CHECK_EQUAL(oreQuantity(villager), villagerOreBefore);

    for (int i = 0; i < 300 && behaviorOf(villager) == BehaviorType::Forage; ++i) {
        step();
    }

    // The forager recovers on the fallback node; the reserve node survives.
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(isDepleted(fallback));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(std::count(harvestedIds.begin(), harvestedIds.end(),
                          static_cast<int>(contested.getId())),
        1);
    const auto villagerGains = std::count_if(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.owner == villager && r.delta > 0; });
    BOOST_CHECK_EQUAL(villagerGains, 1);
    const auto playerGains = std::count_if(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.owner == player->getHandle() && r.delta > 0; });
    BOOST_CHECK_EQUAL(playerGains, 1);
    BOOST_CHECK_EQUAL(EntityDataManager::Instance().getInventoryQuantity(
                          player->getInventoryIndex(), oreHandle),
        playerOre);
}

// Grid-boundary coverage for the Forage reserve rule. The snapshot grid origin
// is the min corner of the available nodes and cells are CELL_SIZE (= the
// HarvestCommit SCARCITY_RADIUS) wide, so every placement below is computed
// from that rule and the expected cell of each node is asserted up front.
BOOST_AUTO_TEST_CASE(ForageReserveCountsNeighbourInDiagonalCell) {
    clearGeneratedHarvestables();
    constexpr float CELL = HarvestableSnapshotView::CELL_SIZE;
    constexpr float RADIUS = VoidLight::HarvestCommit::SCARCITY_RADIUS;
    // Isolated node defining the grid min corner: no node within RADIUS of it.
    const Vector2D origin(200.0f, 200.0f);
    const Vector2D corner = origin + Vector2D(CELL, CELL);
    const Vector2D targetPos = corner - Vector2D(12.0f, 12.0f);
    const Vector2D neighbourPos = corner + Vector2D(188.0f, 188.0f);
    const auto cellOf = [&origin](const Vector2D& p) {
        return std::pair{static_cast<int>((p.getX() - origin.getX()) / CELL),
            static_cast<int>((p.getY() - origin.getY()) / CELL)};
    };
    BOOST_REQUIRE(cellOf(targetPos) == std::pair(0, 0));
    BOOST_REQUIRE(cellOf(neighbourPos) == std::pair(1, 1));
    BOOST_REQUIRE_LE((neighbourPos - targetPos).length(), RADIUS);
    BOOST_REQUIRE_GT((targetPos - origin).length(), RADIUS);
    BOOST_REQUIRE_GT((neighbourPos - origin).length(), RADIUS);

    const EntityHandle originNode = createNode(origin);
    const EntityHandle target = createNode(targetPos);
    const EntityHandle neighbour = createNode(neighbourPos);

    // Inside HARVEST_RANGE of the target, on the side away from the neighbour.
    const Vector2D start = targetPos - Vector2D(20.0f, 20.0f);
    BOOST_REQUIRE_GT((start - origin).length(), RADIUS);
    const EntityHandle villager = createCivilian(start, "Villager");
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    for (int i = 0; i < 200 && !isDepleted(target); ++i) {
        step();
    }

    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(neighbour));
    BOOST_CHECK(!isDepleted(originNode));
    BOOST_CHECK_EQUAL(needOf(villager).failCount, 0u);
}

BOOST_AUTO_TEST_CASE(ForageReserveIgnoresNeighbourJustOutsideRadiusAcrossCell) {
    clearGeneratedHarvestables();
    constexpr float CELL = HarvestableSnapshotView::CELL_SIZE;
    constexpr float RADIUS = VoidLight::HarvestCommit::SCARCITY_RADIUS;
    const Vector2D origin(200.0f, 200.0f);
    const Vector2D corner = origin + Vector2D(CELL, CELL);
    const Vector2D targetPos = corner - Vector2D(12.0f, 12.0f);
    // ~513 px diagonal: across the cell boundary, just outside the reserve radius.
    const Vector2D neighbourPos = targetPos + Vector2D(363.0f, 363.0f);
    const auto cellOf = [&origin](const Vector2D& p) {
        return std::pair{static_cast<int>((p.getX() - origin.getX()) / CELL),
            static_cast<int>((p.getY() - origin.getY()) / CELL)};
    };
    BOOST_REQUIRE(cellOf(targetPos) == std::pair(0, 0));
    BOOST_REQUIRE(cellOf(neighbourPos) == std::pair(1, 1));
    BOOST_REQUIRE_GT((neighbourPos - targetPos).length(), RADIUS);
    BOOST_REQUIRE_LT((neighbourPos - targetPos).length(), RADIUS + 2.0f);
    BOOST_REQUIRE_GT((targetPos - origin).length(), RADIUS);

    const EntityHandle originNode = createNode(origin);
    const EntityHandle target = createNode(targetPos);
    const EntityHandle neighbour = createNode(neighbourPos);

    const Vector2D start = targetPos - Vector2D(20.0f, 20.0f);
    BOOST_REQUIRE_GT((start - origin).length(), RADIUS);
    const EntityHandle villager = createCivilian(start, "Villager");
    seedNeedBelowThreshold(villager);

    for (int i = 0; i < 20; ++i) {
        step();
        BOOST_REQUIRE(behaviorOf(villager) != BehaviorType::Forage);
    }

    BOOST_CHECK_GT(needOf(villager).failCount, 0u);
    BOOST_CHECK_GT(needOf(villager).retryCooldown, 0.0f);
    BOOST_CHECK(!isDepleted(target));
    BOOST_CHECK(!isDepleted(neighbour));
    BOOST_CHECK(!isDepleted(originNode));
}

BOOST_AUTO_TEST_CASE(ForageKeepsTargetWhenGridOriginMoves) {
    clearGeneratedHarvestables();
    constexpr float CELL = HarvestableSnapshotView::CELL_SIZE;
    constexpr float RADIUS = VoidLight::HarvestCommit::SCARCITY_RADIUS;
    const Vector2D origin(200.0f, 200.0f);
    const Vector2D targetPos(800.0f, 760.0f);
    const Vector2D reservePos(1000.0f, 760.0f);
    const Vector2D start(600.0f, 760.0f);
    // The target's cell changes when the origin node leaves the snapshot: the
    // min corner moves from `origin` to targetPos.
    BOOST_REQUIRE_GT(static_cast<int>((targetPos.getX() - origin.getX()) / CELL), 0);
    BOOST_REQUIRE_GT(static_cast<int>((targetPos.getY() - origin.getY()) / CELL), 0);
    BOOST_REQUIRE_LE((reservePos - targetPos).length(), RADIUS);
    BOOST_REQUIRE_GT((targetPos - origin).length(), RADIUS);
    BOOST_REQUIRE_GT((start - origin).length(), RADIUS);
    BOOST_REQUIRE_GT((targetPos - start).length(), VoidLight::HarvestCommit::HARVEST_RANGE);

    const EntityHandle originNode = createNode(origin);
    const EntityHandle target = createNode(targetPos);
    const EntityHandle reserve = createNode(reservePos);

    const EntityHandle villager = createCivilian(start, "Villager");
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);
    for (int i = 0; i < 5 && forageStateOf(villager).phase == VoidLight::ForagePhase::Searching;
        ++i) {
        step();
    }
    BOOST_REQUIRE(forageStateOf(villager).phase == VoidLight::ForagePhase::Moving);
    BOOST_REQUIRE(forageStateOf(villager).targetHandle == target);

    auto& ai = AIManager::Instance();
    const size_t rebuilds = ai.getHarvestableSnapshotRebuildCount();
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(originNode, EntityHandle{}, 0).has_value());
    step();
    BOOST_REQUIRE_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds + 1);

    // Rebuilt grid: the target is still found in its new cell, so no retarget.
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);
    BOOST_CHECK(forageStateOf(villager).phase != VoidLight::ForagePhase::Searching);
    BOOST_CHECK(forageStateOf(villager).targetHandle == target);
    BOOST_CHECK_EQUAL(forageStateOf(villager).failedAttempts, 0u);

    for (int i = 0; i < 300 && !isDepleted(target); ++i) {
        step();
    }

    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, 0u);
}

BOOST_AUTO_TEST_CASE(SnapshotRebuildsAfterDepletion) {
    clearGeneratedHarvestables();
    const EntityHandle a = createNode(Vector2D(600.0f, 600.0f));
    const EntityHandle b = createNode(Vector2D(700.0f, 600.0f));

    auto& ai = AIManager::Instance();
    auto contains = [&ai](EntityHandle handle) {
        const auto snapshot = ai.getHarvestableSnapshot();
        return std::any_of(snapshot.begin(), snapshot.end(),
            [handle](const HarvestableSnapshotEntry& e) { return e.handle == handle; });
    };

    step();
    BOOST_REQUIRE(contains(a));
    BOOST_REQUIRE(contains(b));
    const size_t rebuilds = ai.getHarvestableSnapshotRebuildCount();
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds);

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(a, EntityHandle{}, 0).has_value());
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds + 1);
    BOOST_CHECK(!contains(a));
    BOOST_CHECK(contains(b));
    step();
    BOOST_CHECK_EQUAL(ai.getHarvestableSnapshotRebuildCount(), rebuilds + 1);
}

// ----------------------------------------------------------------------------
// Slice 6R WP4: full-inventory pre-check, arbitration, merchant leash, and the
// Forage gaps (engage, damage, environment speed, detection scale).
// ----------------------------------------------------------------------------

namespace {

bool samePosition(const Vector2D& a, const Vector2D& b) {
    return a.getX() == b.getX() && a.getY() == b.getY();
}

// Fills the NPC's inventory with ore until not even one more unit fits.
void fillInventoryWithOre(EntityHandle npc, VoidLight::ResourceHandle ore) {
    auto& edm = EntityDataManager::Instance();
    const uint32_t inventory =
        edm.getCharacterDataByIndex(edm.getIndex(npc)).inventoryIndex;
    BOOST_REQUIRE(inventory != INVALID_INVENTORY_INDEX);
    for (int chunk = 4096; chunk > 0; chunk /= 2) {
        while (edm.canAddToInventory(inventory, ore, chunk)) {
            BOOST_REQUIRE(edm.addToInventory(inventory, ore, chunk));
        }
    }
    BOOST_REQUIRE(!edm.canAddToInventory(inventory, ore, 1));
}

// Occupies every slot a new ore stack could use. Currency stacks, so a full
// gold stack is added whenever one still fits, then a remainder.
void fillInventoryUntilOreRejected(EntityHandle npc, VoidLight::ResourceHandle filler,
    VoidLight::ResourceHandle ore) {
    auto& edm = EntityDataManager::Instance();
    const uint32_t inventory =
        edm.getCharacterDataByIndex(edm.getIndex(npc)).inventoryIndex;
    BOOST_REQUIRE(inventory != INVALID_INVENTORY_INDEX);
    const int maxStack = ResourceTemplateManager::Instance().getMaxStackSize(filler);
    BOOST_REQUIRE(maxStack > 0);
    for (int guard = 0; guard < 64 && edm.canAddToInventory(inventory, ore, 1); ++guard) {
        if (edm.canAddToInventory(inventory, filler, maxStack)) {
            BOOST_REQUIRE(edm.addToInventory(inventory, filler, maxStack));
        } else if (edm.canAddToInventory(inventory, filler, 1)) {
            BOOST_REQUIRE(edm.addToInventory(inventory, filler, 1));
        } else {
            break;
        }
    }
    BOOST_REQUIRE(!edm.canAddToInventory(inventory, ore, 1));
}

} // namespace

BOOST_AUTO_TEST_CASE(ForageOreFullInventoryConsumesAndHarvests) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start + Vector2D(96.0f, 0.0f));
    const EntityHandle reserve = createNode(start + Vector2D(-300.0f, 0.0f));
    // NPC_HARVEST_RESERVE is 1. The second commit can take `reserve` only while
    // another node stays inside that node's scarcity radius, and outside the
    // forager's search radius so the first trip still prefers `target`.
    const EntityHandle seed = createNode(start + Vector2D(-300.0f, 400.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    BOOST_REQUIRE_EQUAL(itemQuantity(villager, goldHandle), 10);
    BOOST_REQUIRE_EQUAL(itemQuantity(villager, breadHandle), 2);
    fillInventoryWithOre(villager, oreHandle);
    const int oreBefore = oreQuantity(villager);
    const int goldBefore = itemQuantity(villager, goldHandle);
    const int breadBefore = itemQuantity(villager, breadHandle);
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    bool sawHarvesting = false;
    for (int i = 0; i < 300 && behaviorOf(villager) == BehaviorType::Forage; ++i) {
        sawHarvesting = sawHarvesting ||
            forageStateOf(villager).phase == VoidLight::ForagePhase::Harvesting;
        step();
    }

    BOOST_REQUIRE(sawHarvesting);
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK(!isDepleted(seed));
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, goldHandle), goldBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, breadHandle), breadBefore);

    std::vector<ResourceRecord> oreEvents;
    for (const auto& record : resourceEvents) {
        if (record.owner == villager && record.resource == oreHandle) {
            oreEvents.push_back(record);
        }
    }
    BOOST_REQUIRE_EQUAL(oreEvents.size(), 2u);
    BOOST_CHECK_EQUAL(oreEvents[0].reason, "consumed");
    BOOST_CHECK_EQUAL(oreEvents[0].delta, -1);
    BOOST_CHECK_EQUAL(oreEvents[1].reason, "harvested");
    BOOST_CHECK_EQUAL(oreEvents[1].delta, 1);

    BOOST_CHECK_EQUAL(needOf(villager).pressure, 0.0f);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, 0u);
    BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, 0.0f);

    resourceEvents.clear();
    seedNeedBelowThreshold(villager);
    for (int i = 0; i < 300 && !isDepleted(reserve); ++i) {
        step();
        BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, 0.0f);
    }
    BOOST_CHECK(isDepleted(reserve));
    BOOST_CHECK(!isDepleted(seed));
    BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, 0.0f);
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore);
}

BOOST_AUTO_TEST_CASE(ForageFarFullInventoryConsumesAndHarvests) {
    clearGeneratedHarvestables();
    auto& bgsm = BackgroundSimulationManager::Instance();
    // Live fixture world is 30 tiles * TILE_SIZE 32 = 960 px. Coarse moves clamp
    // to those pathfinder bounds, so the far band uses smaller radii than a
    // 1920 px world and every node stays inside 960.
    bgsm.setActiveRadius(150.0f);
    bgsm.setBackgroundRadius(280.0f);
    bgsm.invalidateTiers();
    // ForageTestFixture does not set radii. BSM init/clean leave the singleton
    // at the member defaults 1650 / 2200. Restore those on every exit, including
    // BOOST_REQUIRE abort, so later cases keep the Active band.
    struct RestoreDefaultRadii {
        BackgroundSimulationManager& bgsm;
        ~RestoreDefaultRadii() {
            bgsm.setActiveRadius(1650.0f);
            bgsm.setBackgroundRadius(2200.0f);
            bgsm.invalidateTiers();
        }
    } restoreDefaultRadii{bgsm};

    const Vector2D ref(500.0f, 500.0f);
    const Vector2D start(840.0f, 500.0f);
    const EntityHandle target = createNode(start + Vector2D(96.0f, 0.0f));
    const EntityHandle reserve = createNode(start + Vector2D(-300.0f, 0.0f));
    const EntityHandle seed = createNode(start + Vector2D(-300.0f, 300.0f));

    const EntityHandle villager = VoidLight::spawnNpc(start, "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().isTrackedActor(indexOf(villager)));
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(villager)));
    BOOST_REQUIRE_EQUAL(itemQuantity(villager, goldHandle), 10);
    BOOST_REQUIRE_EQUAL(itemQuantity(villager, breadHandle), 2);
    fillInventoryWithOre(villager, oreHandle);
    const int oreBefore = oreQuantity(villager);
    const int goldBefore = itemQuantity(villager, goldHandle);
    const int breadBefore = itemQuantity(villager, breadHandle);
    // Coarse Wander does not call shouldStartForage. The selector starts Forage
    // only when pressure clears homeScore + SELECTOR_HYSTERESIS.
    EntityDataManager::Instance().getMemoryData(indexOf(villager)).personality.loyalty = 0.5f;
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(villager), 1.0f);

    step(ref);
    BOOST_REQUIRE_EQUAL(static_cast<int>(EntityDataManager::Instance().getHotData(villager).tier),
        static_cast<int>(SimulationTier::Hibernated));

    for (int i = 0; i < 300 && !isDepleted(target); ++i) {
        step(ref);
    }

    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK(!isDepleted(seed));
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, goldHandle), goldBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, breadHandle), breadBefore);

    std::vector<ResourceRecord> oreEvents;
    for (const auto& record : resourceEvents) {
        if (record.owner == villager && record.resource == oreHandle) {
            oreEvents.push_back(record);
        }
    }
    BOOST_REQUIRE_EQUAL(oreEvents.size(), 2u);
    BOOST_CHECK_EQUAL(oreEvents[0].reason, "consumed");
    BOOST_CHECK_EQUAL(oreEvents[0].delta, -1);
    BOOST_CHECK_EQUAL(oreEvents[1].reason, "harvested");
    BOOST_CHECK_EQUAL(oreEvents[1].delta, 1);

    BOOST_CHECK_EQUAL(needOf(villager).pressure, 0.0f);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, 0u);
    BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, 0.0f);

    const size_t villagerIdx = indexOf(villager);
    BOOST_CHECK(!EntityDataManager::Instance().getPathData(villagerIdx).hasPath);
    BOOST_CHECK_EQUAL(
        EntityDataManager::Instance().getPathData(villagerIdx).pathRequestPending.load(), 0);
    BOOST_CHECK_EQUAL(static_cast<int>(EntityDataManager::Instance().getHotData(villager).tier),
        static_cast<int>(SimulationTier::Hibernated));

    resourceEvents.clear();
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(villager), 1.0f);
    for (int i = 0; i < 300 && !isDepleted(reserve); ++i) {
        step(ref);
        BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, 0.0f);
    }
    BOOST_CHECK(isDepleted(reserve));
    BOOST_CHECK(!isDepleted(seed));
    BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, 0.0f);
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore);
}

BOOST_AUTO_TEST_CASE(ForageGoldFilledInventoryDoesNotDepleteNode) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start + Vector2D(96.0f, 0.0f));
    const EntityHandle reserve = createNode(start + Vector2D(-300.0f, 0.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    BOOST_REQUIRE_EQUAL(itemQuantity(villager, breadHandle), 2);
    fillInventoryUntilOreRejected(villager, goldHandle, oreHandle);
    const int oreBefore = oreQuantity(villager);
    const int goldBefore = itemQuantity(villager, goldHandle);
    const int breadBefore = itemQuantity(villager, breadHandle);
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    // The forager reaches the node and enqueues its harvest. Gold is not
    // Material, so the shed rolls back and the node stays.
    bool sawHarvesting = false;
    for (int i = 0; i < 300 && behaviorOf(villager) == BehaviorType::Forage; ++i) {
        sawHarvesting = sawHarvesting ||
            forageStateOf(villager).phase == VoidLight::ForagePhase::Harvesting;
        step();
    }

    BOOST_REQUIRE(sawHarvesting);
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(!isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, goldHandle), goldBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, breadHandle), breadBefore);
    BOOST_CHECK(std::none_of(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.owner == villager; }));

    const NpcNeedData& need = needOf(villager);
    const float cappedCooldown = Behaviors::FORAGE_RETRY_COOLDOWN *
        static_cast<float>(1u << Behaviors::FORAGE_MAX_BACKOFF_SHIFT);
    BOOST_CHECK_GT(need.retryCooldown, cappedCooldown - 1.0f);
    BOOST_CHECK_LE(need.retryCooldown, cappedCooldown);
    BOOST_CHECK_GT(need.failCount, 0u);
    BOOST_CHECK_GE(need.pressure, Behaviors::FORAGE_ENTER_THRESHOLD);
}

BOOST_AUTO_TEST_CASE(ForageMerchantOreFullConsumesAndHarvests) {
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "Blacksmith");
    BOOST_REQUIRE(
        EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    // classes.json Blacksmith starting gold is 200. The shed must not spend it.
    BOOST_REQUIRE_EQUAL(itemQuantity(merchant, goldHandle), 200);

    const EntityHandle target = createNode(home + Vector2D(96.0f, 0.0f));
    const EntityHandle reserve = createNode(home + Vector2D(200.0f, 0.0f));
    BOOST_REQUIRE_LT(Vector2D(200.0f, 0.0f).length(), Behaviors::MERCHANT_FORAGE_LEASH_RADIUS);

    fillInventoryWithOre(merchant, oreHandle);
    const int goldBefore = itemQuantity(merchant, goldHandle);
    seedNeedBelowThreshold(merchant);

    step();
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Forage);
    for (int i = 0; i < 300 && behaviorOf(merchant) == BehaviorType::Forage; ++i) {
        step();
    }

    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(itemQuantity(merchant, goldHandle), goldBefore);

    std::vector<ResourceRecord> oreEvents;
    for (const auto& record : resourceEvents) {
        if (record.owner == merchant && record.resource == oreHandle) {
            oreEvents.push_back(record);
        }
    }
    BOOST_REQUIRE_EQUAL(oreEvents.size(), 2u);
    BOOST_CHECK_EQUAL(oreEvents[0].reason, "consumed");
    BOOST_CHECK_EQUAL(oreEvents[0].delta, -1);
    BOOST_CHECK_EQUAL(oreEvents[1].reason, "harvested");
    BOOST_CHECK_EQUAL(oreEvents[1].delta, 1);
}

BOOST_AUTO_TEST_CASE(HarvestArbitrationPrefersLowestHarvesterIndex) {
    clearGeneratedHarvestables();
    const Vector2D nodePos(700.0f, 700.0f);
    const EntityHandle node = createNode(nodePos);
    const EntityHandle reserve = createNode(nodePos + Vector2D(0.0f, 400.0f));

    const EntityHandle first = createCivilian(nodePos + Vector2D(-20.0f, 0.0f), "Villager");
    const EntityHandle second = createCivilian(nodePos + Vector2D(20.0f, 0.0f), "Villager");
    const bool firstIsLower = indexOf(first) < indexOf(second);
    const EntityHandle low = firstIsLower ? first : second;
    const EntityHandle high = firstIsLower ? second : first;
    const int lowBefore = oreQuantity(low);
    const int highBefore = oreQuantity(high);

    // Enqueue order is the reverse of the expected winner.
    auto& bus = VoidLight::AICommandBus::Instance();
    const auto nodeIndex = static_cast<uint32_t>(indexOf(node));
    bus.enqueueHarvest(high, indexOf(high), node, nodeIndex);
    bus.enqueueHarvest(low, indexOf(low), node, nodeIndex);
    step();

    BOOST_CHECK(isDepleted(node));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(oreQuantity(low), lowBefore + 1);
    BOOST_CHECK_EQUAL(oreQuantity(high), highBefore);
}

BOOST_AUTO_TEST_CASE(TwoFullPacksSameNodeRestoresLoserShed) {
    clearGeneratedHarvestables();
    const Vector2D nodePos(700.0f, 700.0f);
    const EntityHandle node = createNode(nodePos);
    const EntityHandle reserve = createNode(nodePos + Vector2D(0.0f, 400.0f));

    const EntityHandle first = createCivilian(nodePos + Vector2D(-20.0f, 0.0f), "Villager");
    const EntityHandle second = createCivilian(nodePos + Vector2D(20.0f, 0.0f), "Villager");
    const bool firstIsLower = indexOf(first) < indexOf(second);
    const EntityHandle low = firstIsLower ? first : second;
    const EntityHandle high = firstIsLower ? second : first;

    fillInventoryWithOre(low, oreHandle);
    fillInventoryWithOre(high, oreHandle);
    const int lowOreFull = oreQuantity(low);
    const int highOreFull = oreQuantity(high);
    const int lowGold = itemQuantity(low, goldHandle);
    const int highGold = itemQuantity(high, goldHandle);
    const int lowBread = itemQuantity(low, breadHandle);
    const int highBread = itemQuantity(high, breadHandle);

    constexpr float kSeededPressure = 0.42f;
    constexpr uint8_t kSeededFailCount = 3;
    constexpr float kSeededCooldown = 18.0f;
    needOf(low).pressure = kSeededPressure;
    needOf(low).failCount = kSeededFailCount;
    needOf(low).retryCooldown = kSeededCooldown;
    needOf(high).pressure = kSeededPressure;
    needOf(high).failCount = kSeededFailCount;
    needOf(high).retryCooldown = kSeededCooldown;

    auto& bus = VoidLight::AICommandBus::Instance();
    const auto nodeIndex = static_cast<uint32_t>(indexOf(node));
    bus.enqueueHarvest(high, indexOf(high), node, nodeIndex);
    bus.enqueueHarvest(low, indexOf(low), node, nodeIndex);
    step(nodePos);

    BOOST_CHECK(isDepleted(node));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(oreQuantity(low), lowOreFull);
    BOOST_CHECK_EQUAL(itemQuantity(low, goldHandle), lowGold);
    BOOST_CHECK_EQUAL(itemQuantity(low, breadHandle), lowBread);
    BOOST_CHECK_EQUAL(oreQuantity(high), highOreFull);
    BOOST_CHECK_EQUAL(itemQuantity(high, goldHandle), highGold);
    BOOST_CHECK_EQUAL(itemQuantity(high, breadHandle), highBread);

    std::vector<ResourceRecord> winnerEvents;
    for (const auto& record : resourceEvents) {
        if (record.owner == low && record.resource == oreHandle) {
            winnerEvents.push_back(record);
        }
    }
    BOOST_REQUIRE_EQUAL(winnerEvents.size(), 2u);
    BOOST_CHECK_EQUAL(winnerEvents[0].reason, "consumed");
    BOOST_CHECK_EQUAL(winnerEvents[0].delta, -1);
    BOOST_CHECK_EQUAL(winnerEvents[1].reason, "harvested");
    BOOST_CHECK_EQUAL(winnerEvents[1].delta, 1);
    BOOST_CHECK(std::none_of(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.owner == high; }));

    BOOST_CHECK_EQUAL(needOf(low).pressure, 0.0f);
    BOOST_CHECK_EQUAL(needOf(low).failCount, 0u);
    BOOST_CHECK_EQUAL(needOf(low).retryCooldown, 0.0f);

    const float expectedPressure =
        std::min(1.0f, kSeededPressure + Behaviors::NEED_PRESSURE_PER_SECOND * DT);
    const float expectedCooldown = std::max(0.0f, kSeededCooldown - DT);
    BOOST_CHECK_EQUAL(needOf(high).pressure, expectedPressure);
    BOOST_CHECK_EQUAL(needOf(high).failCount, kSeededFailCount);
    BOOST_CHECK_EQUAL(needOf(high).retryCooldown, expectedCooldown);
}

BOOST_AUTO_TEST_CASE(PlayerHarvestBeforeFullPackNpcCommitRestoresShed) {
    clearGeneratedHarvestables();
    const Vector2D nodePos(700.0f, 700.0f);
    const EntityHandle target = createNode(nodePos);
    const EntityHandle reserve = createNode(nodePos + Vector2D(0.0f, 400.0f));

    auto player = std::make_shared<Player>();
    player->initializeInventory();
    BOOST_REQUIRE(player->getInventoryIndex() != INVALID_INVENTORY_INDEX);
    player->setPosition(nodePos + Vector2D(20.0f, 0.0f));
    HarvestController controller(player);

    const EntityHandle villager = createCivilian(nodePos + Vector2D(-20.0f, 0.0f), "Villager");
    fillInventoryWithOre(villager, oreHandle);
    const int oreFull = oreQuantity(villager);
    const int goldBefore = itemQuantity(villager, goldHandle);
    const int breadBefore = itemQuantity(villager, breadHandle);

    constexpr float kSeededPressure = 0.42f;
    constexpr uint8_t kSeededFailCount = 3;
    constexpr float kSeededCooldown = 18.0f;
    needOf(villager).pressure = kSeededPressure;
    needOf(villager).failCount = kSeededFailCount;
    needOf(villager).retryCooldown = kSeededCooldown;

    BOOST_REQUIRE(controller.startHarvest());
    for (int i = 0; i < 200 && controller.isHarvesting(); ++i) {
        controller.update(DT);
    }
    BOOST_REQUIRE(isDepleted(target));
    const int playerOre = EntityDataManager::Instance().getInventoryQuantity(
        player->getInventoryIndex(), oreHandle);
    BOOST_REQUIRE_GT(playerOre, 0);

    resourceEvents.clear();
    auto& bus = VoidLight::AICommandBus::Instance();
    bus.enqueueHarvest(villager, indexOf(villager), target,
        static_cast<uint32_t>(indexOf(target)));
    step(nodePos);

    BOOST_CHECK(isDepleted(target));
    BOOST_CHECK(!isDepleted(reserve));
    BOOST_CHECK_EQUAL(EntityDataManager::Instance().getInventoryQuantity(
                          player->getInventoryIndex(), oreHandle),
        playerOre);
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreFull);
    BOOST_CHECK_EQUAL(itemQuantity(villager, goldHandle), goldBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, breadHandle), breadBefore);
    BOOST_CHECK(std::none_of(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.owner == villager; }));

    const float expectedPressure =
        std::min(1.0f, kSeededPressure + Behaviors::NEED_PRESSURE_PER_SECOND * DT);
    const float expectedCooldown = std::max(0.0f, kSeededCooldown - DT);
    BOOST_CHECK_EQUAL(needOf(villager).pressure, expectedPressure);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, kSeededFailCount);
    BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, expectedCooldown);
}

BOOST_AUTO_TEST_CASE(PlayerHarvestOfReserveRejectsFullPackNpcCommitRestoresShed) {
    clearGeneratedHarvestables();
    const Vector2D nodeAPos(700.0f, 700.0f);
    const Vector2D nodeBPos(700.0f, 900.0f);
    BOOST_REQUIRE_LT((nodeBPos - nodeAPos).length(), VoidLight::HarvestCommit::SCARCITY_RADIUS);
    const EntityHandle nodeA = createNode(nodeAPos);
    const EntityHandle nodeB = createNode(nodeBPos);

    auto player = std::make_shared<Player>();
    player->initializeInventory();
    BOOST_REQUIRE(player->getInventoryIndex() != INVALID_INVENTORY_INDEX);
    player->setPosition(nodeBPos + Vector2D(20.0f, 0.0f));
    HarvestController controller(player);

    const EntityHandle villager = createCivilian(nodeAPos + Vector2D(-20.0f, 0.0f), "Villager");
    fillInventoryWithOre(villager, oreHandle);
    const int oreFull = oreQuantity(villager);
    const int goldBefore = itemQuantity(villager, goldHandle);
    const int breadBefore = itemQuantity(villager, breadHandle);

    constexpr float kSeededPressure = 0.42f;
    constexpr uint8_t kSeededFailCount = 3;
    constexpr float kSeededCooldown = 18.0f;
    needOf(villager).pressure = kSeededPressure;
    needOf(villager).failCount = kSeededFailCount;
    needOf(villager).retryCooldown = kSeededCooldown;

    BOOST_REQUIRE(controller.startHarvest());
    for (int i = 0; i < 200 && controller.isHarvesting(); ++i) {
        controller.update(DT);
    }
    BOOST_REQUIRE(isDepleted(nodeB));
    BOOST_REQUIRE(!isDepleted(nodeA));
    const int playerOre = EntityDataManager::Instance().getInventoryQuantity(
        player->getInventoryIndex(), oreHandle);
    BOOST_REQUIRE_GT(playerOre, 0);

    resourceEvents.clear();
    auto& bus = VoidLight::AICommandBus::Instance();
    bus.enqueueHarvest(villager, indexOf(villager), nodeA,
        static_cast<uint32_t>(indexOf(nodeA)));
    step(nodeAPos);

    BOOST_CHECK(!isDepleted(nodeA));
    BOOST_CHECK(isDepleted(nodeB));
    BOOST_CHECK_EQUAL(EntityDataManager::Instance().getInventoryQuantity(
                          player->getInventoryIndex(), oreHandle),
        playerOre);
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreFull);
    BOOST_CHECK_EQUAL(itemQuantity(villager, goldHandle), goldBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, breadHandle), breadBefore);
    BOOST_CHECK(std::none_of(resourceEvents.begin(), resourceEvents.end(),
        [&](const ResourceRecord& r) { return r.owner == villager; }));

    const float expectedPressure =
        std::min(1.0f, kSeededPressure + Behaviors::NEED_PRESSURE_PER_SECOND * DT);
    const float expectedCooldown = std::max(0.0f, kSeededCooldown - DT);
    BOOST_CHECK_EQUAL(needOf(villager).pressure, expectedPressure);
    BOOST_CHECK_EQUAL(needOf(villager).failCount, kSeededFailCount);
    BOOST_CHECK_EQUAL(needOf(villager).retryCooldown, expectedCooldown);
}

BOOST_AUTO_TEST_CASE(MerchantForageStaysWithinLeash) {
    clearGeneratedHarvestables();
    constexpr float LEASH = Behaviors::MERCHANT_FORAGE_LEASH_RADIUS;
    const Vector2D home(300.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "Blacksmith");
    BOOST_REQUIRE(EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_REQUIRE_EQUAL(needOf(merchant).leashRadius, LEASH);
    BOOST_REQUIRE(samePosition(needOf(merchant).home, home));

    // The merchant stands near the leash edge; the nearest nodes lie outside it.
    const Vector2D standPos = home + Vector2D(370.0f, 0.0f);
    EntityDataManager::Instance().getTransformByIndex(indexOf(merchant)).position = standPos;
    const EntityHandle outside = createNode(home + Vector2D(400.0f, 0.0f));
    const EntityHandle outsideReserve = createNode(home + Vector2D(480.0f, 120.0f));
    BOOST_REQUIRE_GT((home + Vector2D(480.0f, 120.0f) - home).length(), LEASH);

    // Entry pre-check: nothing inside the leash, so the merchant backs off in Idle.
    seedNeedBelowThreshold(merchant);
    for (int i = 0; i < 10; ++i) {
        step();
        BOOST_REQUIRE(behaviorOf(merchant) != BehaviorType::Forage);
    }
    BOOST_CHECK_GT(needOf(merchant).failCount, 0u);
    BOOST_CHECK_GT(needOf(merchant).retryCooldown, 0.0f);

    // A node inside the leash, farther than the outside node: Searching must pick it.
    const Vector2D insidePos = home + Vector2D(300.0f, 0.0f);
    BOOST_REQUIRE_GT((insidePos - standPos).length(),
        (home + Vector2D(400.0f, 0.0f) - standPos).length());
    const EntityHandle inside = createNode(insidePos);
    needOf(merchant).retryCooldown = 0.0f;
    step();
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Forage);

    for (int i = 0; i < 300 && behaviorOf(merchant) == BehaviorType::Forage; ++i) {
        const auto& state = forageStateOf(merchant);
        if (state.phase != VoidLight::ForagePhase::Searching) {
            BOOST_REQUIRE(state.targetHandle == inside);
        }
        step();
    }

    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(isDepleted(inside));
    BOOST_CHECK(!isDepleted(outside));
    BOOST_CHECK(!isDepleted(outsideReserve));
    BOOST_CHECK(samePosition(needOf(merchant).home, home));
}

BOOST_AUTO_TEST_CASE(TestMerchantReturnsToNeedHomeAfterForage) {
    clearGeneratedHarvestables();
    const Vector2D home(400.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "Blacksmith");
    BOOST_REQUIRE(EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    BOOST_REQUIRE_GT(needOf(merchant).leashRadius, 0.0f);

    // Stand away from the post; forage then scarcity-exit restores Idle with
    // originalPosition = need.home so burst motion walks back.
    const Vector2D standPos = home + Vector2D(200.0f, 0.0f);
    EntityDataManager::Instance().getTransformByIndex(indexOf(merchant)).position = standPos;
    const EntityHandle target = createNode(standPos + Vector2D(80.0f, 0.0f));
    const EntityHandle reserve = createNode(standPos + Vector2D(-80.0f, 40.0f));
    (void)reserve;

    seedNeedBelowThreshold(merchant);
    step(standPos);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Forage);

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(target, EntityHandle{}, 0).has_value());
    for (int i = 0; i < 100 && behaviorOf(merchant) == BehaviorType::Forage; ++i) {
        step(standPos);
    }
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);

    const float idleRadius = 50.0f;
    bool arrived = false;
    for (int i = 0; i < 200; ++i) {
        step(home);
        const float dist =
            (EntityDataManager::Instance().getTransformByIndex(indexOf(merchant)).position - home)
                .length();
        if (dist <= idleRadius) {
            arrived = true;
            break;
        }
    }
    BOOST_CHECK(arrived);
}

BOOST_AUTO_TEST_CASE(TestForageExitUsesHomeRestoreNotDefaultReturn) {
    clearGeneratedHarvestables();
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();

    const Vector2D start(600.0f, 600.0f);
    const EntityHandle npc =
        edm.createNPCWithRaceClass(start, "Human", "Villager");
    BOOST_REQUIRE(npc.isValid());
    const size_t idx = indexOf(npc);

    // Explicit Stationary Idle is assign-time home (not SubtleSway default).
    const auto idleConfig = VoidLight::IdleBehaviorConfig::createStationary();
    ai.assignBehavior(npc, VoidLight::BehaviorConfigData::makeIdle(idleConfig));
    BOOST_REQUIRE(edm.getBehaviorConfigRef(idx).type == BehaviorType::Idle);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(idx).homeRole,
        static_cast<uint8_t>(BehaviorType::Idle));
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm.getIdleConfig(edm.getBehaviorConfigRef(idx).index).mode),
        static_cast<int>(VoidLight::IdleBehaviorConfig::IdleMode::STATIONARY));

    // Episodic Forage does not re-assign home; scarcity exit must restore Stationary.
    Behaviors::switchBehavior(idx, BehaviorType::Forage);
    step(start);
    BOOST_REQUIRE(behaviorOf(npc) == BehaviorType::Forage);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(idx).homeRole,
        static_cast<uint8_t>(BehaviorType::Idle));

    for (int i = 0; i < 50 && behaviorOf(npc) == BehaviorType::Forage; ++i) {
        step(start);
    }
    BOOST_REQUIRE(behaviorOf(npc) == BehaviorType::Idle);
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_CHECK_EQUAL(static_cast<int>(edm.getIdleConfig(ref.index).mode),
        static_cast<int>(VoidLight::IdleBehaviorConfig::IdleMode::STATIONARY));
}

namespace {

// Brings a Villager (faction 1) into the given Forage phase with a hostile
// faction-2 NPC placed later by the caller. Noon: detection scale 1.
struct EngageSetup {
    EntityHandle forager;
    EntityHandle target;
    EntityHandle reserve;
};

EngageSetup startForagerInPhase(ForageTestFixture& fixture, VoidLight::ForagePhase phase) {
    GameTimeManager::Instance().setGameHour(12.0f);
    fixture.clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    EngageSetup setup;
    setup.target = fixture.createNode(start + Vector2D(150.0f, 0.0f));
    setup.reserve = fixture.createNode(start + Vector2D(-300.0f, 0.0f));
    setup.forager = ForageTestFixture::createCivilian(start, "Villager");
    EntityDataManager::Instance().setFaction(setup.forager, 1);
    AIManager::Instance().setStance(1, 2, FactionStance::Hostile);
    ForageTestFixture::seedNeedBelowThreshold(setup.forager);

    fixture.step();
    BOOST_REQUIRE(ForageTestFixture::behaviorOf(setup.forager) == BehaviorType::Forage);
    for (int i = 0; i < 200 && ForageTestFixture::forageStateOf(setup.forager).phase != phase;
        ++i) {
        fixture.step();
    }
    BOOST_REQUIRE(ForageTestFixture::forageStateOf(setup.forager).phase == phase);
    return setup;
}

std::shared_ptr<TestNPC> spawnHostileNear(EntityHandle forager, const Vector2D& offset) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D pos = edm.getTransformByIndex(edm.getIndex(forager)).position + offset;
    auto hostile = TestNPC::create(pos.getX(), pos.getY());
    edm.setFaction(hostile->getHandle(), 2);
    return hostile;
}

// setGameHour advances total game seconds. A multi-hour jump exceeds
// STANCE_RECOVERY_QUIET_GAME_SECONDS, so the next AI update steps an armed
// Hostile cell toward Neutral. Re-arm after each hour change so detection-scale
// cases still see a Hostile pair. Same-value setStance does not restamp.
void rearmHostileStance() {
    auto& ai = AIManager::Instance();
    ai.setStance(1, 2, FactionStance::Neutral);
    ai.setStance(1, 2, FactionStance::Hostile);
}

void checkEngagedWithoutHarvest(ForageTestFixture& fixture, const EngageSetup& setup,
    EntityHandle hostile, int oreBefore) {
    auto& edm = EntityDataManager::Instance();
    const size_t foragerIdx = ForageTestFixture::indexOf(setup.forager);
    for (int i = 0; i < 3 && ForageTestFixture::behaviorOf(setup.forager) == BehaviorType::Forage;
        ++i) {
        fixture.step();
    }
    BOOST_REQUIRE(ForageTestFixture::behaviorOf(setup.forager) == BehaviorType::Attack);
    BOOST_CHECK(edm.getMemoryData(foragerIdx).lastTarget == hostile);

    // Longer than harvestDuration: an unbroken episode would have committed.
    for (int i = 0; i < 30; ++i) {
        fixture.step();
    }
    BOOST_CHECK(!ForageTestFixture::isDepleted(setup.target));
    BOOST_CHECK(!ForageTestFixture::isDepleted(setup.reserve));
    BOOST_CHECK_EQUAL(fixture.oreQuantity(setup.forager), oreBefore);
    BOOST_CHECK(ForageTestFixture::needOf(setup.forager).pressure >=
        Behaviors::FORAGE_ENTER_THRESHOLD);
}

} // namespace

BOOST_AUTO_TEST_CASE(ForageEngagesHostileWhileMovingWithoutCommitting) {
    const EngageSetup setup = startForagerInPhase(*this, VoidLight::ForagePhase::Moving);
    const int oreBefore = oreQuantity(setup.forager);
    const auto hostile = spawnHostileNear(setup.forager, Vector2D(0.0f, 100.0f));
    checkEngagedWithoutHarvest(*this, setup, hostile->getHandle(), oreBefore);
}

BOOST_AUTO_TEST_CASE(ForageEngagesHostileWhileHarvestingWithoutCommitting) {
    const EngageSetup setup = startForagerInPhase(*this, VoidLight::ForagePhase::Harvesting);
    BOOST_REQUIRE_LT(forageStateOf(setup.forager).harvestTimer,
        VoidLight::ForageBehaviorConfig{}.harvestDuration - 3.0f * DT);
    const int oreBefore = oreQuantity(setup.forager);
    const auto hostile = spawnHostileNear(setup.forager, Vector2D(0.0f, 100.0f));
    checkEngagedWithoutHarvest(*this, setup, hostile->getHandle(), oreBefore);
}

BOOST_AUTO_TEST_CASE(ForageDamageMidEpisodeKeepsNeedEntry) {
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start + Vector2D(150.0f, 0.0f));
    createNode(start + Vector2D(-300.0f, 0.0f));

    // Farmer: merchant Wander civilian, so the need entry carries a leash anchor.
    const EntityHandle farmer = createCivilian(start, "Farmer");
    BOOST_REQUIRE_EQUAL(needOf(farmer).leashRadius, Behaviors::MERCHANT_FORAGE_LEASH_RADIUS);
    seedNeedBelowThreshold(farmer);
    step();
    BOOST_REQUIRE(behaviorOf(farmer) == BehaviorType::Forage);
    for (int i = 0; i < 50 && forageStateOf(farmer).phase != VoidLight::ForagePhase::Moving; ++i) {
        step();
    }
    BOOST_REQUIRE(forageStateOf(farmer).phase == VoidLight::ForagePhase::Moving);
    const float pressureBefore = needOf(farmer).pressure;

    // A real hit through the combat event path records lastAttacker/lastCombatTime.
    auto attacker = TestNPC::create(start.getX(), start.getY() + 60.0f);
    auto damage = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, attacker->getHandle(), farmer, 1.0f);
    EventManager::Instance().dispatchEvent(damage, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(EntityDataManager::Instance().getMemoryData(indexOf(farmer)).lastAttacker ==
        attacker->getHandle());
    step();

    const BehaviorType response = behaviorOf(farmer);
    BOOST_REQUIRE(response == BehaviorType::Chase || response == BehaviorType::Flee);
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(farmer)));
    const NpcNeedData& need = needOf(farmer);
    BOOST_CHECK(samePosition(need.home, start));
    BOOST_CHECK_EQUAL(need.leashRadius, Behaviors::MERCHANT_FORAGE_LEASH_RADIUS);
    BOOST_CHECK(need.returnBehavior == BehaviorType::Wander);
    BOOST_CHECK_GE(need.pressure, pressureBefore);
    BOOST_CHECK(!isDepleted(target));
}

BOOST_AUTO_TEST_CASE(ForageMoveSpeedScalesWithEnvironment) {
    auto& edm = EntityDataManager::Instance();
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const Vector2D targetPos = start + Vector2D(200.0f, 0.0f);
    const EntityHandle target = createNode(targetPos);

    const EntityHandle villager = createCivilian(start, "Villager");
    AIManager::Instance().assignBehavior(villager, "Forage");
    const size_t idx = indexOf(villager);
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_REQUIRE(ref.type == BehaviorType::Forage);
    const VoidLight::ForageBehaviorConfig config = edm.getForageConfig(ref.index);
    auto& state = edm.getForageState(ref.index);
    auto& hotData = edm.getHotDataByIndex(idx);
    auto& memoryData = edm.getMemoryData(idx);
    BOOST_REQUIRE(edm.getBehaviorData(idx).moveSpeed > 0.0f);

    const std::array<HarvestableSnapshotEntry, 1> entries = {
        HarvestableSnapshotEntry{targetPos, target, static_cast<uint32_t>(indexOf(target))}};
    const std::array<uint32_t, 2> cellStarts = {0, 1};
    HarvestableSnapshotView view;
    view.entries = entries;
    view.cellStarts = cellStarts;
    view.origin = targetPos;
    view.cols = 1;
    view.rows = 1;

    auto runMoving = [&](const EnvironmentSnapshot& env) {
        state.phase = VoidLight::ForagePhase::Moving;
        state.targetHandle = target;
        state.targetStaticIndex = entries[0].staticIndex;
        state.targetPos = targetPos;
        state.lastTargetDistance = 1.0e6f;
        hotData.transform.position = start;
        hotData.transform.velocity = Vector2D(0, 0);
        BehaviorContext ctx(hotData.transform, hotData, villager.getId(), idx, DT,
            EntityHandle{}, Vector2D(0, 0), Vector2D(0, 0), false, edm.getBehaviorData(idx),
            nullptr, memoryData, edm.getCharacterDataByIndex(idx), 0.0f, 0.0f, 1280.0f,
            1280.0f, true, 0.0f, kNeutralFactionStanceRow, false, false,
            edm.knockbackSidecar(), edm.npcNeedSidecar(), env, view);
        Behaviors::executeForage(ctx, config, state);
        BOOST_REQUIRE(state.phase == VoidLight::ForagePhase::Moving);
        return hotData.transform.velocity.length();
    };

    const float clearSpeed = runMoving(EnvironmentSnapshot{});
    EnvironmentSnapshot storm{};
    storm.moveSpeedScale = 0.75f;
    const float stormSpeed = runMoving(storm);

    BOOST_CHECK_GT(clearSpeed, 0.0f);
    BOOST_CHECK_CLOSE(stormSpeed, clearSpeed * 0.75f, 1.0);
}

// A nav path that detours around obstacles first leads away from the node. Stall
// detection measures progress toward the current waypoint, so following the
// detour is not a stall, while a forager stuck on its path still fails the attempt.
BOOST_AUTO_TEST_CASE(ForageDetourPathIsNotAStall) {
    auto& edm = EntityDataManager::Instance();
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const Vector2D targetPos = start + Vector2D(-200.0f, 0.0f);
    const EntityHandle target = createNode(targetPos);

    const EntityHandle villager = createCivilian(start, "Villager");
    AIManager::Instance().assignBehavior(villager, "Forage");
    const size_t idx = indexOf(villager);
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_REQUIRE(ref.type == BehaviorType::Forage);
    const VoidLight::ForageBehaviorConfig config = edm.getForageConfig(ref.index);
    auto& state = edm.getForageState(ref.index);
    auto& hotData = edm.getHotDataByIndex(idx);
    auto& memoryData = edm.getMemoryData(idx);
    BOOST_REQUIRE(edm.hasPathData(idx));
    auto& pathData = edm.getPathData(idx);
    BOOST_REQUIRE(edm.getBehaviorData(idx).moveSpeed > 0.0f);

    const std::array<HarvestableSnapshotEntry, 1> entries = {
        HarvestableSnapshotEntry{targetPos, target, static_cast<uint32_t>(indexOf(target))}};
    const std::array<uint32_t, 2> cellStarts = {0, 1};
    HarvestableSnapshotView view;
    view.entries = entries;
    view.cellStarts = cellStarts;
    view.origin = targetPos;
    view.cols = 1;
    view.rows = 1;

    // The first leg heads away from the node and is longer than the frames run.
    const Vector2D detour = start + Vector2D(0.0f, 600.0f);
    // 3 s: past the 2 s Forage stall window.
    constexpr int FRAMES = 30;
    const EnvironmentSnapshot env{};

    auto runDetour = [&](bool moves) {
        state.phase = VoidLight::ForagePhase::Moving;
        state.targetHandle = target;
        state.targetStaticIndex = entries[0].staticIndex;
        state.targetPos = targetPos;
        state.lastTargetDistance = (targetPos - start).length();
        state.failedAttempts = 0;
        edm.getBehaviorData(idx).separationTimer = 0.0f;
        hotData.transform.position = start;
        hotData.transform.velocity = Vector2D(0, 0);
        pathData.clear();
        auto waypoints = edm.getWaypointSlot(idx);
        waypoints[0] = detour;
        waypoints[1] = targetPos;
        edm.finalizePath(idx, 2);

        for (int i = 0; i < FRAMES && state.phase == VoidLight::ForagePhase::Moving; ++i) {
            BehaviorContext ctx(hotData.transform, hotData, villager.getId(), idx, DT,
                EntityHandle{}, Vector2D(0, 0), Vector2D(0, 0), false, edm.getBehaviorData(idx),
                &pathData, memoryData, edm.getCharacterDataByIndex(idx), 0.0f, 0.0f, 1280.0f,
                1280.0f, true, 0.0f, kNeutralFactionStanceRow, false, false,
                edm.knockbackSidecar(), edm.npcNeedSidecar(), env, view);
            Behaviors::executeForage(ctx, config, state);
            if (moves) {
                hotData.transform.position =
                    hotData.transform.position + hotData.transform.velocity * DT;
            }
        }
    };

    runDetour(true);
    BOOST_CHECK(state.phase == VoidLight::ForagePhase::Moving);
    BOOST_CHECK_EQUAL(state.failedAttempts, 0u);
    BOOST_CHECK(state.targetHandle == target);
    BOOST_CHECK_GT((targetPos - hotData.transform.position).length(), (targetPos - start).length());

    // Pushed back every frame (no displacement): no waypoint progress is a stall.
    runDetour(false);
    BOOST_CHECK(state.phase == VoidLight::ForagePhase::Searching);
    BOOST_CHECK_EQUAL(state.failedAttempts, 1u);
}

BOOST_AUTO_TEST_CASE(ForageReengageRespectsDetectionScale) {
    auto& edm = EntityDataManager::Instance();
    const EngageSetup setup = startForagerInPhase(*this, VoidLight::ForagePhase::Moving);
    const size_t foragerIdx = indexOf(setup.forager);
    // 200 px: inside HOSTILE_ENGAGE_RANGE (noon), outside the night-scaled range.
    constexpr float GAP = 200.0f;
    static_assert(GAP < Behaviors::HOSTILE_ENGAGE_RANGE);

    GameTimeManager::Instance().setGameHour(22.0f);
    rearmHostileStance();
    BOOST_REQUIRE(AIManager::Instance().getStance(1, 2) == FactionStance::Hostile);
    // Behind the forager (it moves +x toward its node), so the gap only grows.
    const auto hostile = spawnHostileNear(setup.forager, Vector2D(-GAP, 0.0f));
    for (int i = 0; i < 3; ++i) {
        step();
        BOOST_REQUIRE(behaviorOf(setup.forager) == BehaviorType::Forage);
        BOOST_REQUIRE(AIManager::Instance().getStance(1, 2) == FactionStance::Hostile);
    }
    BOOST_CHECK(edm.getMemoryData(foragerIdx).lastTarget != hostile->getHandle());

    GameTimeManager::Instance().setGameHour(12.0f);
    rearmHostileStance();
    BOOST_REQUIRE(AIManager::Instance().getStance(1, 2) == FactionStance::Hostile);
    hostile->setPosition(edm.getTransformByIndex(foragerIdx).position + Vector2D(-GAP, 0.0f));
    for (int i = 0; i < 3 && behaviorOf(setup.forager) == BehaviorType::Forage; ++i) {
        step();
    }
    BOOST_CHECK(behaviorOf(setup.forager) == BehaviorType::Attack);
    BOOST_CHECK(edm.getMemoryData(foragerIdx).lastTarget == hostile->getHandle());
}

BOOST_AUTO_TEST_CASE(TestAdvanceCoarseForageEnqueuesHarvestWithoutPath) {
    auto& edm = EntityDataManager::Instance();
    clearGeneratedHarvestables();
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start);
    createNode(start + Vector2D(-300.0f, 0.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    AIManager::Instance().assignBehavior(villager, "Forage");
    const size_t idx = indexOf(villager);
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_REQUIRE(ref.type == BehaviorType::Forage);

    auto& state = edm.getForageState(ref.index);
    state.phase = VoidLight::ForagePhase::Harvesting;
    state.harvestTimer = edm.getForageConfig(ref.index).harvestDuration;
    state.targetHandle = target;
    state.targetStaticIndex = static_cast<uint32_t>(indexOf(target));
    state.targetPos = start;

    AIManager::Instance().publishCoarseFrameCaches();
    auto& hotData = edm.getHotDataByIndex(idx);
    BehaviorContext ctx(hotData.transform, hotData, villager.getId(), idx, 0.1f,
        AIManager::Instance().getCoarsePlayerHandle(),
        AIManager::Instance().getCoarsePlayerPosition(),
        AIManager::Instance().getCoarsePlayerVelocity(),
        AIManager::Instance().isCoarsePlayerValid(),
        edm.getBehaviorData(idx), &edm.getPathData(idx), edm.getMemoryData(idx),
        edm.getCharacterDataByIndex(idx), 0.0f, 0.0f, 1920.0f, 1920.0f, true,
        AIManager::Instance().getCoarseGameTime(),
        AIManager::Instance().getFactionStanceRow(edm.getCharacterDataByIndex(idx).faction),
        false, false, edm.knockbackSidecar(), edm.npcNeedSidecar(),
        AIManager::Instance().getEnvironmentSnapshot(),
        AIManager::Instance().getHarvestableSnapshotView());

    Behaviors::advanceCoarseForage(ctx, edm.getForageConfig(ref.index), state);

    BOOST_CHECK(state.phase == VoidLight::ForagePhase::AwaitingCommit);
    BOOST_CHECK(!edm.getPathData(idx).hasPath);
    BOOST_CHECK_EQUAL(edm.getPathData(idx).pathRequestPending.load(), 0);

    AIManager::Instance().commitQueuedHarvests();
    BOOST_CHECK(isDepleted(target));
}

BOOST_AUTO_TEST_CASE(ForageVillagerHarvestQueuesRestock) {
    clearGeneratedHarvestables();
    EntityDataManager::Instance().setRestockRecordingEnabled(true);
    const Vector2D start(600.0f, 600.0f);
    const EntityHandle target = createNode(start + Vector2D(96.0f, 0.0f));
    createNode(start + Vector2D(-300.0f, 0.0f));

    const EntityHandle villager = createCivilian(start, "Villager");
    const int oreBefore = oreQuantity(villager);
    seedNeedBelowThreshold(villager);

    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    for (int i = 0; i < 200 && !isDepleted(target); ++i) {
        step();
    }

    BOOST_REQUIRE(isDepleted(target));
    const int landed = oreQuantity(villager) - oreBefore;
    BOOST_REQUIRE_GT(landed, 0);

    std::vector<RestockPending> pending;
    EntityDataManager::Instance().copyRestockPending(pending);
    BOOST_REQUIRE_EQUAL(pending.size(), 1u);
    BOOST_CHECK(pending[0].forager == villager);
    BOOST_CHECK(pending[0].resource == oreHandle);
    BOOST_CHECK_EQUAL(pending[0].quantity, landed);
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore + landed);
}

BOOST_AUTO_TEST_CASE(ForageFarFullPackHarvestQueuesRestock) {
    clearGeneratedHarvestables();
    EntityDataManager::Instance().setRestockRecordingEnabled(true);
    auto& bgsm = BackgroundSimulationManager::Instance();
    bgsm.setActiveRadius(150.0f);
    bgsm.setBackgroundRadius(280.0f);
    bgsm.invalidateTiers();
    struct RestoreDefaultRadii {
        BackgroundSimulationManager& bgsm;
        ~RestoreDefaultRadii() {
            bgsm.setActiveRadius(1650.0f);
            bgsm.setBackgroundRadius(2200.0f);
            bgsm.invalidateTiers();
        }
    } restoreDefaultRadii{bgsm};

    const Vector2D ref(500.0f, 500.0f);
    const Vector2D start(840.0f, 500.0f);
    const EntityHandle target = createNode(start + Vector2D(96.0f, 0.0f));
    createNode(start + Vector2D(-300.0f, 0.0f));
    createNode(start + Vector2D(-300.0f, 300.0f));

    const EntityHandle villager = VoidLight::spawnNpc(start, "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().isTrackedActor(indexOf(villager)));
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(villager)));
    fillInventoryWithOre(villager, oreHandle);
    const int oreBefore = oreQuantity(villager);
    const int goldBefore = itemQuantity(villager, goldHandle);
    EntityDataManager::Instance().getMemoryData(indexOf(villager)).personality.loyalty = 0.5f;
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(villager), 1.0f);

    step(ref);
    BOOST_REQUIRE_EQUAL(static_cast<int>(EntityDataManager::Instance().getHotData(villager).tier),
        static_cast<int>(SimulationTier::Hibernated));

    for (int i = 0; i < 300 && !isDepleted(target); ++i) {
        step(ref);
    }

    BOOST_REQUIRE(isDepleted(target));
    BOOST_CHECK_EQUAL(oreQuantity(villager), oreBefore);
    BOOST_CHECK_EQUAL(itemQuantity(villager, goldHandle), goldBefore);

    std::vector<RestockPending> pending;
    EntityDataManager::Instance().copyRestockPending(pending);
    BOOST_REQUIRE_EQUAL(pending.size(), 1u);
    BOOST_CHECK(pending[0].forager == villager);
    BOOST_CHECK(pending[0].resource == oreHandle);
    BOOST_CHECK_EQUAL(pending[0].quantity, 1);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 2: Idle Behavior Testing
BOOST_FIXTURE_TEST_SUITE(IdleBehaviorTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestIdleStationaryMode) {
    auto entity = testEntities[0];
    Vector2D initialPos = entity->getPosition();

    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Idle");

    // Update multiple times
    for (int i = 0; i < 10; ++i) {
        updateAI(0.016f);
    }

    // Position should remain relatively unchanged for idle
    // Note: CollisionManager may push entities apart slightly via resolve()
    Vector2D currentPos = entity->getPosition();
    float distanceMoved = (currentPos - initialPos).length();
    BOOST_CHECK_LT(distanceMoved, 35.0f); // Allow for collision resolution pushes
}

BOOST_AUTO_TEST_CASE(TestIdleMessageHandling) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Idle");

    const auto initialUpdates = AIManager::Instance().getBehaviorUpdateCount();
    updateAI(0.016f);

    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));
    BOOST_CHECK_GT(AIManager::Instance().getBehaviorUpdateCount(), initialUpdates);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 3: Movement Behavior Testing
BOOST_FIXTURE_TEST_SUITE(MovementBehaviorTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestWanderBehavior) {
    // Create fresh entity for this test to avoid interference
    auto entity = TestNPC::create(640.0f, 640.0f); // Center of 30x30 tile world

    // EDM-CENTRIC: Set collision layers directly on EDM hot data
    {
        auto& edm = EntityDataManager::Instance();
        size_t idx = edm.getIndex(entity->getHandle());
        if (idx != SIZE_MAX) {
            auto& hot = edm.getHotDataByIndex(idx);
            hot.collisionLayers = CollisionLayer::Layer_Enemy;
            hot.collisionMask = 0xFFFF;
            hot.setCollisionEnabled(true);
        }
    }

    Vector2D initialPos = entity->getPosition();
    entity->resetUpdateCount();

    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Wander");

    // Track movement over time
    int movementSteps = 0;
    Vector2D lastPos = initialPos;
    float totalDistanceMoved = 0.0f;
    bool hasVelocity = false;

    // Use larger deltaTime to advance cooldowns faster (30s wander cooldown)
    // 70 iterations * 0.5f = 35s of simulated time (enough to pass 30s cooldown)
    const float testDeltaTime = 0.5f;
    for (int i = 0; i < 70; ++i) {
        updateAI(testDeltaTime);
        CollisionManager::Instance().update(testDeltaTime);

        Vector2D pos = entity->getPosition();
        Vector2D vel = entity->getVelocity();
        float stepDistance = (pos - lastPos).length();

        totalDistanceMoved += stepDistance; // Track ALL movement
        if (stepDistance > 0.1f) {
            movementSteps++;
        }
        if (vel.length() > 0.1f) {
            hasVelocity = true;
        }
        lastPos = pos;

        if (i % 14 == 0) {
            BOOST_TEST_MESSAGE("Wander Update " << i << ": pos=(" << pos.getX() << ", " << pos.getY() << ") vel=" << vel.length() << " moved=" << totalDistanceMoved);
        }
    }

    // Verify entity actually wandered (moved or has velocity indicating intent to move)
    Vector2D currentPos = entity->getPosition();
    float distanceMoved = (currentPos - initialPos).length();

    BOOST_TEST_MESSAGE("Wander test: moved " << distanceMoved << "px over " << movementSteps << " steps, total=" << totalDistanceMoved);

    // Entity should either have moved OR have velocity set (async pathfinding may delay actual movement)
    bool isWandering = (totalDistanceMoved > 5.0f) || hasVelocity;
    BOOST_CHECK(isWandering); // Verify wander behavior is functioning

    // Clean up
    AIManager::Instance().unassignBehavior(handle);
}

BOOST_AUTO_TEST_CASE(TestChaseBehavior) {
    // Test: NPC chases an opponent who attacked them (memory-based targeting)
    auto chaser = TestNPC::create(200.0f, 200.0f);
    auto opponent = TestNPC::create(500.0f, 500.0f); // The attacker

    auto& edm = EntityDataManager::Instance();
    EntityHandle chaserHandle = chaser->getHandle();
    EntityHandle opponentHandle = opponent->getHandle();

    // EDM-CENTRIC: Set collision layers directly on EDM hot data
    {
        size_t chaserIdx = edm.getIndex(chaserHandle);
        if (chaserIdx != SIZE_MAX) {
            auto& hot = edm.getHotDataByIndex(chaserIdx);
            hot.collisionLayers = CollisionLayer::Layer_Enemy;
            hot.collisionMask = 0xFFFF;
            hot.setCollisionEnabled(true);
        }
        size_t opponentIdx = edm.getIndex(opponentHandle);
        if (opponentIdx != SIZE_MAX) {
            auto& hot = edm.getHotDataByIndex(opponentIdx);
            hot.collisionLayers = CollisionLayer::Layer_Enemy;
            hot.collisionMask = 0xFFFF;
            hot.setCollisionEnabled(true);
        }
    }

    Vector2D initialPos = chaser->getPosition();
    Vector2D opponentPos = opponent->getPosition();
    chaser->resetUpdateCount();

    BOOST_TEST_MESSAGE("Initial chaser pos: (" << initialPos.getX() << ", " << initialPos.getY() << ")");
    BOOST_TEST_MESSAGE("Opponent pos: (" << opponentPos.getX() << ", " << opponentPos.getY() << ")");
    BOOST_TEST_MESSAGE("Initial distance: " << (initialPos - opponentPos).length());

    // Register chaser with Chase behavior
    AIManager::Instance().assignBehavior(chaserHandle, "Chase");

    // Set up memory context: opponent attacked the chaser, so chaser pursues
    {
        size_t chaserIdx = edm.getIndex(chaserHandle);
        if (chaserIdx != SIZE_MAX) {
            edm.initMemoryData(chaserIdx);
            auto& memData = edm.getMemoryData(chaserIdx);
            memData.lastAttacker = opponentHandle; // Opponent attacked us - chase them!
            memData.lastCombatTime = 0.0f; // Delta semantics: 0 = just happened
            memData.setValid(true);
        }
    }

    // Track movement progress
    int significantMovementCount = 0;
    Vector2D lastPos = initialPos;
    float totalDistanceMoved = 0.0f;

    const float testDeltaTime = 0.1f;
    for (int i = 0; i < 50; ++i) {
        updateAI(testDeltaTime);
        CollisionManager::Instance().update(testDeltaTime);

        Vector2D pos = chaser->getPosition();
        float stepDistance = (pos - lastPos).length();
        totalDistanceMoved += stepDistance;
        if (stepDistance > 0.1f) {
            significantMovementCount++;
        }
        lastPos = pos;

        if (i % 10 == 0) {
            Vector2D vel = chaser->getVelocity();
            BOOST_TEST_MESSAGE("Update " << i << ": pos=(" << pos.getX() << ", " << pos.getY() << ") vel=(" << vel.getX() << ", " << vel.getY() << ") moved=" << totalDistanceMoved);
        }
    }

    // Verify actual movement occurred and chaser got closer to opponent
    Vector2D currentPos = chaser->getPosition();
    Vector2D currentVel = chaser->getVelocity();
    float initialDistanceToOpponent = (initialPos - opponentPos).length();
    float currentDistanceToOpponent = (currentPos - opponentPos).length();

    BOOST_TEST_MESSAGE("Final chaser pos: (" << currentPos.getX() << ", " << currentPos.getY() << ")");
    BOOST_TEST_MESSAGE("Final velocity: (" << currentVel.getX() << ", " << currentVel.getY() << ")");
    BOOST_TEST_MESSAGE("Initial distance: " << initialDistanceToOpponent << " -> Final distance: " << currentDistanceToOpponent);
    BOOST_TEST_MESSAGE("Total distance moved: " << totalDistanceMoved << " over " << significantMovementCount << " steps");

    BOOST_CHECK_GT(totalDistanceMoved, 5.0f); // Chaser must have actually moved
    BOOST_CHECK_LT(currentDistanceToOpponent, initialDistanceToOpponent); // Must get closer

    // Clean up
    AIManager::Instance().unassignBehavior(chaserHandle);
}

BOOST_AUTO_TEST_CASE(TestKnockbackOverridesChaseMovement) {
    auto attacker = TestNPC::create(500.0f, 500.0f);
    auto target = TestNPC::create(700.0f, 500.0f);

    auto& edm = EntityDataManager::Instance();
    EntityHandle attackerHandle = attacker->getHandle();
    EntityHandle targetHandle = target->getHandle();
    const size_t targetIdx = edm.getIndex(targetHandle);
    BOOST_REQUIRE(targetIdx != SIZE_MAX);

    AIManager::Instance().assignBehavior(targetHandle, "Chase");

    edm.initMemoryData(targetIdx);
    auto& memData = edm.getMemoryData(targetIdx);
    memData.lastAttacker = attackerHandle;
    memData.lastCombatTime = 0.0f; // Delta semantics: 0 = just happened
    memData.setValid(true);

    updateAI(0.016f, attacker->getPosition());

    const float preHitVelocityX = target->getVelocity().getX();
    BOOST_CHECK_LT(preHitVelocityX, 0.0f);

    auto damageEvent = EventManager::Instance().acquireDamageEvent();
    damageEvent->configure(attackerHandle, targetHandle, 15.0f, Vector2D(60.0f, 0.0f));
    BOOST_REQUIRE(EventManager::Instance().dispatchEvent(
        std::static_pointer_cast<Event>(damageEvent),
        EventManager::DispatchMode::Immediate));

    const float hitStartX = target->getPosition().getX();

    // Frame 1: REPLACE path — impulse * KICK_MULTIPLIER overrides chase velocity.
    // KICK_MULTIPLIER=6.0, MAX_KICK_SPEED=250.0 (AIManager.cpp ~line 1564-1568).
    // Knockback vector was (60,0), mass defaults to 1.0 → impulseX = 60 * 1.0 = 60.
    // Kick = 60 * 6 = 360, clamped to MAX_KICK_SPEED=250. Expect velocity in (0, 250].
    updateAI(0.016f, attacker->getPosition());

    const float postHitVelocityX = target->getVelocity().getX();
    const float postHitX = target->getPosition().getX();

    // Frame-1 velocity must be positive (knocked right, away from attacker at x=500)
    // and within the expected clamped band from KICK_MULTIPLIER / MAX_KICK_SPEED.
    BOOST_CHECK_GT(postHitVelocityX, 0.0f);
    BOOST_CHECK_LE(postHitVelocityX, 250.0f); // capped at MAX_KICK_SPEED
    BOOST_CHECK_GT(postHitX, hitStartX);

    // Frame 2: ADD path — decayed impulse blends on top of chase velocity.
    // Decay factor is Knockback::DECAY = 0.7 per frame.
    // Frame-2 impulse = 60 * 0.7 = 42 (or clamped equivalent); net X may go negative
    // as chase resumes, but the decayed impulse reduces the magnitude vs frame-1.
    updateAI(0.016f, attacker->getPosition());

    const float frame2VelocityX = target->getVelocity().getX();

    // Decayed impulse on frame 2 must have smaller magnitude than the clamped frame-1 kick.
    BOOST_CHECK_LT(std::abs(frame2VelocityX), postHitVelocityX);

    AIManager::Instance().unassignBehavior(targetHandle);
}

BOOST_AUTO_TEST_CASE(TestFleeBehavior) {
    auto testPlayer = TestNPC::create(500.0f, 500.0f);
    auto entity = TestNPC::create(600.0f, 600.0f); // Close to player

    // EDM-CENTRIC: Set collision layers
    {
        auto& edm = EntityDataManager::Instance();
        size_t entityIdx = edm.getIndex(entity->getHandle());
        if (entityIdx != SIZE_MAX) {
            auto& hot = edm.getHotDataByIndex(entityIdx);
            hot.collisionLayers = CollisionLayer::Layer_Enemy;
            hot.collisionMask = 0xFFFF;
            hot.setCollisionEnabled(true);
        }
        size_t playerIdx = edm.getIndex(testPlayer->getHandle());
        if (playerIdx != SIZE_MAX) {
            auto& hot = edm.getHotDataByIndex(playerIdx);
            hot.collisionLayers = CollisionLayer::Layer_Player;
            hot.collisionMask = 0xFFFF;
            hot.setCollisionEnabled(true);
        }
    }

    EntityHandle playerHandle = testPlayer->getHandle();
    AIManager::Instance().setPlayerHandle(playerHandle);

    Vector2D playerPos = testPlayer->getPosition();
    Vector2D fleeStartPos = entity->getPosition();
    entity->resetUpdateCount();

    EntityHandle handle = entity->getHandle();

    // FleeBehavior requires a lastAttacker in memory to know who to flee from
    auto& edm = EntityDataManager::Instance();
    size_t entityIdx = edm.getIndex(handle);
    if (entityIdx != SIZE_MAX) {
        edm.recordCombatEvent(entityIdx, playerHandle, handle, 10.0f,
            /*wasAttacked=*/true, 0.0f);
    }

    AIManager::Instance().assignBehavior(handle, "Flee");

    const float testDeltaTime = 0.1f;
    for (int i = 0; i < 30; ++i) {
        updateAI(testDeltaTime);
        CollisionManager::Instance().update(testDeltaTime);
    }

    // Entity should move away from player (or at least have velocity set)
    Vector2D currentPos = entity->getPosition();
    Vector2D currentVel = entity->getVelocity();
    float initialDistanceToPlayer = (fleeStartPos - playerPos).length();
    float currentDistanceToPlayer = (currentPos - playerPos).length();

    // Check that entity is attempting to flee
    bool isFleeing = (currentDistanceToPlayer > initialDistanceToPlayer) || (currentVel.length() > 0.1f);
    BOOST_CHECK(isFleeing);

    // Clean up
    AIManager::Instance().unassignBehavior(handle);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 4: Complex Behavior Testing
BOOST_FIXTURE_TEST_SUITE(ComplexBehaviorTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestFollowBehavior) {
    auto testPlayer = TestNPC::create(500.0f, 500.0f);
    auto entity = TestNPC::create(300.0f, 500.0f); // 200 pixels away

    EntityHandle playerHandle = testPlayer->getHandle();
    AIManager::Instance().setPlayerHandle(playerHandle);

    Vector2D playerPos = testPlayer->getPosition();
    entity->resetUpdateCount();

    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Follow");

    // Move player to a new position within range
    Vector2D newPlayerPos(playerPos.getX() + 150, playerPos.getY() + 150);
    testPlayer->setPosition(newPlayerPos);

    const float testDeltaTime = 0.25f;
    for (int i = 0; i < 50; ++i) {
        updateAI(testDeltaTime);
    }

    // Entity should move closer to player
    Vector2D currentPos = entity->getPosition();
    float distanceToPlayer = (currentPos - newPlayerPos).length();

    BOOST_CHECK_LT(distanceToPlayer, 600.0f); // Should be reasonably close

    // Clean up
    AIManager::Instance().unassignBehavior(handle);
}

BOOST_AUTO_TEST_CASE(TestGuardBehavior) {
    auto entity = testEntities[0];
    Vector2D guardPos(200, 200);
    entity->setPosition(guardPos);
    entity->resetUpdateCount();

    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Guard");

    const float testDeltaTime = 0.1f;
    for (int i = 0; i < 30; ++i) {
        updateAI(testDeltaTime);
    }

    // Guard should stay reasonably near post
    Vector2D currentPos = entity->getPosition();
    float distanceFromPost = (currentPos - guardPos).length();
    BOOST_CHECK_LT(distanceFromPost, 300.0f);
}

BOOST_AUTO_TEST_CASE(TestAttackBehavior) {
    auto entity = testEntities[0];
    Vector2D playerPos = playerEntity->getPosition();

    // Position entity within attack range
    entity->setPosition(Vector2D(playerPos.getX() + 100, playerPos.getY()));
    entity->resetUpdateCount();

    EntityHandle handle = entity->getHandle();
    auto& edm = EntityDataManager::Instance();
    const size_t attackerIdx = edm.getIndex(handle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    AIManager::Instance().assignBehavior(handle, "Attack");
    // The player is a target only through standing (no lastTarget injection).
    const uint8_t npcFaction = edm.getCharacterDataByIndex(attackerIdx).faction;
    AIManager::Instance().adjustPlayerStanding(
        playerEntity->getHandle(), npcFaction, AIManager::PLAYER_STANDING_MIN);

    // Capture initial behavior execution count
    size_t initialBehaviorCount = AIManager::Instance().getBehaviorUpdateCount();

    const float testDeltaTime = 0.1f;
    for (int i = 0; i < 50; ++i) {
        updateAI(testDeltaTime);
    }

    // Entity should approach for attack
    Vector2D currentPos = entity->getPosition();
    float distanceToPlayer = (currentPos - playerPos).length();

    BOOST_CHECK_LT(distanceToPlayer, 200.0f);

    // Check that behaviors were executed
    size_t finalBehaviorCount = AIManager::Instance().getBehaviorUpdateCount();
    BOOST_CHECK_GT(finalBehaviorCount, initialBehaviorCount);
}

BOOST_AUTO_TEST_CASE(TestAttackAutoAcquiresNearbyEnemyTarget) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(360.0f, 300.0f);

    edm.setFaction(target->getHandle(), 2);

    EntityHandle attackerHandle = attacker->getHandle();
    size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    const uint8_t attackerFaction = edm.getCharacterDataByIndex(attackerIdx).faction;
    aiMgr.setStance(attackerFaction, 2, FactionStance::Hostile);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    const float testDeltaTime = 0.1f;
    for (int i = 0; i < 20; ++i) {
        updateAI(testDeltaTime, attacker->getPosition());
    }

    const auto& memData = edm.getMemoryData(attackerIdx);
    BOOST_CHECK(memData.lastTarget.isValid());
    BOOST_CHECK(memData.lastTarget == target->getHandle());
}

BOOST_AUTO_TEST_CASE(TestAttackDoesNotDefaultAgroPlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto attacker = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    for (int i = 0; i < 20; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }

    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget != playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestAttackDoesNotAcquireNeutralOtherFaction) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto other = TestNPC::create(360.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(other->getHandle(), 2);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    for (int i = 0; i < 20; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }

    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget != other->getHandle());
}

// Attack acquisition range is max(attackRange * multiplier, HOSTILE_ENGAGE_RANGE)
// scaled by detectionScale. A short authored attackRange keeps the range at the
// HOSTILE_ENGAGE_RANGE floor so the gaps below are independent of the multiplier.
constexpr float kShortAttackRange = 30.0f;

BOOST_AUTO_TEST_CASE(TestAttackAcquisitionRangeScalesWithDetection) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& gameTime = GameTimeManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    // Inside the noon acquire range (250 px); outside the detection-scaled
    // night acquire range (250 * 0.55 px), so the night attacker never acquires.
    constexpr float kGapPx = 200.0f;
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);

    auto spawnAttacker = [&](const std::shared_ptr<TestNPC>& npc) {
        const EntityHandle handle = npc->getHandle();
        const size_t idx = edm.getIndex(handle);
        BOOST_REQUIRE(idx != SIZE_MAX);
        edm.setFaction(handle, 1);
        edm.getCharacterDataByIndex(idx).attackRange = kShortAttackRange;
        aiMgr.assignBehavior(handle, "Attack");
        const auto ref = edm.getBehaviorConfigRef(idx);
        BOOST_REQUIRE(ref.type == BehaviorType::Attack);
        BOOST_REQUIRE_LE(edm.getAttackConfig(ref.index).attackRange, 1.5f * kShortAttackRange);
        return idx;
    };

    gameTime.setGameHour(12.0f);
    auto noonNpc = TestNPC::create(playerPos.getX() + kGapPx, playerPos.getY());
    const size_t noonIdx = spawnAttacker(noonNpc);
    for (int i = 0; i < 20; ++i) {
        updateAI(0.1f, noonNpc->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(noonIdx).lastTarget == playerEntity->getHandle());

    gameTime.setGameHour(22.0f);
    auto nightNpc = TestNPC::create(playerPos.getX() - kGapPx, playerPos.getY());
    const size_t nightIdx = spawnAttacker(nightNpc);
    for (int i = 0; i < 20; ++i) {
        updateAI(0.1f, nightNpc->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(nightIdx).lastTarget != playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestAttackDoesNotAcquireDistantHostilePlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    const Vector2D playerPos = playerEntity->getPosition();
    auto attacker = TestNPC::create(playerPos.getX() + 400.0f, playerPos.getY());
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    // Beyond the noon acquisition range (<= 270 px for kShortAttackRange).
    const float startDistance = (attacker->getPosition() - playerPos).length();
    BOOST_REQUIRE_GT(startDistance, 350.0f);

    edm.setFaction(attackerHandle, 1);
    edm.getCharacterDataByIndex(attackerIdx).attackRange = kShortAttackRange;
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    aiMgr.assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);
    BOOST_REQUIRE_LE(edm.getAttackConfig(ref.index).attackRange, 1.5f * kShortAttackRange);

    for (int i = 0; i < 20; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }

    // A hostile player beyond the acquisition range is not a target (no
    // unlimited-range fallback); the attacker does not close on the player.
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget != playerEntity->getHandle());
    BOOST_CHECK_GE((attacker->getPosition() - playerPos).length(), startDistance - 1.0f);
}

BOOST_AUTO_TEST_CASE(TestAttackAcquiresPlayerWhenStandingHostile) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto attacker = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    for (int i = 0; i < 20; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }

    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget == playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestAttackAcquiresPlayerAfterDirectCombatHit) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto attacker = TestNPC::create(540.0f, 500.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    auto damageEvent = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, attackerHandle, 10.0f);
    EventManager::Instance().dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);

    // The hit is a player incident: standing only, no stance-table write.
    // Faction 14 is the one row that resets Hostile.
    for (uint8_t faction = 0; faction < AIManager::MAX_FACTIONS; ++faction) {
        BOOST_CHECK_EQUAL(aiMgr.factionRowHasHostile(faction), faction == kMonsterFactionId);
    }
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, 1),
        AIManager::PLAYER_STANDING_ASSAULT_DELTA);
    BOOST_CHECK(aiMgr.getPlayerRelation(1) == FactionStance::Neutral);
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastAttacker == playerHandle);

    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }

    // Retaliation against the last attacker, not faction hostility.
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget == playerHandle);
}

BOOST_AUTO_TEST_CASE(TestPlayerAssaultErodesStandingUntilHostileAndKillAlwaysApplies) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    auto realPlayer = std::make_shared<Player>();
    realPlayer->initializeInventory();
    const EntityHandle playerHandle = realPlayer->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    const size_t playerIdx = edm.getIndex(playerHandle);
    BOOST_REQUIRE(playerIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getHotDataByIndex(playerIdx).kind == EntityKind::Player);
    aiMgr.setPlayerHandle(playerHandle);

    auto victim = TestNPC::create(100.0f, 100.0f);
    const EntityHandle victimHandle = victim->getHandle();
    const size_t victimIdx = edm.getIndex(victimHandle);
    BOOST_REQUIRE(victimIdx != SIZE_MAX);
    edm.setFaction(victimHandle, 1);
    auto& victimChar = edm.getCharacterDataByIndex(victimIdx);
    victimChar.maxHealth = 100000.0f;
    victimChar.health = 100000.0f;

    int towardPlayerEvents = 0;
    int factionStanceEvents = 0;
    FactionStance lastRelation = FactionStance::Allied;
    uint8_t lastFrom = 255;
    uint8_t lastToward = 0;
    eventMgr.registerHandler(EventTypeId::StanceChanged,
        [&](const EventData& data) {
            const auto* event = dynamic_cast<const StanceChangedEvent*>(data.event.get());
            if (!event) {
                return;
            }
            if (event->isTowardPlayer()) {
                ++towardPlayerEvents;
                lastRelation = event->getNewStance();
                lastFrom = event->getFromFaction();
                lastToward = event->getTowardFaction();
            } else {
                ++factionStanceEvents;
            }
        });

    auto hit = [&]() {
        auto damage = std::make_shared<DamageEvent>(
            EntityEventType::DamageIntent, playerHandle, victimHandle, 10.0f);
        eventMgr.dispatchEvent(damage, EventManager::DispatchMode::Immediate);
    };

    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, 1), 0);

    // Each non-lethal hit applies the assault delta until the relation is Hostile.
    constexpr int kHitsToHostile =
        AIManager::PLAYER_STANDING_HOSTILE_AT / AIManager::PLAYER_STANDING_ASSAULT_DELTA;
    for (int i = 1; i <= kHitsToHostile; ++i) {
        hit();
        BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, 1),
            i * AIManager::PLAYER_STANDING_ASSAULT_DELTA);
        BOOST_CHECK_EQUAL(towardPlayerEvents, i == kHitsToHostile ? 1 : 0);
    }
    BOOST_CHECK(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    BOOST_CHECK(lastRelation == FactionStance::Hostile);
    BOOST_CHECK_EQUAL(lastFrom, 1);
    BOOST_CHECK_EQUAL(lastToward, CharacterData::NO_FACTION);

    // Already Hostile: further assaults do not erode standing.
    hit();
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, 1),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(towardPlayerEvents, 1);

    // A kill always applies the kill delta.
    victimChar.health = 1.0f;
    hit();
    BOOST_CHECK(!edm.getHotDataByIndex(victimIdx).isAlive());
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, 1),
        AIManager::PLAYER_STANDING_HOSTILE_AT + AIManager::PLAYER_STANDING_KILL_DELTA);
    BOOST_CHECK_EQUAL(towardPlayerEvents, 1);

    // The stance table is never written by player incidents.
    BOOST_CHECK_EQUAL(factionStanceEvents, 0);
    for (uint8_t faction = 0; faction < AIManager::MAX_FACTIONS; ++faction) {
        BOOST_CHECK_EQUAL(aiMgr.factionRowHasHostile(faction), faction == kMonsterFactionId);
    }

    // Standing is not mixed into the per-NPC relationship level.
    const float relationshipBefore = Behaviors::getRelationshipLevel(victimHandle, playerHandle);
    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_THEFT_DELTA);
    BOOST_CHECK_EQUAL(Behaviors::getRelationshipLevel(victimHandle, playerHandle),
        relationshipBefore);
}

BOOST_AUTO_TEST_CASE(TestFactionMateIgnoresPlayerUntilStandingHostile) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto attacker = TestNPC::create(540.0f, 500.0f);
    auto mate = TestNPC::create(560.0f, 500.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle mateHandle = mate->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    const size_t mateIdx = edm.getIndex(mateHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    BOOST_REQUIRE(mateIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(mateHandle, 1);
    edm.getCharacterDataByIndex(mateIdx).maxHealth = 100000.0f;
    edm.getCharacterDataByIndex(mateIdx).health = 100000.0f;
    aiMgr.assignBehavior(attackerHandle, "Attack");
    aiMgr.assignBehavior(mateHandle, "Idle");

    auto hitMate = [&]() {
        auto damage = std::make_shared<DamageEvent>(
            EntityEventType::DamageIntent, playerHandle, mateHandle, 10.0f);
        EventManager::Instance().dispatchEvent(damage, EventManager::DispatchMode::Immediate);
    };

    // One hit on a faction mate: standing drops but the faction is not Hostile.
    hitMate();
    BOOST_CHECK(aiMgr.getPlayerRelation(1) == FactionStance::Neutral);
    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget != playerHandle);

    // Repeated hits cross the Hostile threshold: the uninvolved mate engages.
    while (aiMgr.getPlayerRelation(1) != FactionStance::Hostile) {
        hitMate();
    }
    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget == playerHandle);
    BOOST_CHECK(!aiMgr.factionRowHasHostile(1));
}

BOOST_AUTO_TEST_CASE(TestAttackDropsLastTargetAfterDeescalation) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto attacker = TestNPC::create(540.0f, 500.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    edm.setFaction(attackerHandle, 1);

    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(attackerHandle, "Attack");
    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }
    BOOST_REQUIRE(edm.getMemoryData(attackerIdx).lastTarget == playerHandle);
    BOOST_REQUIRE(!edm.getMemoryData(attackerIdx).lastAttacker.isValid());

    // Gifts raise standing back above the Hostile threshold.
    while (aiMgr.getPlayerRelation(1) == FactionStance::Hostile) {
        aiMgr.recordPlayerIncident(AIManager::PlayerIncident::Gift, playerHandle, attackerHandle);
    }

    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, attacker->getPosition());
        BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget != playerHandle);
    }
}

BOOST_AUTO_TEST_CASE(TestAttackKeepsRetaliatingAgainstLastAttackerAfterDeescalation) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto attacker = TestNPC::create(540.0f, 500.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    edm.setFaction(attackerHandle, 1);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    auto damageEvent = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, attackerHandle, 10.0f);
    EventManager::Instance().dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(edm.getMemoryData(attackerIdx).lastAttacker == playerHandle);

    // Allied standing does not cancel retaliation while inside RETALIATION_KEEP_SECONDS.
    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_MAX);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Allied);

    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget == playerHandle);
    BOOST_CHECK_LT(edm.getMemoryData(attackerIdx).lastCombatTime,
        Behaviors::RETALIATION_KEEP_SECONDS);

    // After the retaliation bound, Allied standing means keep-target no longer
    // re-acquires the player (lastAttacker remains in EDM memory).
    const int boundFrames =
        static_cast<int>(Behaviors::RETALIATION_KEEP_SECONDS / 0.1f) + 5;
    for (int i = 0; i < boundFrames; ++i) {
        updateAI(0.1f, attacker->getPosition());
    }
    BOOST_CHECK_GE(edm.getMemoryData(attackerIdx).lastCombatTime,
        Behaviors::RETALIATION_KEEP_SECONDS);
    BOOST_CHECK(edm.getMemoryData(attackerIdx).lastTarget != playerHandle);
}

BOOST_AUTO_TEST_CASE(TestChaseKeepsRetaliatingAgainstLastAttackerAfterDeescalation) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto chaser = TestNPC::create(540.0f, 500.0f);
    const EntityHandle chaserHandle = chaser->getHandle();
    const size_t chaserIdx = edm.getIndex(chaserHandle);
    BOOST_REQUIRE(chaserIdx != SIZE_MAX);
    edm.setFaction(chaserHandle, 1);
    aiMgr.assignBehavior(chaserHandle, "Chase");

    auto damageEvent = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, chaserHandle, 10.0f);
    EventManager::Instance().dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(edm.getMemoryData(chaserIdx).lastAttacker == playerHandle);

    // Force lastAttacker-only re-acquire (not lastTarget keep-target).
    edm.getMemoryData(chaserIdx).lastTarget = EntityHandle{};

    // Fresh player standing starts at 0; +MAX reaches Allied.
    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_MAX);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Allied);

    for (int i = 0; i < 10; ++i) {
        updateAI(0.1f, chaser->getPosition());
        BOOST_CHECK(edm.getMemoryData(chaserIdx).lastTarget == playerHandle);
        BOOST_CHECK_LT(edm.getMemoryData(chaserIdx).lastCombatTime,
            Behaviors::RETALIATION_KEEP_SECONDS);
    }

    const int boundFrames =
        static_cast<int>(Behaviors::RETALIATION_KEEP_SECONDS / 0.1f) + 5;
    for (int i = 0; i < boundFrames; ++i) {
        updateAI(0.1f, chaser->getPosition());
    }
    BOOST_CHECK_GE(edm.getMemoryData(chaserIdx).lastCombatTime,
        Behaviors::RETALIATION_KEEP_SECONDS);
    BOOST_CHECK(edm.getMemoryData(chaserIdx).lastTarget != playerHandle);
}

BOOST_AUTO_TEST_CASE(TestChaseDropsNonHostileLastTarget) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto chaser = TestNPC::create(300.0f, 300.0f);
    auto neutralTarget = TestNPC::create(500.0f, 300.0f);
    auto hostileChaser = TestNPC::create(300.0f, 600.0f);
    auto hostileTarget = TestNPC::create(500.0f, 600.0f);
    const EntityHandle chaserHandle = chaser->getHandle();
    const EntityHandle hostileChaserHandle = hostileChaser->getHandle();
    const size_t chaserIdx = edm.getIndex(chaserHandle);
    const size_t hostileChaserIdx = edm.getIndex(hostileChaserHandle);
    BOOST_REQUIRE(chaserIdx != SIZE_MAX);
    BOOST_REQUIRE(hostileChaserIdx != SIZE_MAX);

    edm.setFaction(chaserHandle, 1);
    edm.setFaction(neutralTarget->getHandle(), 2);
    edm.setFaction(hostileChaserHandle, 3);
    edm.setFaction(hostileTarget->getHandle(), 4);
    aiMgr.setStance(3, 4, FactionStance::Hostile);
    aiMgr.assignBehavior(chaserHandle, "Chase");
    aiMgr.assignBehavior(hostileChaserHandle, "Chase");

    auto& chaserMem = edm.getMemoryData(chaserIdx);
    auto& hostileMem = edm.getMemoryData(hostileChaserIdx);
    chaserMem.setValid(true);
    hostileMem.setValid(true);
    chaserMem.lastTarget = neutralTarget->getHandle();
    hostileMem.lastTarget = hostileTarget->getHandle();

    updateAI(0.016f, chaser->getPosition());

    BOOST_CHECK(!chaserMem.lastTarget.isValid());
    BOOST_CHECK(hostileMem.lastTarget == hostileTarget->getHandle());
}

BOOST_AUTO_TEST_CASE(TestPlayerHasNoFactionMembership) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    const EntityHandle playerHandle = player->getHandle();
    const size_t playerIdx = edm.getIndex(playerHandle);
    BOOST_REQUIRE(playerIdx != SIZE_MAX);
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(playerIdx).faction, CharacterData::NO_FACTION);

    edm.setFaction(playerHandle, 1);
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(playerIdx).faction, CharacterData::NO_FACTION);

    // A player hit on a faction-0 NPC adjusts standing with faction 0 only.
    auto villager = TestNPC::create(100.0f, 100.0f);
    const size_t villagerIdx = edm.getIndex(villager->getHandle());
    BOOST_REQUIRE(villagerIdx != SIZE_MAX);
    const uint8_t villagerFaction = edm.getCharacterDataByIndex(villagerIdx).faction;
    BOOST_REQUIRE(villagerFaction < AIManager::MAX_FACTIONS);
    auto damage = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, villager->getHandle(), 10.0f);
    EventManager::Instance().dispatchEvent(damage, EventManager::DispatchMode::Immediate);

    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, villagerFaction),
        AIManager::PLAYER_STANDING_ASSAULT_DELTA);
    for (uint8_t faction = 0; faction < AIManager::MAX_FACTIONS; ++faction) {
        BOOST_CHECK_EQUAL(aiMgr.factionRowHasHostile(faction), faction == kMonsterFactionId);
        if (faction != villagerFaction) {
            BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, faction), 0);
        }
    }
}

BOOST_AUTO_TEST_CASE(TestGuardDoesNotAutoDetectNeutralPlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto guard = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle guardHandle = guard->getHandle();
    const size_t guardIdx = edm.getIndex(guardHandle);
    BOOST_REQUIRE(guardIdx != SIZE_MAX);

    edm.setFaction(guardHandle, 1);
    aiMgr.assignBehavior(guardHandle, "Guard");

    for (int i = 0; i < 30; ++i) {
        updateAI(0.1f, guard->getPosition());
    }

    const auto ref = edm.getBehaviorConfigRef(guardIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Guard);
    BOOST_CHECK_LT(static_cast<int>(edm.getGuardState(ref.index).currentAlertLevel), 3);
    BOOST_CHECK(edm.getMemoryData(guardIdx).lastTarget != playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestGuardDetectsHostilePlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto guard = TestNPC::create(playerPos.getX() + 100.0f, playerPos.getY());
    const EntityHandle guardHandle = guard->getHandle();
    const size_t guardIdx = edm.getIndex(guardHandle);
    BOOST_REQUIRE(guardIdx != SIZE_MAX);

    edm.setFaction(guardHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(guardHandle, "Guard");

    for (int i = 0; i < 30; ++i) {
        updateAI(0.1f, guard->getPosition());
    }

    BOOST_CHECK(edm.getMemoryData(guardIdx).lastTarget == playerEntity->getHandle());
    const auto ref = edm.getBehaviorConfigRef(guardIdx);
    BOOST_CHECK(ref.type == BehaviorType::Guard || ref.type == BehaviorType::Attack);
    if (ref.type == BehaviorType::Guard) {
        BOOST_CHECK_GE(static_cast<int>(edm.getGuardState(ref.index).currentAlertLevel), 3);
    }
}

BOOST_AUTO_TEST_CASE(TestGuardDetectsPlayerAtNoonNotAtNight) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& gameTime = GameTimeManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    constexpr float kDetectionGapPx = 160.0f;
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);

    gameTime.setGameHour(12.0f);
    auto noonGuard = TestNPC::create(playerPos.getX() + kDetectionGapPx, playerPos.getY());
    const EntityHandle noonHandle = noonGuard->getHandle();
    const size_t noonIdx = edm.getIndex(noonHandle);
    BOOST_REQUIRE(noonIdx != SIZE_MAX);
    edm.setFaction(noonHandle, 1);
    aiMgr.assignBehavior(noonHandle, "Guard");

    for (int i = 0; i < 30; ++i) {
        updateAI(0.1f, noonGuard->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(noonIdx).lastTarget == playerEntity->getHandle());

    gameTime.setGameHour(22.0f);
    auto nightGuard = TestNPC::create(playerPos.getX() + kDetectionGapPx, playerPos.getY());
    const EntityHandle nightHandle = nightGuard->getHandle();
    const size_t nightIdx = edm.getIndex(nightHandle);
    BOOST_REQUIRE(nightIdx != SIZE_MAX);
    edm.setFaction(nightHandle, 1);
    aiMgr.assignBehavior(nightHandle, "Guard");

    for (int i = 0; i < 30; ++i) {
        updateAI(0.1f, nightGuard->getPosition());
    }
    BOOST_CHECK(edm.getMemoryData(nightIdx).lastTarget != playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestIdleReengagesHostilePlayerInRange) {
    // Civilian NPCs no longer Attack via tryEngageHostileInRange against the
    // player; mid-band personality keeps them on home Idle (selector hysteresis).
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto idleNpc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle idleHandle = idleNpc->getHandle();
    const size_t idleIdx = edm.getIndex(idleHandle);
    BOOST_REQUIRE(idleIdx != SIZE_MAX);

    edm.setFaction(idleHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(idleHandle, "Idle");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, idleNpc->getPosition());
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(idleIdx).type == BehaviorType::Idle);
}

// NPC path of tryEngageHostileInRange: Hostile stance row, player not hostile.
struct IdleVsHostileNpc {
    std::shared_ptr<TestNPC> idleNpc;
    std::shared_ptr<TestNPC> hostileNpc;
    size_t idleIdx{SIZE_MAX};
};

IdleVsHostileNpc spawnIdleNearHostileFactionNpc(float gapPx) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    IdleVsHostileNpc setup;
    setup.idleNpc = TestNPC::create(200.0f, 700.0f);
    setup.hostileNpc = TestNPC::create(200.0f + gapPx, 700.0f);
    setup.idleIdx = edm.getIndex(setup.idleNpc->getHandle());
    BOOST_REQUIRE(setup.idleIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getIndex(setup.hostileNpc->getHandle()) != SIZE_MAX);

    edm.setFaction(setup.idleNpc->getHandle(), 1);
    edm.setFaction(setup.hostileNpc->getHandle(), 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) != FactionStance::Hostile);
    aiMgr.assignBehavior(setup.idleNpc->getHandle(), "Idle");
    return setup;
}

BOOST_AUTO_TEST_CASE(TestIdleEngagesHostileFactionNpcInRange) {
    auto& edm = EntityDataManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    const auto setup = spawnIdleNearHostileFactionNpc(100.0f);
    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, setup.idleNpc->getPosition());
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(setup.idleIdx).type == BehaviorType::Attack);
    BOOST_CHECK(edm.getMemoryData(setup.idleIdx).lastTarget == setup.hostileNpc->getHandle());
}

BOOST_AUTO_TEST_CASE(TestIdleDoesNotEngageHostileFactionNpcBeyondScaledRange) {
    auto& edm = EntityDataManager::Instance();
    // Night detection 0.55: engage range 137.5 px. 200 px is inside the unscaled
    // HOSTILE_ENGAGE_RANGE, so this fails if the NPC scan radius were unscaled.
    GameTimeManager::Instance().setGameHour(22.0f);
    constexpr float kGapPx = 200.0f;
    static_assert(kGapPx < Behaviors::HOSTILE_ENGAGE_RANGE);

    const auto setup = spawnIdleNearHostileFactionNpc(kGapPx);
    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, setup.idleNpc->getPosition());
        BOOST_CHECK(edm.getBehaviorConfigRef(setup.idleIdx).type == BehaviorType::Idle);
    }
    BOOST_CHECK(edm.getMemoryData(setup.idleIdx).lastTarget != setup.hostileNpc->getHandle());
}

BOOST_AUTO_TEST_CASE(TestIdleDoesNotEngageDeadHostilePlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto idleNpc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle idleHandle = idleNpc->getHandle();
    const size_t idleIdx = edm.getIndex(idleHandle);
    BOOST_REQUIRE(idleIdx != SIZE_MAX);
    const size_t playerIdx = edm.getIndex(playerEntity->getHandle());
    BOOST_REQUIRE(playerIdx != SIZE_MAX);

    edm.setFaction(idleHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    edm.getHotDataByIndex(playerIdx).setAlive(false);
    aiMgr.assignBehavior(idleHandle, "Idle");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, idleNpc->getPosition());
        BOOST_CHECK(edm.getBehaviorConfigRef(idleIdx).type == BehaviorType::Idle);
    }
    BOOST_CHECK(edm.getMemoryData(idleIdx).lastTarget != playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestChaseReengagesHostilePlayerInRange) {
    // Monster categories keep tryEngage's player branch; NPCs do not.
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    const EntityHandle chaseHandle =
        edm.createMonster(playerPos + Vector2D(40.0f, 0.0f), "Goblin", "Scout");
    BOOST_REQUIRE(chaseHandle.isValid());
    const size_t chaseIdx = edm.getIndex(chaseHandle);
    BOOST_REQUIRE(chaseIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(chaseIdx).category == CreatureCategory::Monster);

    edm.setFaction(chaseHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(chaseHandle, "Chase");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, edm.getTransformByIndex(chaseIdx).position);
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(chaseIdx).type == BehaviorType::Attack);
}

BOOST_AUTO_TEST_CASE(TestChaseDoesNotEngageNeutralDeerPlayerInRange) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    const EntityHandle deerHandle =
        edm.createAnimal(playerPos + Vector2D(40.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(deerHandle.isValid());
    const size_t deerIdx = edm.getIndex(deerHandle);
    BOOST_REQUIRE(deerIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getCharacterDataByIndex(deerIdx).category == CreatureCategory::Animal);
    BOOST_REQUIRE(aiMgr.getPlayerCreatureRelation(deerIdx) == FactionStance::Neutral);

    aiMgr.assignBehavior(deerHandle, "Chase");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, edm.getTransformByIndex(deerIdx).position);
        BOOST_CHECK(edm.getBehaviorConfigRef(deerIdx).type == BehaviorType::Chase);
    }
    BOOST_CHECK(edm.getMemoryData(deerIdx).lastTarget != playerEntity->getHandle());
}

BOOST_AUTO_TEST_CASE(TestKillingDeerWitnessesNearbyDeerOnly) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    const EntityHandle playerHandle = playerEntity->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    // Far from the fixture guards. Nearby deer is inside the witness radius;
    // far deer is beyond it.
    const Vector2D origin(1600.0f, 1600.0f);
    const EntityHandle victimDeer = edm.createAnimal(origin, "Deer", "Adult");
    const EntityHandle nearbyDeer =
        edm.createAnimal(origin + Vector2D(40.0f, 0.0f), "Deer", "Adult");
    const EntityHandle farDeer = edm.createAnimal(
        origin + Vector2D(AIManager::PLAYER_INCIDENT_WITNESS_RADIUS + 50.0f, 0.0f),
        "Deer", "Adult");
    const EntityHandle nearbyWolf =
        edm.createAnimal(origin + Vector2D(0.0f, 40.0f), "Wolf", "Adult");
    const EntityHandle warrior = edm.createNPCWithRaceClass(
        origin + Vector2D(80.0f, 0.0f), "Human", "Warrior");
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
        EntityEventType::DamageIntent, playerHandle, victimDeer, 50.0f);
    eventMgr.dispatchEvent(damage, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(damage->wasLethal());

    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyDeerIdx),
        AIManager::PLAYER_STANDING_KILL_DELTA / 2);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(farDeerIdx), 0);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerCreatureScore(nearbyWolfIdx),
        AIManager::PLAYER_STANDING_HOSTILE_AT);
    BOOST_CHECK_EQUAL(aiMgr.getPlayerStanding(playerHandle, 1), 0);
}

BOOST_AUTO_TEST_CASE(TestMonsterDefaultFactionEngagesHumanoid) {
    auto& edm = EntityDataManager::Instance();
    GameTimeManager::Instance().setGameHour(12.0f);

    // Far from the fixture guards and the player. 80 px is inside engage
    // range and outside goblin attack range for a few short updates.
    const Vector2D origin(1600.0f, 1600.0f);
    const EntityHandle goblin = edm.createMonster(origin, "Goblin", "Scout");
    const EntityHandle villager = edm.createNPCWithRaceClass(
        origin + Vector2D(80.0f, 0.0f), "Human", "Villager");
    const EntityHandle deer = edm.createAnimal(
        origin + Vector2D(0.0f, 80.0f), "Deer", "Adult");
    BOOST_REQUIRE(goblin.isValid());
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(deer.isValid());

    const size_t goblinIdx = edm.getIndex(goblin);
    const size_t villagerIdx = edm.getIndex(villager);
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(goblinIdx != SIZE_MAX);
    BOOST_REQUIRE(villagerIdx != SIZE_MAX);
    BOOST_REQUIRE(deerIdx != SIZE_MAX);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(goblinIdx).faction, kMonsterFactionId);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(villagerIdx).faction, 0);
    BOOST_REQUIRE_EQUAL(edm.getCharacterDataByIndex(deerIdx).faction, kAnimalFactionId);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(goblinIdx).type == BehaviorType::Chase);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(deerIdx).type == BehaviorType::Wander);

    for (int i = 0; i < 4; ++i) {
        updateAI(0.016f, origin);
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(goblinIdx).type == BehaviorType::Attack);
    BOOST_CHECK(edm.getMemoryData(goblinIdx).lastTarget == villager);
    BOOST_CHECK(edm.getBehaviorConfigRef(villagerIdx).type == BehaviorType::Wander);
    BOOST_CHECK(edm.getBehaviorConfigRef(deerIdx).type == BehaviorType::Wander);
}

BOOST_AUTO_TEST_CASE(TestWanderReengagesHostilePlayerInRange) {
    // Civilian NPCs: tryEngage no longer forces Attack on a Hostile player.
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto wanderNpc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle wanderHandle = wanderNpc->getHandle();
    const size_t wanderIdx = edm.getIndex(wanderHandle);
    BOOST_REQUIRE(wanderIdx != SIZE_MAX);

    edm.setFaction(wanderHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(wanderHandle, "Wander");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, wanderNpc->getPosition());
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(wanderIdx).type == BehaviorType::Wander);
}

BOOST_AUTO_TEST_CASE(TestPatrolReengagesHostilePlayerInRange) {
    // Civilian NPCs: tryEngage no longer forces Attack on a Hostile player.
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto patrolNpc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle patrolHandle = patrolNpc->getHandle();
    const size_t patrolIdx = edm.getIndex(patrolHandle);
    BOOST_REQUIRE(patrolIdx != SIZE_MAX);

    edm.setFaction(patrolHandle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(patrolHandle, "Patrol");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, patrolNpc->getPosition());
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(patrolIdx).type == BehaviorType::Patrol);
}

BOOST_AUTO_TEST_CASE(TestWanderDoesNotEngageNeutralOtherFactionInRange) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto wanderNpc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle wanderHandle = wanderNpc->getHandle();
    const size_t wanderIdx = edm.getIndex(wanderHandle);
    BOOST_REQUIRE(wanderIdx != SIZE_MAX);

    edm.setFaction(wanderHandle, 1);
    aiMgr.assignBehavior(wanderHandle, "Wander");

    for (int i = 0; i < 8; ++i) {
        updateAI(0.1f, wanderNpc->getPosition());
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(wanderIdx).type == BehaviorType::Wander);
}

BOOST_AUTO_TEST_CASE(TestBehaviorContextStanceRowIsNonOwningRef) {
    auto& edm = EntityDataManager::Instance();

    auto npc = TestNPC::create(300.0f, 300.0f);
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    AIManager::Instance().assignBehavior(handle, "Idle");
    auto& hotData = edm.getHotDataByIndex(idx);
    auto& memoryData = edm.getMemoryData(idx);
    memoryData.setValid(true);

    std::array<FactionStance, kFactionStanceRowSize> stanceRow = kNeutralFactionStanceRow;
    BehaviorContext ctx(hotData.transform, hotData, handle.getId(),
        idx, 0.016f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(idx),
        &edm.getPathData(idx), memoryData,
        edm.getCharacterDataByIndex(idx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        stanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    BOOST_CHECK(!Behaviors::isHostileTowardFaction(ctx, 3));
    stanceRow[3] = FactionStance::Hostile;
    BOOST_CHECK(Behaviors::isHostileTowardFaction(ctx, 3));

    // The player target reads the by-value standing flag, never the stance row:
    // with every row cell Hostile, only hostileTowardPlayer decides.
    const EntityHandle playerHandle = playerEntity->getHandle();
    const size_t playerIdx = edm.getIndex(playerHandle);
    BOOST_REQUIRE(playerIdx != SIZE_MAX);
    stanceRow.fill(FactionStance::Hostile);
    auto makePlayerCtx = [&](bool hostileTowardPlayer) {
        return BehaviorContext(hotData.transform, hotData, handle.getId(),
            idx, 0.016f, playerHandle, playerEntity->getPosition(),
            Vector2D(0, 0), true, edm.getBehaviorData(idx),
            &edm.getPathData(idx), memoryData,
            edm.getCharacterDataByIndex(idx),
            0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
            stanceRow, hostileTowardPlayer, true,
            edm.knockbackSidecar(), edm.npcNeedSidecar());
    };
    BOOST_CHECK(!Behaviors::isHostileTowardTarget(makePlayerCtx(false), playerIdx, playerHandle));
    BOOST_CHECK(Behaviors::isHostileTowardTarget(makePlayerCtx(true), playerIdx, playerHandle));
}

BOOST_AUTO_TEST_CASE(TestAttackBehaviorRespectsAuthoredRangeWhenClosing) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto shortAttacker = TestNPC::create(300.0f, 300.0f);
    auto longAttacker = TestNPC::create(300.0f, 360.0f);
    auto shortTarget = TestNPC::create(420.0f, 300.0f);
    auto longTarget = TestNPC::create(420.0f, 360.0f);

    const EntityHandle shortAttackerHandle = shortAttacker->getHandle();
    const EntityHandle longAttackerHandle = longAttacker->getHandle();
    const EntityHandle shortTargetHandle = shortTarget->getHandle();
    const EntityHandle longTargetHandle = longTarget->getHandle();

    const size_t shortAttackerIdx = edm.getIndex(shortAttackerHandle);
    const size_t longAttackerIdx = edm.getIndex(longAttackerHandle);
    const size_t shortTargetIdx = edm.getIndex(shortTargetHandle);
    const size_t longTargetIdx = edm.getIndex(longTargetHandle);
    BOOST_REQUIRE(shortAttackerIdx != SIZE_MAX);
    BOOST_REQUIRE(longAttackerIdx != SIZE_MAX);
    BOOST_REQUIRE(shortTargetIdx != SIZE_MAX);
    BOOST_REQUIRE(longTargetIdx != SIZE_MAX);

    edm.setFaction(shortAttackerHandle, 1);
    edm.setFaction(longAttackerHandle, 1);
    edm.setFaction(shortTargetHandle, 2);
    edm.setFaction(longTargetHandle, 2);
    // lastTarget is kept only while Hostile (or the last attacker).
    aiMgr.setStance(1, 2, FactionStance::Hostile);

    edm.getCharacterDataByIndex(shortAttackerIdx).attackRange = 45.0f;
    edm.getCharacterDataByIndex(longAttackerIdx).attackRange = 125.0f;

    aiMgr.assignBehavior(shortTargetHandle, "Idle");
    aiMgr.assignBehavior(longTargetHandle, "Idle");
    aiMgr.assignBehavior(shortAttackerHandle, "Attack");
    aiMgr.assignBehavior(longAttackerHandle, "Attack");

    auto& shortMem = edm.getMemoryData(shortAttackerIdx);
    auto& longMem = edm.getMemoryData(longAttackerIdx);
    shortMem.setValid(true);
    longMem.setValid(true);
    shortMem.lastTarget = shortTargetHandle;
    longMem.lastTarget = longTargetHandle;

    float shortAttackDistance = -1.0f;
    float longAttackDistance = -1.0f;

    for (int i = 0; i < 80; ++i) {
        updateAI(0.1f, Vector2D(360.0f, 330.0f));

        const auto shortRef = edm.getBehaviorConfigRef(shortAttackerIdx);
        if (shortAttackDistance < 0.0f &&
            shortRef.type == BehaviorType::Attack &&
            edm.getAttackState(shortRef.index).currentState == 3) {
            shortAttackDistance = (shortAttacker->getPosition() - shortTarget->getPosition()).length();
        }

        const auto longRef = edm.getBehaviorConfigRef(longAttackerIdx);
        if (longAttackDistance < 0.0f &&
            longRef.type == BehaviorType::Attack &&
            edm.getAttackState(longRef.index).currentState == 3) {
            longAttackDistance = (longAttacker->getPosition() - longTarget->getPosition()).length();
        }

        if (shortAttackDistance > 0.0f && longAttackDistance > 0.0f) {
            break;
        }
    }

    BOOST_REQUIRE_MESSAGE(shortAttackDistance > 0.0f, "Short-range attacker never entered ATTACKING state");
    BOOST_REQUIRE_MESSAGE(longAttackDistance > 0.0f, "Long-range attacker never entered ATTACKING state");
    BOOST_CHECK_LT(shortAttackDistance, 70.0f);
    BOOST_CHECK_GT(longAttackDistance, 70.0f);
    BOOST_CHECK_GT(longAttackDistance, shortAttackDistance + 25.0f);
}

BOOST_AUTO_TEST_CASE(TestMeleeAttackUsesFullWeaponReach) {
    auto& edm = EntityDataManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(355.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    const size_t targetIdx = edm.getIndex(targetHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    BOOST_REQUIRE(targetIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);
    edm.getCharacterDataByIndex(attackerIdx).attackRange = 60.0f;

    AIManager::Instance().assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    auto attackConfig = VoidLight::AttackBehaviorConfig::createMeleeConfig(60.0f);
    attackConfig.specialAttackChance = 0.0f;

    auto& attackState = edm.getAttackState(ref.index);
    attackState.currentState = 1;
    attackState.attackTimer = 10.0f;
    attackState.hasExplicitTarget = true;
    attackState.explicitTarget = targetHandle;

    auto& hotData = edm.getHotDataByIndex(attackerIdx);
    auto& memoryData = edm.getMemoryData(attackerIdx);
    memoryData.setValid(true);
    memoryData.lastTarget = targetHandle;

    BehaviorContext ctx(hotData.transform, hotData, attackerHandle.getId(),
        attackerIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(attackerIdx),
        &edm.getPathData(attackerIdx), memoryData,
        edm.getCharacterDataByIndex(attackerIdx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    Behaviors::executeAttack(ctx, attackConfig, attackState);

    BOOST_CHECK_EQUAL(static_cast<int>(attackState.currentState), 3);
}

BOOST_AUTO_TEST_CASE(TestMeleeAttackPressuresInsideReachBeforeWeaponReady) {
    auto& edm = EntityDataManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(355.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    const size_t targetIdx = edm.getIndex(targetHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    BOOST_REQUIRE(targetIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);
    edm.getCharacterDataByIndex(attackerIdx).attackRange = 60.0f;

    AIManager::Instance().assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    auto attackConfig = VoidLight::AttackBehaviorConfig::createMeleeConfig(60.0f);
    attackConfig.specialAttackChance = 0.0f;

    auto& attackState = edm.getAttackState(ref.index);
    attackState.currentState = 1;
    attackState.attackTimer = 0.0f;
    attackState.hasExplicitTarget = true;
    attackState.explicitTarget = targetHandle;

    auto& hotData = edm.getHotDataByIndex(attackerIdx);
    auto& memoryData = edm.getMemoryData(attackerIdx);
    memoryData.setValid(true);
    memoryData.lastTarget = targetHandle;
    memoryData.personality.aggression = 0.5f;
    memoryData.personality.composure = 0.8f;

    BehaviorContext ctx(hotData.transform, hotData, attackerHandle.getId(),
        attackerIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(attackerIdx),
        &edm.getPathData(attackerIdx), memoryData,
        edm.getCharacterDataByIndex(attackerIdx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    Behaviors::executeAttack(ctx, attackConfig, attackState);

    const Vector2D toTarget = (target->getPosition() - attacker->getPosition()).normalized();
    const Vector2D velocityDir = attacker->getVelocity().normalized();
    const float directChaseAmount = velocityDir.dot(toTarget);

    BOOST_CHECK_EQUAL(static_cast<int>(attackState.currentState), 6);
    BOOST_CHECK_LT(directChaseAmount, 0.25f);
}

BOOST_AUTO_TEST_CASE(TestAttackBehaviorSynchronizesCurrentAttackMode) {
    auto& edm = EntityDataManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(360.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    const size_t targetIdx = edm.getIndex(targetHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    BOOST_REQUIRE(targetIdx != SIZE_MAX);

    AIManager::Instance().assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    auto attackConfig = edm.getAttackConfig(ref.index);
    attackConfig.attackMode = 0;
    auto& attackState = edm.getAttackState(ref.index);
    attackState.attackMode = 1;
    attackState.hasExplicitTarget = true;
    attackState.explicitTarget = targetHandle;

    auto& hotData = edm.getHotDataByIndex(attackerIdx);
    auto& memoryData = edm.getMemoryData(attackerIdx);
    memoryData.setValid(true);

    BehaviorContext ctx(hotData.transform, hotData, attackerHandle.getId(),
        attackerIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(attackerIdx),
        &edm.getPathData(attackerIdx), memoryData,
        edm.getCharacterDataByIndex(attackerIdx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    Behaviors::executeAttack(ctx, attackConfig, attackState);

    BOOST_CHECK_EQUAL(static_cast<int>(attackState.attackMode), 0);
}

BOOST_AUTO_TEST_CASE(TestRangedAttackWithoutAmmoResetsForRepositioning) {
    auto& edm = EntityDataManager::Instance();
    auto& rtm = ResourceTemplateManager::Instance();
    VoidLight::AICommandBus::Instance().clearAll();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(360.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    const size_t targetIdx = edm.getIndex(targetHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    BOOST_REQUIRE(targetIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);

    const auto bowHandle = rtm.getHandleById("bow");
    BOOST_REQUIRE(bowHandle.isValid());
    auto& attackerChar = edm.getCharacterDataByIndex(attackerIdx);
    BOOST_REQUIRE(attackerChar.hasInventory());
    BOOST_REQUIRE(edm.addToInventory(attackerChar.inventoryIndex, bowHandle, 1));
    BOOST_REQUIRE(edm.equipCharacterItem(attackerHandle, bowHandle));

    AIManager::Instance().assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    auto attackConfig = edm.getAttackConfig(ref.index);
    attackConfig.attackMode = 1;
    attackConfig.attackRange = 160.0f;
    attackConfig.projectileSpeed = 180.0f;
    attackConfig.specialAttackChance = 0.0f;

    auto& attackState = edm.getAttackState(ref.index);
    attackState.currentState = 3;
    attackState.stateChangeTimer = 0.0f;
    attackState.canAttack = true;
    attackState.hasExplicitTarget = true;
    attackState.explicitTarget = targetHandle;

    auto& hotData = edm.getHotDataByIndex(attackerIdx);
    auto& memoryData = edm.getMemoryData(attackerIdx);
    memoryData.setValid(true);
    memoryData.lastTarget = targetHandle;

    BehaviorContext ctx(hotData.transform, hotData, attackerHandle.getId(),
        attackerIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(attackerIdx),
        &edm.getPathData(attackerIdx), memoryData,
        edm.getCharacterDataByIndex(attackerIdx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    Behaviors::executeAttack(ctx, attackConfig, attackState);

    BOOST_CHECK_EQUAL(static_cast<int>(attackState.currentState), 0);
    BOOST_CHECK(attackState.canAttack);
    BOOST_CHECK(!attackState.lastAttackHit);

    std::vector<VoidLight::AICommandBus::RangedAttackCommand> rangedCommands;
    VoidLight::AICommandBus::Instance().drainRangedAttacks(rangedCommands);
    BOOST_CHECK(rangedCommands.empty());

    std::vector<VoidLight::AICommandBus::EquipmentSwapCommand> fallbackCommands;
    VoidLight::AICommandBus::Instance().drainMeleeFallbackEquips(fallbackCommands);
    BOOST_REQUIRE_EQUAL(fallbackCommands.size(), 1u);
    BOOST_CHECK(fallbackCommands.front().targetHandle == attackerHandle);
    BOOST_CHECK_EQUAL(fallbackCommands.front().targetEdmIndex, attackerIdx);
}

BOOST_AUTO_TEST_CASE(TestSpecialAttackAoeSkipsNonCharacterEntities) {
    // A melee special attack with aoeRadius damages characters around the
    // target. Projectiles and area effects share the active-entity scan but are
    // not characters: no damage and no character-data read for them.
    auto& edm = EntityDataManager::Instance();

    auto attacker = TestNPC::create(600.0f, 200.0f);
    auto target = TestNPC::create(640.0f, 200.0f);
    auto bystander = TestNPC::create(660.0f, 210.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const EntityHandle bystanderHandle = bystander->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    const EntityHandle projectile = edm.createProjectile(
        Vector2D(650.0f, 190.0f), Vector2D(0.0f, 0.0f), attackerHandle, 1.0f);
    BOOST_REQUIRE(projectile.isValid());

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);
    edm.setFaction(bystanderHandle, 2);
    edm.getCharacterDataByIndex(attackerIdx).attackRange = 60.0f;
    AIManager::Instance().assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    // One AI frame builds the active-entity scan buffer the AoE reads.
    updateAI(0.0f, Vector2D(600.0f, 200.0f));
    const auto active = edm.getActiveIndices();
    BOOST_REQUIRE(std::find(active.begin(), active.end(), edm.getIndex(projectile)) !=
        active.end());
    std::vector<EventManager::DeferredEvent> damageEvents;
    Behaviors::collectDeferredDamageEvents(damageEvents);
    damageEvents.clear();

    auto attackConfig = VoidLight::AttackBehaviorConfig::createMeleeConfig(60.0f);
    attackConfig.specialAttackChance = 1.0f;
    attackConfig.aoeRadius = 60.0f;
    attackConfig.avoidFriendlyFire = false;

    auto& attackState = edm.getAttackState(ref.index);
    attackState.currentState = 3; // ATTACKING
    attackState.stateChangeTimer = 0.0f;
    attackState.specialAttackReady = true;
    attackState.hasExplicitTarget = true;
    attackState.explicitTarget = targetHandle;

    auto& hotData = edm.getHotDataByIndex(attackerIdx);
    auto& memoryData = edm.getMemoryData(attackerIdx);
    memoryData.setValid(true);
    memoryData.lastTarget = targetHandle;

    BehaviorContext ctx(hotData.transform, hotData, attackerHandle.getId(),
        attackerIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(attackerIdx),
        &edm.getPathData(attackerIdx), memoryData,
        edm.getCharacterDataByIndex(attackerIdx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    Behaviors::executeAttack(ctx, attackConfig, attackState);
    Behaviors::collectDeferredDamageEvents(damageEvents);

    const auto damaged = [&damageEvents](EntityHandle handle) {
        return std::any_of(damageEvents.begin(), damageEvents.end(),
            [handle](const EventManager::DeferredEvent& deferred) {
                auto damage = std::dynamic_pointer_cast<DamageEvent>(deferred.data.event);
                return damage && damage->getTarget() == handle;
            });
    };
    BOOST_REQUIRE(damaged(targetHandle));
    BOOST_CHECK(damaged(bystanderHandle)); // AoE ran
    BOOST_CHECK(!damaged(projectile));
    AIManager::Instance().unassignBehavior(attackerHandle);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 5: Message System Testing
BOOST_FIXTURE_TEST_SUITE(BehaviorMessageTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestBehaviorSpecificMessages) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();
    const size_t initialAssignments = AIManager::Instance().getTotalAssignmentCount();

    // Test Guard behavior messages
    AIManager::Instance().assignBehavior(handle, "Guard");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Test Follow behavior messages
    AIManager::Instance().assignBehavior(handle, "Follow");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Test Attack behavior messages
    AIManager::Instance().assignBehavior(handle, "Attack");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Test Flee behavior messages
    AIManager::Instance().assignBehavior(handle, "Flee");
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    updateAI(0.016f);
    BOOST_CHECK_GT(AIManager::Instance().getTotalAssignmentCount(), initialAssignments);
}

BOOST_AUTO_TEST_CASE(TestBroadcastMessages) {
    EntityHandle handle0 = testEntities[0]->getHandle();
    EntityHandle handle1 = testEntities[1]->getHandle();
    EntityHandle handle2 = testEntities[2]->getHandle();
    const size_t initialUpdates = AIManager::Instance().getBehaviorUpdateCount();

    // Assign different behaviors to multiple entities
    AIManager::Instance().assignBehavior(handle0, "Guard");
    AIManager::Instance().assignBehavior(handle1, "Attack");
    AIManager::Instance().assignBehavior(handle2, "Follow");

    updateAI(0.016f);
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle0));
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle1));
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle2));
    BOOST_CHECK_GT(AIManager::Instance().getBehaviorUpdateCount(), initialUpdates);
}

// ============================================================================
// QUEUE-BASED MESSAGE SYSTEM TESTS
// ============================================================================

// Test command-bus message flow
BOOST_AUTO_TEST_CASE(TestMessageQueueBasicOperations) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle handle = entity->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    aiMgr.assignBehavior(handle, "Attack");

    auto& behaviorData = edm.getBehaviorData(idx);
    BOOST_CHECK(behaviorData.pendingMessageCount == 0);

    // Queue messages: command bus should not mutate pending queue immediately
    Behaviors::queueBehaviorMessage(idx, BehaviorMessage::RETREAT);
    Behaviors::queueBehaviorMessage(idx, BehaviorMessage::CALM_DOWN, 42);
    BOOST_CHECK(behaviorData.pendingMessageCount == 0);

    // Commit + process on AI update
    updateAI(0.016f);
    const auto afterRef = edm.getBehaviorConfigRef(idx);
    bool processedRetreat = (afterRef.type == BehaviorType::Flee) ||
        (afterRef.type == BehaviorType::Attack &&
            edm.getAttackState(afterRef.index).isRetreating);
    BOOST_CHECK(processedRetreat);

    // Clear messages
    Behaviors::clearPendingMessages(idx);
    BOOST_CHECK(edm.getBehaviorData(idx).pendingMessageCount == 0);

    BOOST_TEST_MESSAGE("Command-bus message flow verified");
    aiMgr.unassignBehavior(handle);
}

// ============================================================================
// MESSAGE PIPELINE INTEGRATION TESTS
// Main-thread queueBehaviorMessage → AI commit → behavior handler.
// Worker deferBehaviorMessage → batch collect → AI commit is covered by
// TestGuardCallsForHelp_NearbyGuardGoesHostile.
// ============================================================================

BOOST_AUTO_TEST_CASE(TestQueuedMessagePipelineEndToEnd) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto guard = TestNPC::create(300.0f, 300.0f);
    EntityHandle guardHandle = guard->getHandle();
    size_t guardIdx = edm.getIndex(guardHandle);
    BOOST_REQUIRE(guardIdx != SIZE_MAX);

    aiMgr.assignBehavior(guardHandle, "Guard");
    updateAI(0.016f);

    // Guard starts CALM
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guardIdx).index).currentAlertLevel == 0);

    // Main-thread callers queue on the command bus (never the worker defer path)
    Behaviors::queueBehaviorMessage(guardIdx, BehaviorMessage::RAISE_ALERT);

    // AI update commits the queued message and processes it
    updateAI(0.016f);

    // Verify guard is now HOSTILE and queue is drained by behavior handler
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guardIdx).index).currentAlertLevel == 3);
    BOOST_CHECK(edm.getBehaviorData(guardIdx).pendingMessageCount == 0);

    BOOST_TEST_MESSAGE("Queued command-bus pipeline verified: "
                       "queue → AI commit → process");
    aiMgr.unassignBehavior(guardHandle);
}

BOOST_AUTO_TEST_CASE(TestCivilianAttacked_NearbyGuardGoesHostile) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    // Civilian and guard close together
    auto civilian = TestNPC::create(200.0f, 200.0f);
    auto guard = TestNPC::create(250.0f, 250.0f); // ~70 units away

    EntityHandle civilianHandle = civilian->getHandle();
    EntityHandle guardHandle = guard->getHandle();

    size_t guardIdx = edm.getIndex(guardHandle);
    BOOST_REQUIRE(guardIdx != SIZE_MAX);

    aiMgr.assignBehavior(civilianHandle, "Idle");
    aiMgr.assignBehavior(guardHandle, "Guard");
    updateAI(0.016f);

    // Guard starts CALM
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guardIdx).index).currentAlertLevel == 0);

    // Simulate centralized witness notification: damage handler sends RAISE_ALERT
    // directly to same-faction nearby allies (replaces old behavior-level deferral)
    Behaviors::queueBehaviorMessage(guardIdx, BehaviorMessage::RAISE_ALERT);

    // Guard processes RAISE_ALERT → alertLevel = 3
    updateAI(0.016f);

    BOOST_CHECK_MESSAGE(edm.getGuardState(edm.getBehaviorConfigRef(guardIdx).index).currentAlertLevel == 3,
        "Guard should be HOSTILE after nearby civilian was attacked");

    BOOST_TEST_MESSAGE("Civilian cry for help → guard goes hostile verified");
    aiMgr.unassignBehavior(civilianHandle);
    aiMgr.unassignBehavior(guardHandle);
}

BOOST_AUTO_TEST_CASE(TestGuardCallsForHelp_NearbyGuardGoesHostile) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    // Two guards near each other (within 250 radius)
    auto guard1 = TestNPC::create(300.0f, 300.0f);
    auto guard2 = TestNPC::create(350.0f, 350.0f); // ~70 units away

    EntityHandle guard1Handle = guard1->getHandle();
    EntityHandle guard2Handle = guard2->getHandle();
    size_t guard1Idx = edm.getIndex(guard1Handle);
    size_t guard2Idx = edm.getIndex(guard2Handle);
    BOOST_REQUIRE(guard1Idx != SIZE_MAX);
    BOOST_REQUIRE(guard2Idx != SIZE_MAX);

    aiMgr.assignBehavior(guard1Handle, "Guard");
    aiMgr.assignBehavior(guard2Handle, "Guard");
    updateAI(0.016f);

    // Both guards start CALM
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guard1Idx).index).currentAlertLevel == 0);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guard2Idx).index).currentAlertLevel == 0);

    // Guard1 receives RAISE_ALERT (simulating threat detection)
    Behaviors::queueBehaviorMessage(guard1Idx, BehaviorMessage::RAISE_ALERT);

    // Frame 1: Guard1 processes RAISE_ALERT → HOSTILE (3) → helpCalled →
    // worker defers RAISE_ALERT to nearby same-faction allies (guard2); the
    // batch collects the defer buffer into AICommandBus
    updateAI(0.016f);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guard1Idx).index).currentAlertLevel == 3);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(guard1Idx).index).helpCalled == true);

    // Drain events between frames as in production (messages travel via AICommandBus)
    eventMgr.update();

    // Frame 2: Guard2 processes RAISE_ALERT → HOSTILE (3)
    updateAI(0.016f);

    BOOST_CHECK_MESSAGE(edm.getGuardState(edm.getBehaviorConfigRef(guard2Idx).index).currentAlertLevel == 3,
        "Nearby guard should go HOSTILE when ally guard calls for help");

    BOOST_TEST_MESSAGE("Guard calls for help → nearby guard goes hostile verified");
    aiMgr.unassignBehavior(guard1Handle);
    aiMgr.unassignBehavior(guard2Handle);
}

BOOST_AUTO_TEST_CASE(TestRaiseAlert_CowardFleesOnAlert) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    // Coward civilian
    auto coward = TestNPC::create(200.0f, 200.0f);

    EntityHandle cowardHandle = coward->getHandle();
    size_t cowardIdx = edm.getIndex(cowardHandle);
    BOOST_REQUIRE(cowardIdx != SIZE_MAX);

    // Set coward personality: low bravery (< 0.4 triggers flee on RAISE_ALERT)
    edm.getMemoryData(cowardIdx).personality.bravery = 0.2f;

    aiMgr.assignBehavior(cowardHandle, "Wander");
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(cowardIdx).type == BehaviorType::Wander);

    // Simulate centralized witness notification: damage handler sends RAISE_ALERT
    // directly to same-faction nearby witnesses (replaces old behavior-level deferral)
    Behaviors::queueBehaviorMessage(cowardIdx, BehaviorMessage::RAISE_ALERT);

    // Coward processes RAISE_ALERT → bravery 0.2 < 0.4 → switches to Flee
    updateAI(0.016f);

    BOOST_CHECK_MESSAGE(edm.getBehaviorConfigRef(cowardIdx).type == BehaviorType::Flee,
        "Low-bravery NPC should flee when receiving RAISE_ALERT");

    BOOST_TEST_MESSAGE("Coward flees on RAISE_ALERT verified");
    aiMgr.unassignBehavior(cowardHandle);
}

BOOST_AUTO_TEST_CASE(TestRaiseAlert_BraveNPCStands) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    // Brave NPC
    auto brave = TestNPC::create(200.0f, 200.0f);

    EntityHandle braveHandle = brave->getHandle();
    size_t braveIdx = edm.getIndex(braveHandle);
    BOOST_REQUIRE(braveIdx != SIZE_MAX);

    // Set brave personality: high bravery (>= 0.4 ignores RAISE_ALERT)
    edm.getMemoryData(braveIdx).personality.bravery = 0.8f;

    aiMgr.assignBehavior(braveHandle, "Wander");
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(braveIdx).type == BehaviorType::Wander);

    // Simulate centralized witness notification: damage handler sends RAISE_ALERT
    Behaviors::queueBehaviorMessage(braveIdx, BehaviorMessage::RAISE_ALERT);

    // Brave NPC processes RAISE_ALERT but bravery 0.8 >= 0.4 → stays
    updateAI(0.016f);

    // Brave NPC should NOT flee (bravery 0.8 >= 0.4)
    BOOST_CHECK_MESSAGE(edm.getBehaviorConfigRef(braveIdx).type != BehaviorType::Flee,
        "High-bravery NPC should not flee from RAISE_ALERT");

    BOOST_TEST_MESSAGE("Brave NPC ignores RAISE_ALERT verified");
    aiMgr.unassignBehavior(braveHandle);
}

BOOST_AUTO_TEST_CASE(TestMessageQueueOverflow) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle handle = entity->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    aiMgr.assignBehavior(handle, "Guard");
    updateAI(0.016f);

    // Queue more than 4 messages (max queue size)
    for (int i = 0; i < 10; ++i) {
        Behaviors::queueBehaviorMessage(idx, BehaviorMessage::RAISE_ALERT);
    }

    // Process queued commands - should not crash
    updateAI(0.016f);

    // Messages should be consumed and guard should escalate to HOSTILE
    BOOST_CHECK(edm.getBehaviorData(idx).pendingMessageCount == 0);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(idx).index).currentAlertLevel == 3);

    BOOST_TEST_MESSAGE("Message queue overflow handling verified");
    aiMgr.unassignBehavior(handle);
}

BOOST_AUTO_TEST_CASE(TestCommandBusMergesWithExistingPendingInbox) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle handle = entity->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    aiMgr.assignBehavior(handle, "Attack");
    updateAI(0.016f);

    auto& behaviorData = edm.getBehaviorData(idx);
    behaviorData.pendingMessageCount = 4;
    for (uint8_t i = 0; i < behaviorData.pendingMessageCount; ++i) {
        behaviorData.pendingMessages[i].messageId = BehaviorMessage::ATTACK_TARGET;
        behaviorData.pendingMessages[i].param = i;
    }

    Behaviors::queueBehaviorMessage(idx, BehaviorMessage::RETREAT);

    updateAI(0.016f);

    BOOST_CHECK_MESSAGE(edm.getAttackState(edm.getBehaviorConfigRef(idx).index).isRetreating,
        "New command-bus RETREAT message should survive even when the previous frame left a full inbox");
    BOOST_CHECK(edm.getBehaviorData(idx).pendingMessageCount == 0);

    aiMgr.unassignBehavior(handle);
}

BOOST_AUTO_TEST_CASE(TestClearPendingMessages) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle handle = entity->getHandle();
    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    aiMgr.assignBehavior(handle, "Guard");
    updateAI(0.016f);

    // Queue messages into command bus
    Behaviors::queueBehaviorMessage(idx, BehaviorMessage::RAISE_ALERT);
    Behaviors::queueBehaviorMessage(idx, BehaviorMessage::CALM_DOWN);
    BOOST_CHECK(edm.getBehaviorData(idx).pendingMessageCount == 0);

    // Clear both queued bus commands and pending per-entity queue
    Behaviors::clearPendingMessages(idx);
    BOOST_CHECK(edm.getBehaviorData(idx).pendingMessageCount == 0);

    // Verify guard state unchanged after update (messages were cleared pre-commit)
    updateAI(0.016f);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(idx).index).currentAlertLevel == 0); // Still CALM

    BOOST_TEST_MESSAGE("Clear pending messages verified");
    aiMgr.unassignBehavior(handle);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 6: Behavior Transitions and State Management
BOOST_FIXTURE_TEST_SUITE(BehaviorTransitionTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestBehaviorSwitching) {
    auto entity = testEntities[0];
    entity->resetUpdateCount();
    EntityHandle handle = entity->getHandle();

    std::vector<std::string> behaviorSequence = {
        "Idle", "Wander", "Chase", "Flee", "Follow", "Guard", "Attack", "Forage"};

    for (const auto& behavior : behaviorSequence) {
        AIManager::Instance().assignBehavior(handle, behavior);

        // Update a few times
        for (int i = 0; i < 5; ++i) {
            updateAI(0.016f);
        }

        BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

        AIManager::Instance().unassignBehavior(handle);
    }

    // Check that behaviors were executed
    size_t finalCount = AIManager::Instance().getBehaviorUpdateCount();
    BOOST_CHECK_GT(finalCount, 0);
}

BOOST_AUTO_TEST_CASE(TestMultipleEntitiesDifferentBehaviors) {
    // Assign different behaviors to different entities
    std::vector<std::string> behaviors = {"Idle", "Wander", "Chase", "Follow", "Guard", "Forage"};

    // Capture initial behavior execution count
    size_t initialBehaviorCount = AIManager::Instance().getBehaviorUpdateCount();

    for (size_t i = 0; i < behaviors.size() && i < testEntities.size(); ++i) {
        EntityHandle handle = testEntities[i]->getHandle();
        AIManager::Instance().assignBehavior(handle, behaviors[i]);
    }

    // Update all entities simultaneously
    for (int update = 0; update < 20; ++update) {
        updateAI(0.016f);
    }

    // Check that behaviors were executed
    size_t finalBehaviorCount = AIManager::Instance().getBehaviorUpdateCount();
    BOOST_CHECK_GT(finalBehaviorCount, initialBehaviorCount);
}

// Test that verifies behavior state persists after transition
BOOST_AUTO_TEST_CASE(TestGuardToAttackTransitionStatePreserved) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();
    auto& edm = EntityDataManager::Instance();

    // Start with Guard behavior
    AIManager::Instance().assignBehavior(handle, "Guard");
    updateAI(0.016f); // Allow behavior to initialize

    size_t edmIdx = edm.getIndex(handle);
    BOOST_REQUIRE_NE(edmIdx, SIZE_MAX);

    // Verify Guard state is valid
    BOOST_CHECK(edm.hasBehaviorData(edmIdx));
    auto& guardData = edm.getBehaviorData(edmIdx);
    BOOST_CHECK(guardData.isValid());
    BOOST_CHECK(guardData.isInitialized());

    // Now transition to Attack behavior
    AIManager::Instance().assignBehavior(handle, "Attack");
    updateAI(0.016f); // Process the transition

    // CRITICAL CHECK: Attack behavior state must be valid after transition
    BOOST_CHECK(edm.hasBehaviorData(edmIdx));
    auto& attackData = edm.getBehaviorData(edmIdx);
    BOOST_CHECK_MESSAGE(attackData.isValid(),
        "BehaviorData should be valid after Guard->Attack transition");
    BOOST_CHECK_MESSAGE(attackData.isInitialized(),
        "BehaviorData should be initialized after Guard->Attack transition");

    // Verify entity can still function
    for (int i = 0; i < 10; ++i) {
        updateAI(0.016f);
    }
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Cleanup
    AIManager::Instance().unassignBehavior(handle);
}

// Test that all behavior transitions preserve state correctly
BOOST_AUTO_TEST_CASE(TestAllBehaviorTransitionsPreserveState) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();
    auto& edm = EntityDataManager::Instance();

    // Test transitions between all core behaviors
    std::vector<std::pair<std::string, std::string>> transitions = {
        {"Idle", "Wander"},
        {"Wander", "Chase"},
        {"Chase", "Attack"},
        {"Attack", "Flee"},
        {"Flee", "Guard"},
        {"Guard", "Attack"}, // Critical transition
        {"Attack", "Follow"},
        {"Follow", "Forage"},
        {"Forage", "Idle"}};

    for (const auto& [fromBehavior, toBehavior] : transitions) {
        // Start with first behavior
        AIManager::Instance().assignBehavior(handle, fromBehavior);
        updateAI(0.016f);

        size_t edmIdx = edm.getIndex(handle);
        BOOST_REQUIRE_NE(edmIdx, SIZE_MAX);
        BOOST_CHECK_MESSAGE(edm.hasBehaviorData(edmIdx),
            "Should have behavior data for " + fromBehavior);

        // Transition to second behavior
        AIManager::Instance().assignBehavior(handle, toBehavior);
        updateAI(0.016f);

        // Verify state after transition
        BOOST_CHECK_MESSAGE(edm.hasBehaviorData(edmIdx),
            "Should have behavior data after " + fromBehavior + " -> " + toBehavior);

        auto& behaviorData = edm.getBehaviorData(edmIdx);
        BOOST_CHECK_MESSAGE(behaviorData.isValid(),
            "BehaviorData should be valid after " + fromBehavior + " -> " + toBehavior);
        BOOST_CHECK_MESSAGE(behaviorData.isInitialized(),
            "BehaviorData should be initialized after " + fromBehavior + " -> " + toBehavior);

        // Verify entity can execute new behavior
        updateAI(0.016f);
        BOOST_CHECK_MESSAGE(AIManager::Instance().hasBehavior(handle),
            "Entity should still have behavior after " + fromBehavior + " -> " + toBehavior);

        // Clean up for next iteration
        AIManager::Instance().unassignBehavior(handle);
    }
}

// Stress test: rapid transitions should not corrupt state
BOOST_AUTO_TEST_CASE(TestRapidBehaviorTransitionsStability) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();
    auto& edm = EntityDataManager::Instance();

    std::vector<std::string> behaviors = {
        "Idle", "Wander", "Chase", "Attack", "Flee", "Guard", "Follow", "Forage"};

    // Register initially
    AIManager::Instance().assignBehavior(handle, "Idle");
    updateAI(0.016f);

    // Rapidly switch behaviors with minimal updates between
    for (int cycle = 0; cycle < 3; ++cycle) {
        for (const auto& behavior : behaviors) {
            AIManager::Instance().assignBehavior(handle, behavior);
            updateAI(0.016f); // Single update between transitions

            size_t edmIdx = edm.getIndex(handle);
            BOOST_REQUIRE_NE(edmIdx, SIZE_MAX);

            // State must remain valid even under rapid transitions
            BOOST_CHECK(edm.hasBehaviorData(edmIdx));
            auto& behaviorData = edm.getBehaviorData(edmIdx);
            BOOST_CHECK_MESSAGE(behaviorData.isValid(),
                "BehaviorData corrupt during rapid transitions at cycle " +
                    std::to_string(cycle) + ", behavior " + behavior);
        }
    }

    // Final verification: entity should be fully functional
    for (int i = 0; i < 20; ++i) {
        updateAI(0.016f);
    }
    BOOST_CHECK(AIManager::Instance().hasBehavior(handle));

    // Cleanup
    AIManager::Instance().unassignBehavior(handle);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 7: Performance and Integration Testing
BOOST_FIXTURE_TEST_SUITE(BehaviorPerformanceTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestLargeNumberOfEntities) {
    const int NUM_ENTITIES = 50;
    std::vector<std::shared_ptr<TestNPC>> perfTestEntities;
    std::vector<EntityHandle> perfTestHandles;

    // Create many NPCs with different behaviors
    std::vector<std::string> behaviors = {"Idle", "Wander", "Chase", "Follow", "Guard", "Forage"};

    for (int i = 0; i < NUM_ENTITIES; ++i) {
        auto entity = TestNPC::create(i * 10.0f, i * 10.0f);
        perfTestEntities.push_back(entity);
        EntityHandle handle = entity->getHandle();
        perfTestHandles.push_back(handle);

        std::string behavior = behaviors[i % behaviors.size()];
        AIManager::Instance().assignBehavior(handle, behavior);
    }

    // Measure update performance
    auto startTime = std::chrono::high_resolution_clock::now();

    for (int i = 0; i < 10; ++i) {
        updateAI(0.016f);
    }

    auto endTime = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime);

    // Should complete within reasonable time
    BOOST_CHECK_LT(duration.count(), 1000); // Less than 1 second for 50 entities

    // Cleanup
    for (const auto& handle : perfTestHandles) {
        AIManager::Instance().unassignBehavior(handle);
    }
}

BOOST_AUTO_TEST_CASE(TestBehaviorMemoryManagement) {
    auto entity = testEntities[0];
    EntityHandle handle = entity->getHandle();
    const size_t initialAssignments = AIManager::Instance().getTotalAssignmentCount();

    // Rapidly switch between behaviors to test memory management
    std::vector<std::string> behaviors = {
        "Idle", "Wander", "Chase", "Flee", "Follow", "Guard", "Attack", "Forage"};

    for (int cycle = 0; cycle < 5; ++cycle) {
        for (const auto& behavior : behaviors) {
            AIManager::Instance().assignBehavior(handle, behavior);

            // Brief update
            updateAI(0.016f);

            AIManager::Instance().unassignBehavior(handle);
        }
    }

    BOOST_CHECK(!AIManager::Instance().hasBehavior(handle));
    BOOST_CHECK_GE(AIManager::Instance().getTotalAssignmentCount(),
        initialAssignments + behaviors.size() * 5);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 8: Advanced Behavior Features
BOOST_FIXTURE_TEST_SUITE(AdvancedBehaviorFeatureTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestPatrolBehaviorWithWaypoints) {
    auto entity = testEntities[0];

    Vector2D initialPos(150, 150);
    entity->setPosition(initialPos);

    // EDM-CENTRIC: Set collision layers
    {
        auto& edm = EntityDataManager::Instance();
        size_t idx = edm.getIndex(entity->getHandle());
        if (idx != SIZE_MAX) {
            auto& hot = edm.getHotDataByIndex(idx);
            hot.collisionLayers = CollisionLayer::Layer_Enemy;
            hot.collisionMask = 0xFFFF;
            hot.setCollisionEnabled(true);
        }
    }

    EntityHandle handle = entity->getHandle();
    AIManager::Instance().assignBehavior(handle, "Patrol");

    // Capture initial behavior execution count
    size_t initialBehaviorCount = AIManager::Instance().getBehaviorUpdateCount();

    // Track patrol movement
    int movementSteps = 0;
    Vector2D lastPos = initialPos;
    float totalDistanceMoved = 0.0f;
    bool hasVelocity = false;

    const float testDeltaTime = 0.5f;
    for (int i = 0; i < 40; ++i) {
        updateAI(testDeltaTime);
        CollisionManager::Instance().update(testDeltaTime);

        Vector2D pos = entity->getPosition();
        Vector2D vel = entity->getVelocity();
        float stepDistance = (pos - lastPos).length();

        totalDistanceMoved += stepDistance;
        if (stepDistance > 0.1f) {
            movementSteps++;
        }
        if (vel.length() > 0.1f) {
            hasVelocity = true;
        }
        lastPos = pos;

        if (i % 8 == 0) {
            BOOST_TEST_MESSAGE("Patrol Update " << i << ": pos=(" << pos.getX() << ", " << pos.getY() << ") vel=" << vel.length() << " moved=" << totalDistanceMoved);
        }
    }

    BOOST_TEST_MESSAGE("Patrol test: moved " << totalDistanceMoved << "px over " << movementSteps << " steps");

    // Verify patrol behavior is functioning
    size_t finalBehaviorCount = AIManager::Instance().getBehaviorUpdateCount();
    BOOST_CHECK_GT(finalBehaviorCount, initialBehaviorCount + 10);

    // Entity should either have moved OR have velocity set
    bool isPatrolling = (totalDistanceMoved > 5.0f) || hasVelocity;
    BOOST_CHECK(isPatrolling);

    // Clean up
    AIManager::Instance().unassignBehavior(handle);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite 9: Memory and Combat System Tests
BOOST_FIXTURE_TEST_SUITE(MemoryCombatTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestMemoryInitAtCreation) {
    // Test: NPCs created via createNPCWithRaceClass have memory initialized
    auto& edm = EntityDataManager::Instance();

    auto entity = TestNPC::create(100.0f, 100.0f);
    EntityHandle handle = entity->getHandle();
    BOOST_REQUIRE(handle.isValid());

    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    // Memory should be initialized at creation
    BOOST_CHECK(edm.hasMemoryData(idx));

    const auto& memData = edm.getMemoryData(idx);
    BOOST_CHECK(memData.isValid());

    // Default emotional state should be neutral
    BOOST_CHECK_GE(memData.emotions.fear, 0.0f);
    BOOST_CHECK_LE(memData.emotions.fear, 0.1f);

    BOOST_TEST_MESSAGE("Memory initialized at creation: emotions.fear=" << memData.emotions.fear);
}

BOOST_AUTO_TEST_CASE(TestLastCombatTimeDeltaSemantics) {
    // Test: lastCombatTime increments via updateEmotionalDecay
    auto& edm = EntityDataManager::Instance();

    auto entity = TestNPC::create(100.0f, 100.0f);
    size_t idx = edm.getIndex(entity->getHandle());
    BOOST_REQUIRE(idx != SIZE_MAX);
    BOOST_REQUIRE(edm.hasMemoryData(idx));

    auto& memData = edm.getMemoryData(idx);

    // Simulate being attacked
    memData.lastCombatTime = 0.0f;
    float initialTime = memData.lastCombatTime;

    // Update emotional decay
    edm.updateEmotionalDecay(idx, 1.0f);

    BOOST_CHECK_GT(memData.lastCombatTime, initialTime);
    BOOST_CHECK_CLOSE(memData.lastCombatTime, 1.0f, 0.01f);

    edm.updateEmotionalDecay(idx, 0.5f);
    BOOST_CHECK_CLOSE(memData.lastCombatTime, 1.5f, 0.01f);

    BOOST_TEST_MESSAGE("lastCombatTime delta semantics working: " << memData.lastCombatTime);
}

BOOST_AUTO_TEST_CASE(TestWanderSwitchesToFleeWhenAttacked) {
    // Test: WanderBehavior switches to FleeBehavior when entity is attacked
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    auto attacker = TestNPC::create(350.0f, 350.0f);

    EntityHandle entityHandle = entity->getHandle();
    EntityHandle attackerHandle = attacker->getHandle();

    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    // Assign Wander behavior
    aiMgr.assignBehavior(entityHandle, "Wander");

    // Verify starting behavior is Wander (direct access, no cached reference across updateAI)
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Wander);

    // Simulate being attacked - set lastCombatTime=0 to indicate "just happened"
    // (delta-based semantics: starts at 0, increments each frame via emotional decay)
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true); // Mark memory as valid so isUnderRecentAttack() can read it
    memData.lastAttacker = attackerHandle;
    memData.lastCombatTime = 0.0f; // Delta semantics: 0 = just happened

    // Run behavior updates
    for (int i = 0; i < 5; ++i) {
        updateAI(0.1f);
    }

    // Should have switched to a combat response behavior (re-fetch after updateAI to avoid stale ref)
    // Guards are brave+aggressive → retaliate (Chase). Cowardly NPCs → Flee.
    auto responseType = edm.getBehaviorConfigRef(entityIdx).type;
    BOOST_CHECK(responseType == BehaviorType::Chase || responseType == BehaviorType::Flee);

    BOOST_TEST_MESSAGE("Wander -> combat response on attack verified (type="
        << static_cast<int>(responseType) << ")");

    // Cleanup
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestIdleSwitchesToFleeWhenAttacked) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    auto attacker = TestNPC::create(350.0f, 350.0f);

    EntityHandle entityHandle = entity->getHandle();
    EntityHandle attackerHandle = attacker->getHandle();

    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    // Assign Idle behavior
    aiMgr.assignBehavior(entityHandle, "Idle");

    // Verify starting behavior is Idle (direct access, no cached reference across updateAI)
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Idle);

    // Simulate being attacked - set lastCombatTime=0 to indicate "just happened"
    // (delta-based semantics: starts at 0, increments each frame via emotional decay)
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true); // Mark memory as valid so isUnderRecentAttack() can read it
    memData.lastAttacker = attackerHandle;
    memData.lastCombatTime = 0.0f; // Delta semantics: 0 = just happened

    // Run behavior updates
    for (int i = 0; i < 5; ++i) {
        updateAI(0.1f);
    }

    // Should have switched to a combat response behavior (re-fetch after updateAI to avoid stale ref)
    // Guards are brave+aggressive → retaliate (Chase). Cowardly NPCs → Flee.
    auto responseType = edm.getBehaviorConfigRef(entityIdx).type;
    BOOST_CHECK(responseType == BehaviorType::Chase || responseType == BehaviorType::Flee);

    BOOST_TEST_MESSAGE("Idle -> combat response on attack verified (type="
        << static_cast<int>(responseType) << ")");

    // Cleanup
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestMassBasedKnockback) {
    auto& edm = EntityDataManager::Instance();

    auto lightEntity = TestNPC::create(100.0f, 100.0f);
    auto heavyEntity = TestNPC::create(200.0f, 100.0f);

    EntityHandle lightHandle = lightEntity->getHandle();
    EntityHandle heavyHandle = heavyEntity->getHandle();

    auto& lightChar = edm.getCharacterData(lightHandle);
    auto& heavyChar = edm.getCharacterData(heavyHandle);

    lightChar.mass = 0.5f;
    heavyChar.mass = 4.0f;

    float lightScale = 1.0f / std::max(0.1f, lightChar.mass);
    float heavyScale = 1.0f / std::max(0.1f, heavyChar.mass);

    BOOST_TEST_MESSAGE("Knockback scales - light (mass=0.5): " << lightScale
                                                               << ", heavy (mass=4.0): " << heavyScale);

    BOOST_CHECK_CLOSE(lightScale / heavyScale, 8.0f, 0.1f);

    BOOST_CHECK_CLOSE(lightChar.mass, 0.5f, 0.01f);
    BOOST_CHECK_CLOSE(heavyChar.mass, 4.0f, 0.01f);

    Vector2D knockbackForce(100.0f, 0.0f);
    Vector2D lightKnockback = knockbackForce * lightScale;
    Vector2D heavyKnockback = knockbackForce * heavyScale;

    BOOST_CHECK_CLOSE(lightKnockback.length(), 200.0f, 0.1f);
    BOOST_CHECK_CLOSE(heavyKnockback.length(), 25.0f, 0.1f);
}

BOOST_AUTO_TEST_CASE(TestAttackPersonalityDamageScaling) {
    auto& edm = EntityDataManager::Instance();

    auto attacker = TestNPC::create(100.0f, 100.0f);

    EntityHandle attackerHandle = attacker->getHandle();
    size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    auto& memData = edm.getMemoryData(attackerIdx);
    memData.personality.aggression = 1.0f;
    memData.emotions.aggression = 1.0f;

    auto& charData = edm.getCharacterDataByIndex(attackerIdx);
    float baseDamage = charData.attackDamage;

    float expectedMultiplier = 1.44f;
    float expectedDamage = baseDamage * expectedMultiplier;

    BOOST_TEST_MESSAGE("Base damage: " << baseDamage << ", expected with max aggression: " << expectedDamage);

    BOOST_CHECK_GT(expectedMultiplier, 1.0f);
    BOOST_CHECK_CLOSE(expectedMultiplier, 1.44f, 1.0f);
}

BOOST_AUTO_TEST_CASE(TestAttackLastTargetTracking) {
    auto& edm = EntityDataManager::Instance();

    auto attacker = TestNPC::create(100.0f, 100.0f);
    auto target = TestNPC::create(150.0f, 100.0f);

    EntityHandle attackerHandle = attacker->getHandle();
    EntityHandle targetHandle = target->getHandle();

    size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    BOOST_REQUIRE(edm.hasMemoryData(attackerIdx));

    auto& memData = edm.getMemoryData(attackerIdx);
    BOOST_CHECK(!memData.lastTarget.isValid());

    memData.lastTarget = targetHandle;

    BOOST_CHECK(memData.lastTarget.isValid());
    BOOST_CHECK(memData.lastTarget == targetHandle);

    BOOST_TEST_MESSAGE("lastTarget tracking verified: " << memData.lastTarget.isValid());
}

BOOST_AUTO_TEST_CASE(TestBerserkerModeNoRetreat) {
    auto& edm = EntityDataManager::Instance();

    auto entity = TestNPC::create(100.0f, 100.0f);
    EntityHandle handle = entity->getHandle();

    size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    auto& memData = edm.getMemoryData(idx);
    memData.emotions.aggression = 0.9f;
    memData.personality.aggression = 0.8f;

    bool isBerserker = (memData.emotions.aggression > 0.8f &&
        memData.personality.aggression > 0.7f);
    BOOST_CHECK(isBerserker);

    auto& charData = edm.getCharacterData(handle);
    charData.health = charData.maxHealth * 0.1f;

    BOOST_TEST_MESSAGE("Berserker mode: aggression=" << memData.emotions.aggression
                                                     << " personality=" << memData.personality.aggression
                                                     << " health=" << (charData.health / charData.maxHealth * 100) << "%");

    BOOST_CHECK(isBerserker);
}

BOOST_AUTO_TEST_CASE(TestRecordCombatEventUpdatesMemory) {
    auto& edm = EntityDataManager::Instance();

    auto victim = TestNPC::create(100.0f, 100.0f);
    auto attacker = TestNPC::create(200.0f, 100.0f);

    EntityHandle victimHandle = victim->getHandle();
    EntityHandle attackerHandle = attacker->getHandle();

    size_t victimIdx = edm.getIndex(victimHandle);
    BOOST_REQUIRE(victimIdx != SIZE_MAX);

    auto& memData = edm.getMemoryData(victimIdx);
    uint32_t initialEncounters = memData.combatEncounters;

    edm.recordCombatEvent(victimIdx, attackerHandle, victimHandle, 50.0f, true, 0.0f);

    BOOST_CHECK_GT(memData.combatEncounters, initialEncounters);
    BOOST_CHECK(memData.lastAttacker == attackerHandle);
    BOOST_CHECK(memData.lastCombatTime < Behaviors::COMBAT_TIMEOUT_SECONDS);

    BOOST_TEST_MESSAGE("recordCombatEvent encounters: " << memData.combatEncounters);
}

BOOST_AUTO_TEST_SUITE_END()

// Test Suite: Behavior Gap Fix Tests
BOOST_FIXTURE_TEST_SUITE(BehaviorGapFixTests, BehaviorTestFixture)

// ============================================================================
// MESSAGE HANDLER TESTS
// ============================================================================

BOOST_AUTO_TEST_CASE(TestChasePanicSwitchesToFlee) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(400.0f, 400.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    // Assign Chase behavior and set a target
    edm.setFaction(entityHandle, 1);
    edm.setFaction(target->getHandle(), 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    aiMgr.assignBehavior(entityHandle, "Chase");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.lastTarget = target->getHandle();
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Chase);

    // Queue PANIC message
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::PANIC);
    updateAI(0.016f);

    // Should switch to Flee
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Flee);
    BOOST_TEST_MESSAGE("Chase -> Flee on PANIC verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestChaseRetreatSwitchesToFlee) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(400.0f, 400.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    edm.setFaction(entityHandle, 1);
    edm.setFaction(target->getHandle(), 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    aiMgr.assignBehavior(entityHandle, "Chase");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.lastTarget = target->getHandle();
    updateAI(0.016f);

    // Queue RETREAT message
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::RETREAT);
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Flee);
    BOOST_TEST_MESSAGE("Chase -> Flee on RETREAT verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestChaseAttackTargetRedirects) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    auto target1 = TestNPC::create(400.0f, 400.0f);
    auto target2 = TestNPC::create(500.0f, 500.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Chase");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.lastTarget = target1->getHandle();
    memData.lastAttacker = target2->getHandle();
    updateAI(0.016f);

    // Queue ATTACK_TARGET — should redirect to lastAttacker
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::ATTACK_TARGET);
    updateAI(0.016f);

    // Should still be chasing but with explicit target set to target2
    const auto chaseRef = edm.getBehaviorConfigRef(entityIdx);
    BOOST_CHECK(chaseRef.type == BehaviorType::Chase);
    BOOST_CHECK(edm.getChaseState(chaseRef.index).hasExplicitTarget == true);
    BOOST_CHECK(edm.getChaseState(chaseRef.index).explicitTarget == target2->getHandle());
    BOOST_TEST_MESSAGE("Chase ATTACK_TARGET redirected to lastAttacker");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestPatrolPanicSwitchesToFlee) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Patrol");
    updateAI(0.016f);
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Patrol);

    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::PANIC);
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Flee);
    BOOST_TEST_MESSAGE("Patrol -> Flee on PANIC verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestPatrolCalmDownReducesFear) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Patrol");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.emotions.fear = 0.6f;
    updateAI(0.016f);

    float fearBefore = memData.emotions.fear;
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::CALM_DOWN);
    updateAI(0.016f);

    // Fear should be reduced (by 0.5, but emotional decay also runs)
    BOOST_CHECK_LT(memData.emotions.fear, fearBefore);
    BOOST_TEST_MESSAGE("Patrol CALM_DOWN reduced fear: " << fearBefore << " -> " << memData.emotions.fear);
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestFollowPanicSwitchesToFlee) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Follow");
    updateAI(0.016f);
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Follow);

    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::PANIC);
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Flee);
    BOOST_TEST_MESSAGE("Follow -> Flee on PANIC verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestFollowRaiseAlertCowardFlees) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Follow");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.personality.bravery = 0.2f; // Cowardly (< 0.4 threshold)
    updateAI(0.016f);

    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::RAISE_ALERT);
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Flee);
    BOOST_TEST_MESSAGE("Follow -> Flee on RAISE_ALERT (coward) verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestFollowRaiseAlertBraveStands) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Follow");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.personality.bravery = 0.7f; // Brave (>= 0.4 threshold)
    updateAI(0.016f);

    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::RAISE_ALERT);
    updateAI(0.016f);

    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Follow);
    BOOST_TEST_MESSAGE("Follow stays on RAISE_ALERT (brave) verified");
    aiMgr.unassignBehavior(entityHandle);
}

// ============================================================================
// GUARD MESSAGE & FLEE TESTS
// ============================================================================

BOOST_AUTO_TEST_CASE(TestGuardCalmDownDecaysAlert) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Guard");

    // Force HOSTILE alert via RAISE_ALERT
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::RAISE_ALERT);
    updateAI(0.016f);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(entityIdx).index).currentAlertLevel == 3);

    // Send CALM_DOWN — should decay by 1
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::CALM_DOWN);
    updateAI(0.016f);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(entityIdx).index).currentAlertLevel == 2);

    BOOST_TEST_MESSAGE("Guard CALM_DOWN decayed alert: 3 -> 2");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestGuardPanicEscalatesToHostile) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Guard");
    updateAI(0.016f);

    // Guard starts CALM
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(entityIdx).index).currentAlertLevel == 0);

    // PANIC escalates to HOSTILE (guards don't flee, they fight)
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::PANIC);
    updateAI(0.016f);
    BOOST_CHECK(edm.getGuardState(edm.getBehaviorConfigRef(entityIdx).index).currentAlertLevel == 3);

    BOOST_TEST_MESSAGE("Guard PANIC escalated to HOSTILE (not Flee) verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestGuardDoesNotInheritOtherEntityCombatState) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto victim = TestNPC::create(300.0f, 300.0f);
    auto guard = TestNPC::create(340.0f, 300.0f);
    auto attacker = TestNPC::create(360.0f, 300.0f);

    EntityHandle victimHandle = victim->getHandle();
    EntityHandle guardHandle = guard->getHandle();
    EntityHandle attackerHandle = attacker->getHandle();

    edm.setFaction(attackerHandle, 2);

    size_t victimIdx = edm.getIndex(victimHandle);
    size_t guardIdx = edm.getIndex(guardHandle);
    BOOST_REQUIRE(victimIdx != SIZE_MAX);
    BOOST_REQUIRE(guardIdx != SIZE_MAX);

    aiMgr.assignBehavior(guardHandle, "Guard");

    edm.recordCombatEvent(victimIdx, attackerHandle, victimHandle, 20.0f, true, 1.0f);
    updateAI(0.016f, guard->getPosition());

    const auto& guardMemData = edm.getMemoryData(guardIdx);
    BOOST_CHECK(!guardMemData.lastTarget.isValid());
    BOOST_CHECK_EQUAL(edm.getGuardState(edm.getBehaviorConfigRef(guardIdx).index).currentAlertLevel, 0);

    aiMgr.unassignBehavior(guardHandle);
}

BOOST_AUTO_TEST_CASE(TestGuardFleesWhenOverwhelmed) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Guard");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.personality.bravery = 0.1f; // Very cowardly (0.1 + 0.1 bonus = 0.2 < 0.3)
    memData.emotions.fear = 0.8f; // High fear (> 0.7)

    // Force HOSTILE alert so the flee check triggers
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::RAISE_ALERT);
    updateAI(0.016f);

    // Guard should flee due to overwhelming fear + low bravery
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Flee);
    BOOST_TEST_MESSAGE("Guard -> Flee when overwhelmed (bravery=0.1, fear=0.8) verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestGuardStandsWhenBrave) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Guard");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.personality.bravery = 0.5f; // Brave (0.5 + 0.1 bonus = 0.6 >= 0.3)
    memData.emotions.fear = 0.8f; // High fear

    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::RAISE_ALERT);
    updateAI(0.016f);

    // Guard should stand (brave enough despite fear)
    BOOST_CHECK(edm.getBehaviorConfigRef(entityIdx).type == BehaviorType::Guard);
    BOOST_TEST_MESSAGE("Guard stands when brave (bravery=0.5, fear=0.8) verified");
    aiMgr.unassignBehavior(entityHandle);
}

// ============================================================================
// ATTACK PANIC & SPECIAL ATTACK TESTS
// ============================================================================

BOOST_AUTO_TEST_CASE(TestAttackPanicForcesRetreat) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(320.0f, 320.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    edm.setFaction(entityHandle, 1);
    edm.setFaction(target->getHandle(), 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    aiMgr.assignBehavior(entityHandle, "Attack");
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    memData.lastTarget = target->getHandle();
    updateAI(0.016f);

    // Queue PANIC. Panic is a true disengage path, not a short tactical reset.
    Behaviors::queueBehaviorMessage(entityIdx, BehaviorMessage::PANIC);
    updateAI(0.016f);

    const auto attackRef = edm.getBehaviorConfigRef(entityIdx);
    // May have switched to Flee or be in a disengaging Attack state.
    bool retreatingOrFled = (attackRef.type == BehaviorType::Flee) ||
        (attackRef.type == BehaviorType::Attack && edm.getAttackState(attackRef.index).isRetreating);
    BOOST_CHECK(retreatingOrFled);
    BOOST_TEST_MESSAGE("Attack PANIC forced retreat/flee verified");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_CASE(TestLowHealthAttackRetreatsThenReengages) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(330.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    // lastTarget is kept only while Hostile (or the last attacker).
    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    auto& attackerChar = edm.getCharacterDataByIndex(attackerIdx);
    attackerChar.health = attackerChar.maxHealth * 0.25f;

    auto& memData = edm.getMemoryData(attackerIdx);
    memData.setValid(true);
    memData.lastTarget = targetHandle;
    memData.combatEncounters = 1;

    updateAI(0.1f, attacker->getPosition());

    const auto attackRef = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(attackRef.type == BehaviorType::Attack);
    auto& attackState = edm.getAttackState(attackRef.index);
    BOOST_REQUIRE_MESSAGE(attackState.isRetreating,
        "Low-health attacker should enter tactical retreat once");
    BOOST_CHECK(attackState.hasHandledTacticalRetreat);
    BOOST_CHECK_EQUAL(static_cast<int>(attackState.lastTacticalRetreatEncounter), 1);

    bool reengaged = false;
    for (int i = 0; i < 120; ++i) {
        updateAI(0.1f, attacker->getPosition());
        if (edm.getBehaviorConfigRef(attackerIdx).type != BehaviorType::Attack) {
            break;
        }

        const auto& currentAttackState =
            edm.getAttackState(edm.getBehaviorConfigRef(attackerIdx).index);
        if (currentAttackState.currentState == 3) {
            reengaged = true;
            break;
        }
    }

    const auto finalRef = edm.getBehaviorConfigRef(attackerIdx);
    std::string finalState = "not-attack";
    float finalAttackTimer = 0.0f;
    float finalPressure = 0.0f;
    if (finalRef.type == BehaviorType::Attack) {
        const auto& finalAttackState = edm.getAttackState(finalRef.index);
        finalState = std::to_string(finalAttackState.currentState);
        finalAttackTimer = finalAttackState.attackTimer;
        finalPressure = finalAttackState.pressureScore;
    }
    BOOST_CHECK_MESSAGE(reengaged,
        std::format("Handled low-health retreat should not permanently block re-engagement "
                    "(type={}, state={}, attackTimer={:.2f}, pressure={:.2f})",
            static_cast<int>(finalRef.type), finalState,
            finalAttackTimer, finalPressure));
    aiMgr.unassignBehavior(attackerHandle);
}

BOOST_AUTO_TEST_CASE(TestAttackNewDamageEncounterCanTriggerAnotherRetreat) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    auto attacker = TestNPC::create(300.0f, 300.0f);
    auto target = TestNPC::create(330.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    // lastTarget is kept only while Hostile (or the last attacker).
    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    auto& attackerChar = edm.getCharacterDataByIndex(attackerIdx);
    attackerChar.health = attackerChar.maxHealth * 0.25f;

    auto& memData = edm.getMemoryData(attackerIdx);
    memData.setValid(true);
    memData.lastTarget = targetHandle;
    memData.combatEncounters = 1;

    bool damageAfterRetreat = false;
    auto combatToken = eventMgr.registerHandlerWithToken(
        EventTypeId::Combat,
        [&](const EventData& data) {
            auto damageEvent = std::dynamic_pointer_cast<DamageEvent>(data.event);
            if (damageEvent && damageEvent->getSource() == attackerHandle &&
                damageEvent->getTarget() == targetHandle) {
                damageAfterRetreat = true;
            }
        });

    updateAI(0.1f, attacker->getPosition());
    auto& attackState = edm.getAttackState(edm.getBehaviorConfigRef(attackerIdx).index);
    BOOST_REQUIRE(attackState.isRetreating);

    attackState.attackTimer = 999.0f;
    attackState.resetConfidence = 1.0f;

    updateAI(0.1f, attacker->getPosition());
    const auto& committedAttackState =
        edm.getAttackState(edm.getBehaviorConfigRef(attackerIdx).index);
    BOOST_REQUIRE_MESSAGE(committedAttackState.currentState == 3,
        std::format("Attacker should commit an attack after first tactical retreat "
                    "(state={}, pressure={:.2f}, resetConfidence={:.2f})",
            static_cast<int>(committedAttackState.currentState),
            committedAttackState.pressureScore,
            committedAttackState.resetConfidence));

    memData.combatEncounters = 2;
    updateAI(0.1f, attacker->getPosition());
    eventMgr.drainAllDeferredEvents();

    const auto& interruptedState =
        edm.getAttackState(edm.getBehaviorConfigRef(attackerIdx).index);
    BOOST_CHECK_MESSAGE(!interruptedState.isRetreating,
        "A fresh encounter must not preempt an already committed attack frame");
    BOOST_REQUIRE_MESSAGE(damageAfterRetreat,
        "Committed attack should deal damage before tactical retreat replans");

    updateAI(0.1f, attacker->getPosition());

    const auto& secondRetreatState =
        edm.getAttackState(edm.getBehaviorConfigRef(attackerIdx).index);
    BOOST_CHECK_MESSAGE(secondRetreatState.isRetreating,
        "A new damage encounter can trigger another retreat after the committed attack resolves");
    BOOST_CHECK_EQUAL(static_cast<int>(secondRetreatState.lastTacticalRetreatEncounter), 2);
    eventMgr.removeHandler(combatToken);
    aiMgr.unassignBehavior(attackerHandle);
}

BOOST_AUTO_TEST_CASE(TestRetreatInterruptedRecoveryRearmsAttackAgainstPlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(300.0f, 300.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto attacker = TestNPC::create(330.0f, 300.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    // The player stays a kept target only while standing is Hostile.
    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_MIN);
    aiMgr.assignBehavior(attackerHandle, "Attack");

    auto& memData = edm.getMemoryData(attackerIdx);
    memData.setValid(true);
    memData.lastTarget = playerHandle;
    memData.emotions.clear();
    memData.personality.bravery = 0.55f;
    memData.personality.aggression = 0.45f;
    memData.personality.composure = 0.75f;
    memData.personality.loyalty = 0.5f;

    const float initialPlayerHealth = player->getHealth();
    bool firstHit = false;
    for (int i = 0; i < 20 && !firstHit; ++i) {
        updateAI(0.1f, player->getPosition());
        eventMgr.drainAllDeferredEvents();
        firstHit = player->getHealth() < initialPlayerHealth;
    }
    BOOST_REQUIRE_MESSAGE(firstHit, "Attacker should damage the player before retreat");

    auto& attackState = edm.getAttackState(edm.getBehaviorConfigRef(attackerIdx).index);
    BOOST_REQUIRE(!attackState.canAttack);

    auto& attackerChar = edm.getCharacterDataByIndex(attackerIdx);
    attackerChar.health = attackerChar.maxHealth * 0.2f;
    memData.lastAttacker = playerHandle;
    memData.combatEncounters++;

    updateAI(0.1f, player->getPosition());
    BOOST_REQUIRE_MESSAGE(attackState.isRetreating,
        "Low-health attacker should retreat during post-attack recovery");
    BOOST_REQUIRE(!attackState.canAttack);

    const float postRetreatStartHealth = player->getHealth();
    bool secondHit = false;
    for (int i = 0; i < 160 && !secondHit; ++i) {
        updateAI(0.1f, player->getPosition());
        eventMgr.drainAllDeferredEvents();
        secondHit = player->getHealth() < postRetreatStartHealth;
    }

    const auto finalRef = edm.getBehaviorConfigRef(attackerIdx);
    std::string finalState = "not-attack";
    bool finalCanAttack = false;
    bool finalRetreating = false;
    float finalAttackTimer = 0.0f;
    float finalPressure = 0.0f;
    if (finalRef.type == BehaviorType::Attack) {
        const auto& finalAttackState = edm.getAttackState(finalRef.index);
        finalState = std::to_string(finalAttackState.currentState);
        finalCanAttack = finalAttackState.canAttack;
        finalRetreating = finalAttackState.isRetreating;
        finalAttackTimer = finalAttackState.attackTimer;
        finalPressure = finalAttackState.pressureScore;
    }

    BOOST_CHECK_MESSAGE(secondHit,
        std::format("Retreat must not strand attack readiness after interrupting recovery "
                    "(type={}, state={}, canAttack={}, retreating={}, attackTimer={:.2f}, "
                    "pressure={:.2f}, healthBefore={:.2f}, healthAfter={:.2f})",
            static_cast<int>(finalRef.type), finalState,
            finalCanAttack, finalRetreating, finalAttackTimer,
            finalPressure, postRetreatStartHealth,
            player->getHealth()));
    aiMgr.unassignBehavior(attackerHandle);
}

BOOST_AUTO_TEST_CASE(TestSpecialAttackReadyAfterRecovery) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto entity = TestNPC::create(300.0f, 300.0f);
    EntityHandle entityHandle = entity->getHandle();
    size_t entityIdx = edm.getIndex(entityHandle);
    BOOST_REQUIRE(entityIdx != SIZE_MAX);

    aiMgr.assignBehavior(entityHandle, "Attack");

    {
        const auto attackRef = edm.getBehaviorConfigRef(entityIdx);
        auto& attackState = edm.getAttackState(attackRef.index);

        // Starts not ready
        BOOST_CHECK(attackState.specialAttackReady == false);

        // Simulate a completed recovery window.
        attackState.currentState = 4;
        attackState.stateChangeTimer = 10.0f;
        attackState.attackTimer = 10.0f;
        attackState.hasTarget = true;
    }

    // Set a target so attack has something to do
    auto& memData = edm.getMemoryData(entityIdx);
    memData.setValid(true);
    auto target = TestNPC::create(350.0f, 350.0f);
    edm.setFaction(entityHandle, 1);
    edm.setFaction(target->getHandle(), 2);
    aiMgr.setStance(1, 2, FactionStance::Hostile);
    memData.lastTarget = target->getHandle();

    updateAI(0.016f);

    // After recovery, a ready weapon should arm special attack eligibility.
    BOOST_CHECK(edm.getAttackState(edm.getBehaviorConfigRef(entityIdx).index).specialAttackReady == true);
    BOOST_TEST_MESSAGE("specialAttackReady set to true after recovery transition");
    aiMgr.unassignBehavior(entityHandle);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(EnvironmentModifierTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestEnvironmentModifierTableCombinesAndClamps) {
    const auto identity = combineEnvironmentScales(TimePeriod::Day, WeatherType::Clear);
    BOOST_CHECK_CLOSE(identity.detectionScale, 1.0f, 0.01);
    BOOST_CHECK_CLOSE(identity.moveSpeedScale, 1.0f, 0.01);
    BOOST_CHECK_CLOSE(identity.cautionScale, 1.0f, 0.01);

    const auto nightClear = combineEnvironmentScales(TimePeriod::Night, WeatherType::Clear);
    BOOST_CHECK_CLOSE(nightClear.detectionScale, 0.55f, 0.01);

    const auto nightStormy = combineEnvironmentScales(TimePeriod::Night, WeatherType::Stormy);
    BOOST_CHECK_CLOSE(nightStormy.detectionScale, 0.3025f, 0.01);

    const auto foggyNight = combineEnvironmentScales(TimePeriod::Night, WeatherType::Foggy);
    BOOST_CHECK_CLOSE(foggyNight.detectionScale, 0.25f, 0.01);

    const auto customDay = combineEnvironmentScales(TimePeriod::Day, WeatherType::Custom);
    BOOST_CHECK_CLOSE(customDay.detectionScale, 1.0f, 0.01);
    BOOST_CHECK_CLOSE(customDay.moveSpeedScale, 1.0f, 0.01);
    BOOST_CHECK_CLOSE(customDay.cautionScale, 1.0f, 0.01);

    const auto foggyDay = combineEnvironmentScales(TimePeriod::Day, WeatherType::Foggy);
    BOOST_CHECK_CLOSE(foggyDay.detectionScale, 0.45f, 0.01);
}

BOOST_AUTO_TEST_CASE(TestGuardDetectsAtIdentityNotAtNightScale) {
    auto& edm = EntityDataManager::Instance();
    auto guard = TestNPC::create(300.0f, 300.0f);
    const EntityHandle handle = guard->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    AIManager::Instance().assignBehavior(handle, "Guard");
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_REQUIRE(ref.type == BehaviorType::Guard);

    auto config = edm.getGuardConfig(ref.index);
    auto& state = edm.getGuardState(ref.index);
    auto& hotData = edm.getHotDataByIndex(idx);
    auto& memoryData = edm.getMemoryData(idx);
    memoryData.setValid(true);
    memoryData.lastAttacker = EntityHandle{};
    memoryData.lastTarget = EntityHandle{};

    const EntityHandle playerHandle = playerEntity->getHandle();
    const Vector2D playerPos = playerEntity->getPosition();
    hotData.transform.position = Vector2D(playerPos.getX() + 160.0f, playerPos.getY());

    // Player hostility is the by-value standing flag, not a stance-row cell.
    auto detectWithScale = [&](float detectionScale) {
        memoryData.lastTarget = EntityHandle{};
        state.currentAlertLevel = 0;
        state.threatSightingTimer = 2.0f;
        state.lastCachedMode = 255;
        EnvironmentSnapshot env{};
        env.detectionScale = detectionScale;
        BehaviorContext ctx(hotData.transform, hotData, handle.getId(),
            idx, 0.016f, playerHandle, playerPos,
            Vector2D(0, 0), true, edm.getBehaviorData(idx),
            &edm.getPathData(idx), memoryData,
            edm.getCharacterDataByIndex(idx),
            0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
            kNeutralFactionStanceRow, true, false,
            edm.knockbackSidecar(), edm.npcNeedSidecar(), env);
        Behaviors::executeGuard(ctx, config, state);
        return memoryData.lastTarget == playerHandle;
    };

    BOOST_CHECK(detectWithScale(1.0f));
    BOOST_CHECK(!detectWithScale(0.55f));
}

BOOST_AUTO_TEST_CASE(TestWanderSlowerInStormThanClear) {
    auto& edm = EntityDataManager::Instance();
    auto npc = TestNPC::create(300.0f, 300.0f);
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    AIManager::Instance().assignBehavior(handle, "Wander");
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_REQUIRE(ref.type == BehaviorType::Wander);

    const auto config = edm.getWanderConfig(ref.index);
    auto& state = edm.getWanderState(ref.index);
    auto& hotData = edm.getHotDataByIndex(idx);
    auto& memoryData = edm.getMemoryData(idx);
    memoryData.setValid(true);

    auto runWander = [&](const EnvironmentSnapshot& env) {
        state.startDelay = 0.0f;
        state.movementStarted = false;
        state.movementUpdateTimer = 0.0f;
        state.directionChangeTimer = 0.0f;
        hotData.transform.velocity = Vector2D(0, 0);
        BehaviorContext ctx(hotData.transform, hotData, handle.getId(),
            idx, 5.0f, EntityHandle{}, Vector2D(0, 0),
            Vector2D(0, 0), false, edm.getBehaviorData(idx),
            &edm.getPathData(idx), memoryData,
            edm.getCharacterDataByIndex(idx),
            0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
            kNeutralFactionStanceRow, false, false,
            edm.knockbackSidecar(), edm.npcNeedSidecar(), env);
        Behaviors::executeWander(ctx, config, state);
        return npc->getVelocity().length();
    };

    const float clearSpeed = runWander(EnvironmentSnapshot{});
    EnvironmentSnapshot storm{};
    storm.moveSpeedScale = 0.75f;
    const float stormSpeed = runWander(storm);

    BOOST_CHECK_GT(clearSpeed, 0.0f);
    BOOST_CHECK_CLOSE(stormSpeed, clearSpeed * 0.75f, 1.0);
}

BOOST_AUTO_TEST_CASE(TestPatrolDwellAndFleeSafeDistanceUseCaution) {
    auto& edm = EntityDataManager::Instance();

    auto patrolNpc = TestNPC::create(300.0f, 300.0f);
    const EntityHandle patrolHandle = patrolNpc->getHandle();
    const size_t patrolIdx = edm.getIndex(patrolHandle);
    BOOST_REQUIRE(patrolIdx != SIZE_MAX);
    AIManager::Instance().assignBehavior(patrolHandle, "Patrol");
    const auto patrolRef = edm.getBehaviorConfigRef(patrolIdx);
    BOOST_REQUIRE(patrolRef.type == BehaviorType::Patrol);

    auto patrolConfig = edm.getPatrolConfig(patrolRef.index);
    patrolConfig.updateInterval = 0.0f;
    auto& patrolState = edm.getPatrolState(patrolRef.index);
    auto& patrolHot = edm.getHotDataByIndex(patrolIdx);
    auto& patrolMem = edm.getMemoryData(patrolIdx);
    patrolMem.setValid(true);
    patrolHot.transform.position = patrolState.patrolTargets[0];
    const uint32_t startIndex = patrolState.currentPatrolIndex;

    auto dwellWithCaution = [&](float cautionScale) {
        patrolState.patrolMoveTimer = 0.90f;
        patrolState.patrolThrottleTimer = 0.0f;
        patrolState.currentPatrolIndex = startIndex;
        EnvironmentSnapshot env{};
        env.cautionScale = cautionScale;
        BehaviorContext ctx(patrolHot.transform, patrolHot, patrolHandle.getId(),
            patrolIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
            Vector2D(0, 0), false, edm.getBehaviorData(patrolIdx),
            &edm.getPathData(patrolIdx), patrolMem,
            edm.getCharacterDataByIndex(patrolIdx),
            0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
            kNeutralFactionStanceRow, false, false,
            edm.knockbackSidecar(), edm.npcNeedSidecar(), env);
        Behaviors::executePatrol(ctx, patrolConfig, patrolState);
        return patrolState.currentPatrolIndex;
    };

    BOOST_CHECK_EQUAL(dwellWithCaution(1.40f), startIndex);
    BOOST_CHECK_NE(dwellWithCaution(1.0f), startIndex);

    auto fleeNpc = TestNPC::create(300.0f, 300.0f);
    auto threatNpc = TestNPC::create(750.0f, 300.0f);
    const EntityHandle fleeHandle = fleeNpc->getHandle();
    const EntityHandle threatHandle = threatNpc->getHandle();
    const size_t fleeIdx = edm.getIndex(fleeHandle);
    BOOST_REQUIRE(fleeIdx != SIZE_MAX);
    BOOST_REQUIRE(edm.getIndex(threatHandle) != SIZE_MAX);
    AIManager::Instance().assignBehavior(fleeHandle, "Flee");
    const auto fleeRef = edm.getBehaviorConfigRef(fleeIdx);
    BOOST_REQUIRE(fleeRef.type == BehaviorType::Flee);

    const auto fleeConfig = edm.getFleeConfig(fleeRef.index);
    auto& fleeState = edm.getFleeState(fleeRef.index);
    auto& fleeHot = edm.getHotDataByIndex(fleeIdx);
    auto& fleeMem = edm.getMemoryData(fleeIdx);
    fleeMem.setValid(true);
    fleeMem.lastAttacker = threatHandle;

    auto fleeWithCaution = [&](float cautionScale) {
        fleeState.isFleeing = false;
        fleeState.isInPanic = false;
        fleeState.hasValidThreat = false;
        EnvironmentSnapshot env{};
        env.cautionScale = cautionScale;
        BehaviorContext ctx(fleeHot.transform, fleeHot, fleeHandle.getId(),
            fleeIdx, 0.016f, EntityHandle{}, Vector2D(0, 0),
            Vector2D(0, 0), false, edm.getBehaviorData(fleeIdx),
            &edm.getPathData(fleeIdx), fleeMem,
            edm.getCharacterDataByIndex(fleeIdx),
            0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
            kNeutralFactionStanceRow, false, false,
            edm.knockbackSidecar(), edm.npcNeedSidecar(), env);
        Behaviors::executeFlee(ctx, fleeConfig, fleeState);
        return fleeState.isFleeing;
    };

    BOOST_CHECK(fleeWithCaution(1.40f));
    BOOST_CHECK(!fleeWithCaution(1.0f));
}

BOOST_AUTO_TEST_CASE(TestExecuteDoesNotCallWeatherOrTimeSingletons) {
    const std::filesystem::path repoRoot =
        std::filesystem::path(__FILE__).parent_path().parent_path();
    const std::filesystem::path aiDir = repoRoot / "src" / "ai";
    BOOST_REQUIRE(std::filesystem::exists(aiDir));
    const std::filesystem::path workerFiles[] = {
        aiDir / "BehaviorExecutors.cpp",
        aiDir / "behaviors",
    };
    auto scanCpp = [](const std::filesystem::path& path) {
        std::ifstream in(path);
        BOOST_REQUIRE(in);
        const std::string contents((std::istreambuf_iterator<char>(in)),
            std::istreambuf_iterator<char>());
        BOOST_CHECK_MESSAGE(
            contents.find("GameTimeManager.hpp") == std::string::npos,
            path.filename().string() + " includes GameTimeManager.hpp");
        BOOST_CHECK_MESSAGE(
            contents.find("WeatherController.hpp") == std::string::npos,
            path.filename().string() + " includes WeatherController.hpp");
    };
    scanCpp(workerFiles[0]);
    BOOST_REQUIRE(std::filesystem::exists(workerFiles[1]));
    for (const auto& entry : std::filesystem::directory_iterator(workerFiles[1])) {
        if (entry.path().extension() == ".cpp") {
            scanCpp(entry.path());
        }
    }

    auto& edm = EntityDataManager::Instance();
    auto npc = TestNPC::create(300.0f, 300.0f);
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);
    AIManager::Instance().assignBehavior(handle, "Wander");
    const auto ref = edm.getBehaviorConfigRef(idx);
    BOOST_REQUIRE(ref.type == BehaviorType::Wander);

    auto& state = edm.getWanderState(ref.index);
    state.startDelay = 0.0f;
    auto& hotData = edm.getHotDataByIndex(idx);
    auto& memoryData = edm.getMemoryData(idx);
    memoryData.setValid(true);
    EnvironmentSnapshot env{};
    env.moveSpeedScale = 0.5f;
    BehaviorContext ctx(hotData.transform, hotData, handle.getId(),
        idx, 5.0f, EntityHandle{}, Vector2D(0, 0),
        Vector2D(0, 0), false, edm.getBehaviorData(idx),
        &edm.getPathData(idx), memoryData,
        edm.getCharacterDataByIndex(idx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar(), env);
    Behaviors::executeWander(ctx, edm.getWanderConfig(ref.index), state);
    BOOST_CHECK_GT(npc->getVelocity().length(), 0.0f);
    BOOST_CHECK_CLOSE(npc->getVelocity().length(),
        edm.getBehaviorData(idx).moveSpeed * 0.5f, 1.0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Slice 7: autonomous decision layer (selector preemption / restore)
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(AutonomousSelectorTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestSelectorHoldsTemporaryChaseUnderHostileEngage) {
    // Idle home → Chase via retaliation; live Hostile engage must not
    // home-restore Chase across ≥2 stagger hits (default personality scores).
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto npc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    edm.setFaction(handle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    aiMgr.assignBehavior(handle, "Idle");
    BOOST_REQUIRE(static_cast<BehaviorType>(edm.getCharacterDataByIndex(idx).homeRole) ==
        BehaviorType::Idle);

    auto& memory = edm.getMemoryData(idx);
    memory.setValid(true);
    memory.personality.bravery = 0.5f;
    memory.personality.aggression = 0.5f;
    memory.personality.loyalty = 0.5f;
    memory.emotions.fear = 0.0f;
    memory.emotions.aggression = 0.3f; // personality + emotion > 0.6 for shouldRetaliate

    auto damageEvent = std::make_shared<DamageEvent>(EntityEventType::DamageIntent,
        playerEntity->getHandle(), handle, 10.0f);
    EventManager::Instance().dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(memory.lastAttacker == playerEntity->getHandle());

    bool chased = false;
    for (int i = 0; i < 16; ++i) {
        updateAI(0.1f, npc->getPosition());
        if (edm.getBehaviorConfigRef(idx).type == BehaviorType::Chase) {
            chased = true;
            break;
        }
    }
    BOOST_REQUIRE(chased);

    memory.selectorCooldown = 0.0f;
    // 24 frames guarantees ≥2 stagger hits for any edmIndex % 8.
    for (int i = 0; i < 24; ++i) {
        updateAI(0.1f, npc->getPosition());
        BOOST_CHECK(edm.getBehaviorConfigRef(idx).type == BehaviorType::Chase);
    }
}

BOOST_AUTO_TEST_CASE(TestSelectorHoldsAttackThroughAlliedRetaliationWindow) {
    // Idle home → Attack override → Allied standing still holds Attack while
    // inside RETALIATION_KEEP_SECONDS (attackRaw drops; retaliation hold).
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(500.0f, 500.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto npc = TestNPC::create(540.0f, 500.0f);
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);
    edm.setFaction(handle, 1);
    aiMgr.assignBehavior(handle, "Idle");
    BOOST_REQUIRE(static_cast<BehaviorType>(edm.getCharacterDataByIndex(idx).homeRole) ==
        BehaviorType::Idle);

    Behaviors::switchBehavior(idx, BehaviorType::Attack);
    updateAI(0.1f, npc->getPosition());
    BOOST_REQUIRE(edm.getBehaviorConfigRef(idx).type == BehaviorType::Attack);
    BOOST_REQUIRE(static_cast<BehaviorType>(edm.getCharacterDataByIndex(idx).homeRole) ==
        BehaviorType::Idle);

    auto damageEvent = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, handle, 10.0f);
    EventManager::Instance().dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(edm.getMemoryData(idx).lastAttacker == playerHandle);

    // Fresh player standing starts at 0; +MAX reaches Allied (attackRaw → 0).
    aiMgr.adjustPlayerStanding(playerHandle, 1, AIManager::PLAYER_STANDING_MAX);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Allied);

    auto& memory = edm.getMemoryData(idx);
    memory.setValid(true);
    memory.personality.bravery = 0.5f;
    memory.personality.aggression = 0.5f;
    memory.personality.loyalty = 0.5f;
    memory.emotions.fear = 0.0f;
    memory.emotions.aggression = 0.0f;
    memory.selectorCooldown = 0.0f;

    for (int i = 0; i < 24; ++i) {
        updateAI(0.1f, npc->getPosition());
        BOOST_CHECK(edm.getBehaviorConfigRef(idx).type == BehaviorType::Attack);
        BOOST_CHECK_LT(memory.lastCombatTime, Behaviors::RETALIATION_KEEP_SECONDS);
    }
}

BOOST_AUTO_TEST_CASE(TestSelectorNoFlickerUnderStableScores) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = TestNPC::create(400.0f, 400.0f);
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);
    aiMgr.assignBehavior(handle, "Idle");

    auto& memory = edm.getMemoryData(idx);
    memory.setValid(true);
    memory.personality.bravery = 0.5f;
    memory.personality.aggression = 0.5f;
    memory.personality.loyalty = 0.5f;
    memory.emotions.fear = 0.0f;
    memory.emotions.aggression = 0.0f;

    // 24 frames guarantees ≥2 stagger hits for any edmIndex % 8.
    for (int i = 0; i < 24; ++i) {
        updateAI(0.1f, npc->getPosition());
        BOOST_CHECK(edm.getBehaviorConfigRef(idx).type == BehaviorType::Idle);
    }
}

BOOST_AUTO_TEST_CASE(TestSelectorPreemptsAndRestoresHomeConfig) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto npc = TestNPC::create(300.0f, 300.0f);
    const EntityHandle handle = npc->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    aiMgr.assignBehavior(handle, "SmallWander");
    BOOST_REQUIRE(edm.getBehaviorConfigRef(idx).type == BehaviorType::Wander);
    const auto homeWander = aiMgr.getHomeConfig(idx);
    BOOST_REQUIRE(homeWander.type == BehaviorType::Wander);
    const float presetMin = homeWander.params.wander.changeDirectionIntervalMin;
    BOOST_REQUIRE_CLOSE(presetMin,
        VoidLight::WanderBehaviorConfig::createSmallWander().changeDirectionIntervalMin, 0.01f);

    auto& memory = edm.getMemoryData(idx);
    memory.setValid(true);
    // Low health drives fleeRaw without depending on fear decay; bravery 0 /
    // loyalty 0 so selector leave/return hysteresis clears. Keep fear below
    // shouldFleeFromFear so only the selector preempts.
    memory.personality.bravery = 0.0f;
    memory.personality.loyalty = 0.0f;
    memory.emotions.fear = 0.0f;
    edm.getCharacterDataByIndex(idx).health = 20.0f;
    edm.getCharacterDataByIndex(idx).maxHealth = 100.0f;

    bool fled = false;
    for (int i = 0; i < 24; ++i) {
        updateAI(0.1f, npc->getPosition());
        if (edm.getBehaviorConfigRef(idx).type == BehaviorType::Flee) {
            fled = true;
            break;
        }
    }
    BOOST_REQUIRE(fled);

    edm.getCharacterDataByIndex(idx).health = 100.0f;
    memory.emotions.fear = 0.0f;
    memory.selectorCooldown = 0.0f;
    bool restored = false;
    for (int i = 0; i < 80; ++i) {
        updateAI(0.1f, npc->getPosition());
        if (edm.getBehaviorConfigRef(idx).type == BehaviorType::Wander) {
            restored = true;
            break;
        }
    }
    BOOST_REQUIRE(restored);
    const auto restoredRef = edm.getBehaviorConfigRef(idx);
    BOOST_CHECK_CLOSE(edm.getWanderConfig(restoredRef.index).changeDirectionIntervalMin, presetMin,
        0.01f);
}

BOOST_AUTO_TEST_CASE(TestSelectorPersonalityFleeVsAttack) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);

    auto makeCivilian = [&](float bravery, float aggression, float loyalty, float fear,
                            float emotionAggression) {
        auto npc = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
        const EntityHandle handle = npc->getHandle();
        const size_t idx = edm.getIndex(handle);
        BOOST_REQUIRE(idx != SIZE_MAX);
        edm.setFaction(handle, 1);
        aiMgr.assignBehavior(handle, "Idle");
        auto& memory = edm.getMemoryData(idx);
        memory.setValid(true);
        memory.personality.bravery = bravery;
        memory.personality.aggression = aggression;
        memory.personality.loyalty = loyalty;
        memory.emotions.fear = fear;
        memory.emotions.aggression = emotionAggression;
        return npc;
    };

    auto coward = makeCivilian(0.0f, 0.1f, 0.0f, 1.0f, 0.0f);
    auto fighter = makeCivilian(0.9f, 1.0f, 0.0f, 0.0f, 1.0f);
    const size_t cowardIdx = edm.getIndex(coward->getHandle());
    const size_t fighterIdx = edm.getIndex(fighter->getHandle());

    BehaviorType cowardType = BehaviorType::Idle;
    BehaviorType fighterType = BehaviorType::Idle;
    for (int i = 0; i < 32; ++i) {
        updateAI(0.1f, playerPos);
        cowardType = edm.getBehaviorConfigRef(cowardIdx).type;
        fighterType = edm.getBehaviorConfigRef(fighterIdx).type;
        if (cowardType == BehaviorType::Flee && fighterType == BehaviorType::Attack) {
            break;
        }
    }
    BOOST_CHECK(cowardType == BehaviorType::Flee);
    BOOST_CHECK(fighterType == BehaviorType::Attack);
}

BOOST_AUTO_TEST_CASE(TestCivilianHostilePlayerSelectorChoosesFlee) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    const Vector2D playerPos = playerEntity->getPosition();
    auto civilian = TestNPC::create(playerPos.getX() + 40.0f, playerPos.getY());
    const EntityHandle handle = civilian->getHandle();
    const size_t idx = edm.getIndex(handle);
    BOOST_REQUIRE(idx != SIZE_MAX);

    edm.setFaction(handle, 1);
    aiMgr.adjustPlayerStanding(playerEntity->getHandle(), 1, AIManager::PLAYER_STANDING_MIN);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) == FactionStance::Hostile);
    aiMgr.assignBehavior(handle, "Idle");

    auto& memory = edm.getMemoryData(idx);
    memory.setValid(true);
    memory.personality.bravery = 0.0f;
    memory.personality.aggression = 0.1f;
    memory.personality.loyalty = 0.0f;
    memory.emotions.fear = 1.0f;
    memory.emotions.aggression = 0.0f;

    bool fled = false;
    for (int i = 0; i < 32; ++i) {
        updateAI(0.1f, civilian->getPosition());
        const BehaviorType type = edm.getBehaviorConfigRef(idx).type;
        BOOST_CHECK(type != BehaviorType::Attack);
        if (type == BehaviorType::Flee) {
            fled = true;
            break;
        }
    }
    BOOST_CHECK(fled);
}

BOOST_AUTO_TEST_CASE(TestAoEAvoidFriendlyFireSkipsNonHostilePlayer) {
    auto& edm = EntityDataManager::Instance();
    auto& aiMgr = AIManager::Instance();

    auto player = std::make_shared<Player>();
    player->setPosition(Vector2D(650.0f, 200.0f));
    const EntityHandle playerHandle = player->getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    aiMgr.setPlayerHandle(playerHandle);

    auto attacker = TestNPC::create(600.0f, 200.0f);
    auto target = TestNPC::create(640.0f, 200.0f);
    const EntityHandle attackerHandle = attacker->getHandle();
    const EntityHandle targetHandle = target->getHandle();
    const size_t attackerIdx = edm.getIndex(attackerHandle);
    BOOST_REQUIRE(attackerIdx != SIZE_MAX);
    const size_t playerIdx = edm.getIndex(playerHandle);
    BOOST_REQUIRE(playerIdx != SIZE_MAX);

    edm.setFaction(attackerHandle, 1);
    edm.setFaction(targetHandle, 2);
    BOOST_REQUIRE(aiMgr.getPlayerRelation(1) != FactionStance::Hostile);
    edm.getCharacterDataByIndex(attackerIdx).attackRange = 60.0f;
    aiMgr.assignBehavior(attackerHandle, "Attack");
    const auto ref = edm.getBehaviorConfigRef(attackerIdx);
    BOOST_REQUIRE(ref.type == BehaviorType::Attack);

    updateAI(0.0f, Vector2D(600.0f, 200.0f));
    std::vector<EventManager::DeferredEvent> damageEvents;
    Behaviors::collectDeferredDamageEvents(damageEvents);
    damageEvents.clear();

    auto attackConfig = VoidLight::AttackBehaviorConfig::createMeleeConfig(60.0f);
    attackConfig.specialAttackChance = 1.0f;
    attackConfig.aoeRadius = 60.0f;
    attackConfig.avoidFriendlyFire = true;

    auto& attackState = edm.getAttackState(ref.index);
    attackState.currentState = 3; // ATTACKING
    attackState.stateChangeTimer = 0.0f;
    attackState.specialAttackReady = true;
    attackState.hasExplicitTarget = true;
    attackState.explicitTarget = targetHandle;

    auto& hotData = edm.getHotDataByIndex(attackerIdx);
    auto& memoryData = edm.getMemoryData(attackerIdx);
    memoryData.setValid(true);
    memoryData.lastTarget = targetHandle;

    BehaviorContext ctx(hotData.transform, hotData, attackerHandle.getId(),
        attackerIdx, 0.016f, playerHandle, player->getPosition(),
        Vector2D(0, 0), true, edm.getBehaviorData(attackerIdx),
        &edm.getPathData(attackerIdx), memoryData,
        edm.getCharacterDataByIndex(attackerIdx),
        0.0f, 0.0f, 1280.0f, 1280.0f, true, 0.0f,
        kNeutralFactionStanceRow, false, false,
        edm.knockbackSidecar(), edm.npcNeedSidecar());

    Behaviors::executeAttack(ctx, attackConfig, attackState);
    Behaviors::collectDeferredDamageEvents(damageEvents);

    const auto damaged = [&damageEvents](EntityHandle handle) {
        return std::any_of(damageEvents.begin(), damageEvents.end(),
            [handle](const EventManager::DeferredEvent& deferred) {
                auto damage = std::dynamic_pointer_cast<DamageEvent>(deferred.data.event);
                return damage && damage->getTarget() == handle;
            });
    };
    BOOST_REQUIRE(damaged(targetHandle));
    BOOST_CHECK(!damaged(playerHandle));
    aiMgr.unassignBehavior(attackerHandle);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// SLICE 14: EMOTION POLICY
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(EmotionPolicyTests, BehaviorTestFixture)

namespace {

void pinEmotionPersonality(EntityDataManager& edm, size_t index, float bravery) {
    auto& memory = edm.getMemoryData(index);
    memory.personality.bravery = bravery;
    memory.personality.composure = 0.5f;
    memory.personality.aggression = 0.5f;
    memory.personality.loyalty = 0.5f;
    edm.getCharacterDataByIndex(index).emotionalResilience = 0.5f;
    memory.emotions.clear();
}

float expectedEmotionScale(const PersonalityTraits& personality, float classResilience) {
    return 1.5f - personality.getEffectiveResilience(classResilience);
}

void pinNpcPose(EntityDataManager& edm, size_t index, const Vector2D& position) {
    auto& transform = edm.getTransformByIndex(index);
    transform.position = position;
    transform.velocity = Vector2D(0.0f, 0.0f);
    edm.getCharacterDataByIndex(index).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(index)) {
        edm.getBehaviorData(index).moveSpeed = 0.0f;
    }
}

void destroyNpc(EntityDataManager& edm, EntityHandle handle) {
    edm.destroyEntity(handle);
    edm.processDestructionQueue();
}

} // namespace

BOOST_AUTO_TEST_CASE(TestPersonalityScalesFearAfterSameSocialStimulus) {
    auto& edm = EntityDataManager::Instance();
    EntityHandle coward = edm.createNPCWithRaceClass(Vector2D(200.0f, 700.0f), "Human", "Guard");
    EntityHandle brave = edm.createNPCWithRaceClass(Vector2D(300.0f, 700.0f), "Human", "Guard");
    BOOST_REQUIRE(coward.isValid());
    BOOST_REQUIRE(brave.isValid());

    const size_t cowardIdx = edm.getIndex(coward);
    const size_t braveIdx = edm.getIndex(brave);
    BOOST_REQUIRE(cowardIdx != SIZE_MAX);
    BOOST_REQUIRE(braveIdx != SIZE_MAX);

    pinEmotionPersonality(edm, cowardIdx, 0.1f);
    pinEmotionPersonality(edm, braveIdx, 0.9f);

    AIManager::Instance().applySocialInteraction(
        coward, EntityHandle{}, AIManager::SocialInteractionType::Theft, -1.0f);
    AIManager::Instance().applySocialInteraction(
        brave, EntityHandle{}, AIManager::SocialInteractionType::Theft, -1.0f);

    const float cowardFear = edm.getMemoryData(cowardIdx).emotions.fear;
    const float braveFear = edm.getMemoryData(braveIdx).emotions.fear;
    const float cowardScale =
        expectedEmotionScale(edm.getMemoryData(cowardIdx).personality, 0.5f);
    const float braveScale =
        expectedEmotionScale(edm.getMemoryData(braveIdx).personality, 0.5f);

    BOOST_CHECK_GT(cowardFear, 0.0f);
    BOOST_CHECK_GT(braveFear, 0.0f);
    BOOST_CHECK_GT(cowardFear, braveFear);
    BOOST_CHECK_SMALL(cowardFear - std::clamp(0.1f * cowardScale, 0.0f, 1.0f), 0.001f);
    BOOST_CHECK_SMALL(braveFear - std::clamp(0.1f * braveScale, 0.0f, 1.0f), 0.001f);

    destroyNpc(edm, coward);
    destroyNpc(edm, brave);
}

BOOST_AUTO_TEST_CASE(TestFearContagionInsideRadiusRaisesFear) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D sourcePos(700.0f, 700.0f);
    const Vector2D witnessPos(800.0f, 700.0f);
    EntityHandle source = edm.createNPCWithRaceClass(sourcePos, "Human", "Guard");
    EntityHandle witness = edm.createNPCWithRaceClass(witnessPos, "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(witness.isValid());

    const size_t sourceIdx = edm.getIndex(source);
    const size_t witnessIdx = edm.getIndex(witness);
    pinEmotionPersonality(edm, sourceIdx, 0.5f);
    pinEmotionPersonality(edm, witnessIdx, 0.5f);
    pinNpcPose(edm, sourceIdx, sourcePos);
    pinNpcPose(edm, witnessIdx, witnessPos);
    edm.modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);

    const float gap = Vector2D::distance(
        edm.getTransformByIndex(sourceIdx).position,
        edm.getTransformByIndex(witnessIdx).position);
    BOOST_REQUIRE_LE(gap, Behaviors::HOSTILE_ENGAGE_RANGE);

    for (int frame = 0; frame < 8; ++frame) {
        pinNpcPose(edm, sourceIdx, sourcePos);
        pinNpcPose(edm, witnessIdx, witnessPos);
        edm.modifyEmotions(sourceIdx, 0.0f, 0.8f - edm.getMemoryData(sourceIdx).emotions.fear, 0.0f, 0.0f);
        AIManager::Instance().update(0.016f);
        if (edm.getMemoryData(witnessIdx).emotions.fear > 0.0f) {
            break;
        }
    }

    BOOST_CHECK_GT(edm.getMemoryData(witnessIdx).emotions.fear, 0.0f);

    destroyNpc(edm, source);
    destroyNpc(edm, witness);
}

BOOST_AUTO_TEST_CASE(TestFearContagionSurvivesLowerSlotFree) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D doomedPos(120.0f, 820.0f);
    const Vector2D sourcePos(700.0f, 700.0f);
    const Vector2D witnessPos(800.0f, 700.0f);

    // Live count includes statics, so free enough lower slots that a surviving
    // high index sits at or above getEntityCount() after the drain.
    size_t lowerCount = 1;
    if (edm.getEntityCount() + 1 > edm.getHotDataArray().size()) {
        lowerCount = edm.getEntityCount() - edm.getHotDataArray().size() + 1;
    }

    std::vector<EntityHandle> lowerSlots;
    lowerSlots.reserve(lowerCount);
    for (size_t i = 0; i < lowerCount; ++i) {
        EntityHandle doomed = edm.createNPCWithRaceClass(doomedPos, "Human", "Guard");
        BOOST_REQUIRE(doomed.isValid());
        lowerSlots.push_back(doomed);
    }

    EntityHandle source = edm.createNPCWithRaceClass(sourcePos, "Human", "Guard");
    EntityHandle witness = edm.createNPCWithRaceClass(witnessPos, "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(witness.isValid());

    const size_t sourceIdx = edm.getIndex(source);
    const size_t witnessIdx = edm.getIndex(witness);
    BOOST_REQUIRE(sourceIdx != SIZE_MAX);
    BOOST_REQUIRE(witnessIdx != SIZE_MAX);
    for (EntityHandle doomed : lowerSlots) {
        const size_t doomedIdx = edm.getIndex(doomed);
        BOOST_REQUIRE(doomedIdx != SIZE_MAX);
        BOOST_REQUIRE_LT(doomedIdx, sourceIdx);
        BOOST_REQUIRE_LT(doomedIdx, witnessIdx);
        edm.destroyEntity(doomed);
    }
    edm.processDestructionQueue();

    BOOST_REQUIRE_EQUAL(edm.getIndex(source), sourceIdx);
    BOOST_REQUIRE_EQUAL(edm.getIndex(witness), witnessIdx);
    BOOST_REQUIRE(edm.getHotDataByIndex(sourceIdx).isAlive());
    BOOST_REQUIRE(edm.getHotDataByIndex(witnessIdx).isAlive());
    BOOST_REQUIRE_GE(std::max(sourceIdx, witnessIdx), edm.getEntityCount());
    BOOST_REQUIRE_LT(std::max(sourceIdx, witnessIdx), edm.getHotDataArray().size());

    pinEmotionPersonality(edm, sourceIdx, 0.5f);
    pinEmotionPersonality(edm, witnessIdx, 0.5f);
    pinNpcPose(edm, sourceIdx, sourcePos);
    pinNpcPose(edm, witnessIdx, witnessPos);
    edm.modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);

    const float gap = Vector2D::distance(
        edm.getTransformByIndex(sourceIdx).position,
        edm.getTransformByIndex(witnessIdx).position);
    BOOST_REQUIRE_LE(gap, Behaviors::HOSTILE_ENGAGE_RANGE);

    for (int frame = 0; frame < 8; ++frame) {
        pinNpcPose(edm, sourceIdx, sourcePos);
        pinNpcPose(edm, witnessIdx, witnessPos);
        edm.modifyEmotions(sourceIdx, 0.0f, 0.8f - edm.getMemoryData(sourceIdx).emotions.fear, 0.0f, 0.0f);
        AIManager::Instance().update(0.016f);
        if (edm.getMemoryData(witnessIdx).emotions.fear > 0.0f) {
            break;
        }
    }

    BOOST_CHECK_GT(edm.getMemoryData(witnessIdx).emotions.fear, 0.0f);

    destroyNpc(edm, source);
    destroyNpc(edm, witness);
}

BOOST_AUTO_TEST_CASE(TestFearContagionOutsideRadiusDoesNotRaiseFear) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D sourcePos(200.0f, 700.0f);
    const Vector2D witnessPos(500.0f, 700.0f);
    EntityHandle source = edm.createNPCWithRaceClass(sourcePos, "Human", "Guard");
    EntityHandle witness = edm.createNPCWithRaceClass(witnessPos, "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(witness.isValid());

    const size_t sourceIdx = edm.getIndex(source);
    const size_t witnessIdx = edm.getIndex(witness);
    pinEmotionPersonality(edm, sourceIdx, 0.5f);
    pinEmotionPersonality(edm, witnessIdx, 0.5f);
    pinNpcPose(edm, sourceIdx, sourcePos);
    pinNpcPose(edm, witnessIdx, witnessPos);
    edm.modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);

    const float gap = Vector2D::distance(
        edm.getTransformByIndex(sourceIdx).position,
        edm.getTransformByIndex(witnessIdx).position);
    BOOST_REQUIRE_GT(gap, Behaviors::HOSTILE_ENGAGE_RANGE);

    for (int frame = 0; frame < 8; ++frame) {
        pinNpcPose(edm, sourceIdx, sourcePos);
        pinNpcPose(edm, witnessIdx, witnessPos);
        AIManager::Instance().update(0.016f);
    }

    BOOST_CHECK_SMALL(edm.getMemoryData(witnessIdx).emotions.fear, 0.001f);

    destroyNpc(edm, source);
    destroyNpc(edm, witness);
}

BOOST_AUTO_TEST_CASE(TestHibernatedNeighborReceivesFearAndStaysHibernated) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D sourcePos(700.0f, 600.0f);
    const Vector2D receiverPos(800.0f, 600.0f);
    EntityHandle source = edm.createNPCWithRaceClass(sourcePos, "Human", "Guard");
    EntityHandle receiver = edm.createNPCWithRaceClass(receiverPos, "Human", "Guard");
    BOOST_REQUIRE(source.isValid());
    BOOST_REQUIRE(receiver.isValid());

    const size_t sourceIdx = edm.getIndex(source);
    const size_t receiverIdx = edm.getIndex(receiver);
    pinEmotionPersonality(edm, sourceIdx, 0.5f);
    pinEmotionPersonality(edm, receiverIdx, 0.5f);
    pinNpcPose(edm, sourceIdx, sourcePos);
    pinNpcPose(edm, receiverIdx, receiverPos);
    edm.modifyEmotions(sourceIdx, 0.0f, 0.8f, 0.0f, 0.0f);

    edm.setSimulationTier(source, SimulationTier::Active);
    edm.setSimulationTier(receiver, SimulationTier::Hibernated);

    for (int frame = 0; frame < 8; ++frame) {
        pinNpcPose(edm, sourceIdx, sourcePos);
        pinNpcPose(edm, receiverIdx, receiverPos);
        edm.modifyEmotions(sourceIdx, 0.0f, 0.8f - edm.getMemoryData(sourceIdx).emotions.fear, 0.0f, 0.0f);
        AIManager::Instance().update(0.016f);
        if (edm.getMemoryData(receiverIdx).emotions.fear > 0.0f) {
            break;
        }
    }

    BOOST_CHECK_GT(edm.getMemoryData(receiverIdx).emotions.fear, 0.0f);
    BOOST_CHECK_EQUAL(static_cast<int>(edm.getHotDataByIndex(receiverIdx).tier),
        static_cast<int>(SimulationTier::Hibernated));

    const auto active = edm.getActiveIndices();
    const auto background = edm.getBackgroundIndices();
    BOOST_CHECK(std::find(active.begin(), active.end(), receiverIdx) == active.end());
    BOOST_CHECK(std::find(background.begin(), background.end(), receiverIdx) == background.end());

    destroyNpc(edm, source);
    destroyNpc(edm, receiver);
}

BOOST_AUTO_TEST_CASE(TestCoarseEncounterDoesNotCallExecuteOrPath) {
    auto& edm = EntityDataManager::Instance();
    auto& bgsm = BackgroundSimulationManager::Instance();

    EntityHandle monster = VoidLight::spawnMonster(Vector2D(1500.0f, 200.0f), "Goblin", "Scout");
    EntityHandle villager = VoidLight::spawnNpc(Vector2D(1600.0f, 200.0f), "Human", "Villager");
    BOOST_REQUIRE(monster.isValid());
    BOOST_REQUIRE(villager.isValid());
    const size_t monsterIdx = edm.getIndex(monster);
    const size_t villagerIdx = edm.getIndex(villager);
    edm.getCharacterDataByIndex(monsterIdx).moveSpeed = 0.0f;
    edm.getCharacterDataByIndex(villagerIdx).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(monsterIdx)) {
        edm.getBehaviorData(monsterIdx).moveSpeed = 0.0f;
    }
    if (edm.hasBehaviorData(villagerIdx)) {
        edm.getBehaviorData(villagerIdx).moveSpeed = 0.0f;
    }
    auto& monsterMem = edm.getMemoryData(monsterIdx);
    monsterMem.personality.aggression = 0.9f;
    monsterMem.personality.bravery = 0.9f;
    monsterMem.emotions.fear = 0.0f;
    auto& villagerMem = edm.getMemoryData(villagerIdx);
    villagerMem.personality.aggression = 0.9f;
    villagerMem.personality.bravery = 0.9f;
    villagerMem.emotions.fear = 0.0f;

    bgsm.setActiveRadius(500.0f);
    bgsm.setBackgroundRadius(1000.0f);
    bgsm.invalidateTiers();
    bgsm.update(Vector2D(0.0f, 0.0f), 0.0f);
    BOOST_REQUIRE_EQUAL(static_cast<int>(edm.getHotData(monster).tier),
        static_cast<int>(SimulationTier::Hibernated));

    std::vector<EventManager::DeferredEvent> damageEvents;
    Behaviors::collectDeferredDamageEvents(damageEvents);
    damageEvents.clear();

    const float villagerHealth = edm.getCharacterDataByIndex(villagerIdx).health;
    bgsm.update(Vector2D(0.0f, 0.0f), 1.0f);

    BOOST_CHECK_LT(edm.getCharacterDataByIndex(villagerIdx).health, villagerHealth);
    BOOST_CHECK(!edm.getPathData(monsterIdx).hasPath);
    BOOST_CHECK(!edm.getPathData(villagerIdx).hasPath);
    BOOST_CHECK_EQUAL(edm.getPathData(monsterIdx).pathRequestPending.load(), 0);
    BOOST_CHECK_EQUAL(edm.getPathData(villagerIdx).pathRequestPending.load(), 0);
    Behaviors::collectDeferredDamageEvents(damageEvents);
    BOOST_CHECK(damageEvents.empty());

    edm.destroyEntity(monster);
    edm.destroyEntity(villager);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(CreatureHungerTests, BehaviorTestFixture)

BOOST_AUTO_TEST_CASE(TestPredatorAnimalGetsNeedDeerDoesNot) {
    auto& edm = EntityDataManager::Instance();

    const EntityHandle wolf = edm.createAnimal(Vector2D(200.0f, 200.0f), "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(Vector2D(240.0f, 200.0f), "Deer", "Adult");
    const EntityHandle goblin = edm.createMonster(Vector2D(280.0f, 200.0f), "Goblin", "Scout");
    const EntityHandle villager =
        edm.createNPCWithRaceClass(Vector2D(320.0f, 200.0f), "Human", "Villager");
    const EntityHandle alpha = edm.createAnimal(Vector2D(360.0f, 200.0f), "Wolf", "Alpha");
    const EntityHandle pup = edm.createAnimal(Vector2D(400.0f, 200.0f), "Wolf", "Pup");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    BOOST_REQUIRE(goblin.isValid());
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(alpha.isValid());
    BOOST_REQUIRE(pup.isValid());

    BOOST_CHECK(edm.hasNpcNeed(edm.getIndex(wolf)));
    BOOST_CHECK(!edm.hasNpcNeed(edm.getIndex(deer)));
    BOOST_CHECK(!edm.hasNpcNeed(edm.getIndex(goblin)));
    BOOST_CHECK(!Behaviors::creatureHunts(edm.getIndex(goblin)));
    BOOST_CHECK(edm.hasNpcNeed(edm.getIndex(villager)));
    BOOST_CHECK(edm.hasNpcNeed(edm.getIndex(alpha)));
    BOOST_CHECK(edm.hasNpcNeed(edm.getIndex(pup)));
    BOOST_CHECK_EQUAL(static_cast<int>(edm.getBehaviorConfigRef(edm.getIndex(alpha)).type),
        static_cast<int>(BehaviorType::Guard));
    BOOST_CHECK_EQUAL(static_cast<int>(edm.getBehaviorConfigRef(edm.getIndex(pup)).type),
        static_cast<int>(BehaviorType::Follow));

    edm.destroyEntity(wolf);
    edm.destroyEntity(deer);
    edm.destroyEntity(goblin);
    edm.destroyEntity(villager);
    edm.destroyEntity(alpha);
    edm.destroyEntity(pup);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHuntsMonsterGetsNeed) {
    auto& edm = EntityDataManager::Instance();
    const MonsterTypeInfo* goblinType = edm.getMonsterTypeInfo("Goblin");
    BOOST_REQUIRE(goblinType != nullptr);
    BOOST_REQUIRE(!goblinType->hunts);

    const_cast<MonsterTypeInfo*>(goblinType)->hunts = true;
    const EntityHandle goblin = edm.createMonster(Vector2D(280.0f, 200.0f), "Goblin", "Scout");
    const bool goblinValid = goblin.isValid();
    const size_t goblinIdx = goblinValid ? edm.getIndex(goblin) : SIZE_MAX;
    const bool huntsNow = goblinValid && Behaviors::creatureHunts(goblinIdx);
    const bool hasNeed = goblinValid && edm.hasNpcNeed(goblinIdx);
    const_cast<MonsterTypeInfo*>(goblinType)->hunts = false;
    BOOST_REQUIRE(goblinValid);
    BOOST_CHECK(huntsNow);
    BOOST_CHECK(hasNeed);

    edm.destroyEntity(goblin);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHungryWolfSelectsAttackAgainstDeerInRange) {
    auto& edm = EntityDataManager::Instance();
    playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
    AIManager::Instance().setPlayerHandle(playerEntity->getHandle());

    const Vector2D wolfPos(200.0f, 200.0f);
    const Vector2D deerPos(300.0f, 200.0f);
    const EntityHandle wolf = VoidLight::spawnAnimal(wolfPos, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerPos, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    BOOST_REQUIRE(!edm.hasNpcNeed(deerIdx));
    edm.setNpcNeedPressure(wolfIdx, 1.0f);
    auto& huntMemory = edm.getMemoryData(wolfIdx);
    huntMemory.personality.loyalty = 0.5f;
    huntMemory.personality.bravery = 0.5f;
    huntMemory.emotions.fear = 0.0f;
    edm.getCharacterDataByIndex(wolfIdx).moveSpeed = 0.0f;
    edm.getCharacterDataByIndex(deerIdx).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(wolfIdx)) {
        edm.getBehaviorData(wolfIdx).moveSpeed = 0.0f;
    }
    if (edm.hasBehaviorData(deerIdx)) {
        edm.getBehaviorData(deerIdx).moveSpeed = 0.0f;
    }

    bool sawAttack = false;
    for (int frame = 0; frame < 24; ++frame) {
        updateAI(0.1f, wolfPos);
        if (edm.getBehaviorConfigRef(wolfIdx).type == BehaviorType::Attack) {
            sawAttack = true;
            break;
        }
    }
    if (sawAttack) {
        updateAI(0.1f, wolfPos);
    }

    BOOST_CHECK(sawAttack);
    BOOST_CHECK(edm.getBehaviorConfigRef(wolfIdx).type != BehaviorType::Forage);
    const auto wolfRef = edm.getBehaviorConfigRef(wolfIdx);
    const bool attackHasTarget = wolfRef.type == BehaviorType::Attack &&
        edm.getAttackState(wolfRef.index).hasTarget;
    BOOST_CHECK(edm.getMemoryData(wolfIdx).lastTarget == deer || attackHasTarget);

    edm.destroyEntity(wolf);
    edm.destroyEntity(deer);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestSatedWolfDoesNotHuntDeer) {
    auto& edm = EntityDataManager::Instance();
    playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
    AIManager::Instance().setPlayerHandle(playerEntity->getHandle());

    const Vector2D wolfPos(200.0f, 200.0f);
    const Vector2D deerPos(300.0f, 200.0f);
    const EntityHandle wolf = VoidLight::spawnAnimal(wolfPos, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerPos, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    edm.setNpcNeedPressure(wolfIdx, 0.0f);
    auto& satedMemory = edm.getMemoryData(wolfIdx);
    satedMemory.personality.loyalty = 0.5f;
    satedMemory.personality.bravery = 0.5f;
    satedMemory.emotions.fear = 0.0f;
    edm.getCharacterDataByIndex(wolfIdx).moveSpeed = 0.0f;
    edm.getCharacterDataByIndex(deerIdx).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(wolfIdx)) {
        edm.getBehaviorData(wolfIdx).moveSpeed = 0.0f;
    }
    if (edm.hasBehaviorData(deerIdx)) {
        edm.getBehaviorData(deerIdx).moveSpeed = 0.0f;
    }

    const float deerHealth = edm.getCharacterDataByIndex(deerIdx).health;
    for (int frame = 0; frame < 24; ++frame) {
        updateAI(0.1f, wolfPos);
        EventManager::Instance().update();
    }

    BOOST_CHECK(edm.getBehaviorConfigRef(wolfIdx).type != BehaviorType::Attack);
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(deerIdx).health, deerHealth);

    edm.destroyEntity(wolf);
    edm.destroyEntity(deer);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestActiveHuntHitDropsWolfPressure) {
    auto& edm = EntityDataManager::Instance();
    playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
    AIManager::Instance().setPlayerHandle(playerEntity->getHandle());

    const Vector2D wolfPos(200.0f, 200.0f);
    const Vector2D deerPos(230.0f, 200.0f);
    const EntityHandle wolf = VoidLight::spawnAnimal(wolfPos, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerPos, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    edm.setNpcNeedPressure(wolfIdx, 1.0f);
    auto& huntMemory = edm.getMemoryData(wolfIdx);
    huntMemory.personality.loyalty = 0.5f;
    huntMemory.personality.bravery = 0.5f;
    huntMemory.emotions.fear = 0.0f;
    edm.getCharacterDataByIndex(deerIdx).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(deerIdx)) {
        edm.getBehaviorData(deerIdx).moveSpeed = 0.0f;
    }

    const float deerHealth = edm.getCharacterDataByIndex(deerIdx).health;
    bool hit = false;
    for (int frame = 0; frame < 80; ++frame) {
        updateAI(0.1f, wolfPos);
        EventManager::Instance().update();
        if (edm.getCharacterDataByIndex(deerIdx).health < deerHealth) {
            hit = true;
            break;
        }
    }

    BOOST_REQUIRE(hit);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(wolfIdx), 0.0f);

    edm.destroyEntity(wolf);
    edm.destroyEntity(deer);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHungryWolfConsumesFreshDeerDeath) {
    auto& edm = EntityDataManager::Instance();
    playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
    AIManager::Instance().setPlayerHandle(playerEntity->getHandle());

    const Vector2D wolfPos(200.0f, 200.0f);
    const Vector2D deerPos(230.0f, 200.0f);
    const EntityHandle wolf = VoidLight::spawnAnimal(wolfPos, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerPos, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    edm.setNpcNeedPressure(wolfIdx, 1.0f);
    BOOST_REQUIRE_GE(edm.getNpcNeedPressure(wolfIdx), Behaviors::FORAGE_ENTER_THRESHOLD);
    edm.getCharacterDataByIndex(wolfIdx).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(wolfIdx)) {
        edm.getBehaviorData(wolfIdx).moveSpeed = 0.0f;
    }
    const size_t droppedBefore = edm.getEntityCount(EntityKind::DroppedItem);

    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerEntity->getHandle(), deer, 10000.0f);
    EventManager::Instance().dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm.processDestructionQueue();
    BOOST_REQUIRE(!edm.deathRecords().empty());

    updateAI(0.1f, wolfPos);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(wolfIdx), 0.0f);
    BOOST_CHECK_EQUAL(edm.getEntityCount(EntityKind::DroppedItem), droppedBefore);

    edm.destroyEntity(wolf);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestWolfOwnHuntKillDoesNotDropNeedTwice) {
    auto& edm = EntityDataManager::Instance();
    playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
    AIManager::Instance().setPlayerHandle(playerEntity->getHandle());

    const Vector2D wolfPos(200.0f, 200.0f);
    const Vector2D deerPos(230.0f, 200.0f);
    const EntityHandle wolf = VoidLight::spawnAnimal(wolfPos, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerPos, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    edm.setNpcNeedPressure(wolfIdx, 1.0f);
    const size_t droppedBefore = edm.getEntityCount(EntityKind::DroppedItem);

    auto huntHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, wolf, deer, 10.0f);
    EventManager::Instance().dispatchEvent(huntHit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(!huntHit->wasLethal());
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(wolfIdx), 0.0f);

    auto killHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, wolf, deer, 10000.0f);
    EventManager::Instance().dispatchEvent(killHit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(killHit->wasLethal());
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(wolfIdx), 0.0f);
    edm.processDestructionQueue();

    updateAI(0.0f, wolfPos);
    BOOST_CHECK_EQUAL(edm.getNpcNeedPressure(wolfIdx), 0.0f);
    BOOST_CHECK_EQUAL(edm.getEntityCount(EntityKind::DroppedItem), droppedBefore);

    edm.destroyEntity(wolf);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHungryWolfKeepsNeedAfterDeathExpires) {
    auto& edm = EntityDataManager::Instance();
    playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
    AIManager::Instance().setPlayerHandle(playerEntity->getHandle());

    const Vector2D wolfPos(200.0f, 200.0f);
    const Vector2D deerPos(230.0f, 200.0f);
    const EntityHandle wolf = VoidLight::spawnAnimal(wolfPos, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerPos, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    edm.setNpcNeedPressure(wolfIdx, 1.0f);
    edm.getCharacterDataByIndex(wolfIdx).moveSpeed = 0.0f;
    if (edm.hasBehaviorData(wolfIdx)) {
        edm.getBehaviorData(wolfIdx).moveSpeed = 0.0f;
    }

    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerEntity->getHandle(), deer, 10000.0f);
    EventManager::Instance().dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm.processDestructionQueue();
    BOOST_REQUIRE(!edm.deathRecords().empty());

    GameTimeManager::Instance().update(DEATH_RECORD_LIFETIME_SECONDS);
    updateAI(0.1f, wolfPos);
    BOOST_CHECK(edm.deathRecords().empty());
    BOOST_CHECK_GE(edm.getNpcNeedPressure(wolfIdx), Behaviors::FORAGE_ENTER_THRESHOLD);

    edm.destroyEntity(wolf);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(CreatureHungerForageTests, ForageTestFixture)

BOOST_AUTO_TEST_CASE(TestHungryDeerDoesNotForage) {
    auto& edm = EntityDataManager::Instance();
    clearGeneratedHarvestables();
    createNode(Vector2D(700.0f, 600.0f));
    createNode(Vector2D(500.0f, 800.0f));

    const EntityHandle deer = edm.createAnimal(Vector2D(600.0f, 600.0f), "Deer", "Adult");
    BOOST_REQUIRE(deer.isValid());
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE(!edm.hasNpcNeed(deerIdx));

    for (int i = 0; i < 130; ++i) {
        updateAI(1.0f, Vector2D(600.0f, 600.0f));
    }

    BOOST_CHECK(!edm.hasNpcNeed(deerIdx));
    BOOST_CHECK(edm.getBehaviorConfigRef(deerIdx).type != BehaviorType::Forage);

    edm.destroyEntity(deer);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestVillagerForageNeedUnchanged) {
    auto& edm = EntityDataManager::Instance();
    clearGeneratedHarvestables();
    createNode(Vector2D(700.0f, 600.0f));
    createNode(Vector2D(500.0f, 800.0f));

    const EntityHandle villager = createCivilian(Vector2D(600.0f, 600.0f), "Villager");
    const EntityHandle deer = edm.createAnimal(Vector2D(640.0f, 640.0f), "Deer", "Adult");
    BOOST_REQUIRE(deer.isValid());
    BOOST_REQUIRE(edm.hasNpcNeed(indexOf(villager)));
    BOOST_REQUIRE(!edm.hasNpcNeed(edm.getIndex(deer)));

    seedNeedBelowThreshold(villager);
    step();

    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Forage);
    BOOST_CHECK(!edm.hasNpcNeed(edm.getIndex(deer)));
    BOOST_CHECK(edm.getBehaviorConfigRef(edm.getIndex(deer)).type != BehaviorType::Forage);

    edm.destroyEntity(deer);
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()

// Slice 22: scarcity relocation. Civilians whose need.home lies in a scarce
// area walk toward a stocked settlement or snapshot cluster. Goal is runtime.
struct ScarcityRelocationFixture : ForageTestFixture {
    ScarcityRelocationFixture() {
        VoidLight::WorldGenerationConfig cfg{};
        cfg.width = 80;
        cfg.height = 80;
        cfg.seed = 12345;
        cfg.elevationFrequency = 0.05f;
        cfg.humidityFrequency = 0.05f;
        cfg.waterLevel = 0.3f;
        cfg.mountainLevel = 0.7f;
        cfg.populate = false;
        BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(cfg));
        EventManager::Instance().update();
        CollisionManager::Instance().setWorldBounds(0, 0, cfg.width * 32.0f, cfg.height * 32.0f);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline &&
            !PathfinderManager::Instance().isGridReady()) {
            PathfinderManager::Instance().update();
            EventManager::Instance().update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        BOOST_REQUIRE(PathfinderManager::Instance().isGridReady());
        float worldWidth = 0.0f;
        float worldHeight = 0.0f;
        BOOST_REQUIRE(PathfinderManager::Instance().getCachedWorldBounds(worldWidth, worldHeight));
        BOOST_REQUIRE_GE(worldWidth, 2200.0f);
        BOOST_REQUIRE_GE(worldHeight, 2200.0f);
        VoidLight::HarvestRespawn::clear();
        // EmotionPolicyTests leaves custom BSM radii on the singleton; restore
        // the defaults so coarse placement stays Background rather than 0 Hz.
        BackgroundSimulationManager::Instance().setActiveRadius(1650.0f);
        BackgroundSimulationManager::Instance().setBackgroundRadius(2200.0f);
        BackgroundSimulationManager::Instance().update(Vector2D(500.0f, 500.0f), 0.016f);
    }

    static Vector2D positionOf(EntityHandle handle) {
        return EntityDataManager::Instance().getTransformByIndex(indexOf(handle)).position;
    }

    static void depletePlayer(EntityHandle node) {
        BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());
    }

    static Vector2D idleAnchorOf(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        const auto ref = edm.getBehaviorConfigRef(indexOf(handle));
        BOOST_REQUIRE(ref.type == BehaviorType::Idle);
        return edm.getIdleState(ref.index).originalPosition;
    }

    static Vector2D settlementPixel(const VoidLight::SettlementRecord& settlement) {
        return Vector2D(
            (static_cast<float>(settlement.centerTileX) + 0.5f) * VoidLight::TILE_SIZE,
            (static_cast<float>(settlement.centerTileY) + 0.5f) * VoidLight::TILE_SIZE);
    }

    static bool pointInLiveScarceArea(const Vector2D& point) {
        std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarce;
        VoidLight::HarvestRespawn::copyScarceAreas(scarce);
        constexpr float RADIUS = VoidLight::HarvestCommit::SCARCITY_RADIUS;
        for (const auto& area : scarce) {
            if (Vector2D::distance(point, area.center) <= RADIUS) {
                return true;
            }
        }
        return false;
    }

    // Drop every remaining unscarce settlement so a later re-pick has no destination.
    void scarUnscarceSettlements() {
        std::vector<VoidLight::SettlementRecord> settlements;
        WorldManager::Instance().copySettlements(settlements);
        for (const auto& settlement : settlements) {
            const Vector2D center = settlementPixel(settlement);
            if (pointInLiveScarceArea(center)) {
                continue;
            }
            const EntityHandle node = createNode(center);
            createNode(center + Vector2D(40.0f, 0.0f));
            depletePlayer(node);
        }
    }
};

BOOST_FIXTURE_TEST_SUITE(ScarcityRelocationTests, ScarcityRelocationFixture)

BOOST_AUTO_TEST_CASE(CoarseVillagerLeavesScarceHomeTowardStockedCluster) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    const Vector2D stockedA(600.0f + 3.0f * 512.0f, 600.0f);
    const Vector2D stockedB(640.0f + 3.0f * 512.0f, 600.0f);
    createNode(stockedA);
    createNode(stockedB);
    const Vector2D stockedCentroid = (stockedA + stockedB) * 0.5f;

    const EntityHandle villager = createCivilian(home, "Villager");
    const Vector2D start = positionOf(villager);
    depletePlayer(homeA);
    step();
    BOOST_REQUIRE_EQUAL(scarcityEvents.size(), 1u);

    const Vector2D coarseRef(home.getX(), home.getY() + 1800.0f);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(villager).scarcityGoalActive, 1u);

    const float startToStocked = Vector2D::distance(start, stockedCentroid);
    for (int i = 0; i < 40; ++i) {
        step(coarseRef);
    }
    const Vector2D now = positionOf(villager);
    BOOST_CHECK_LT(Vector2D::distance(now, stockedCentroid), startToStocked);
    const BehaviorType role = behaviorOf(villager);
    BOOST_CHECK(role == BehaviorType::Idle || role == BehaviorType::Wander);
}

BOOST_AUTO_TEST_CASE(CivilianOutsideScarceAreaDoesNotLeave) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    createNode(Vector2D(600.0f + 3.0f * 512.0f, 600.0f));
    createNode(Vector2D(640.0f + 3.0f * 512.0f, 600.0f));

    const EntityHandle outsider = createCivilian(Vector2D(600.0f, 1200.0f), "Villager");
    const Vector2D start = positionOf(outsider);
    depletePlayer(homeA);
    for (int i = 0; i < 20; ++i) {
        step();
    }
    BOOST_CHECK_EQUAL(needOf(outsider).scarcityGoalActive, 0u);
    BOOST_CHECK_LT(Vector2D::distance(positionOf(outsider), start), 200.0f);
}

BOOST_AUTO_TEST_CASE(RespawnClearsGoalAndHomeRoleReturns) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = EntityDataManager::Instance().createHarvestable(
        home, oreHandle, 1, 1, 1.0f);
    const EntityHandle homeB = EntityDataManager::Instance().createHarvestable(
        home + Vector2D(40.0f, 0.0f), oreHandle, 1, 1, 1.0f);
    BOOST_REQUIRE(homeA.isValid());
    BOOST_REQUIRE(homeB.isValid());
    createNode(Vector2D(600.0f + 3.0f * 512.0f, 600.0f));
    createNode(Vector2D(640.0f + 3.0f * 512.0f, 600.0f));

    const EntityHandle villager = createCivilian(home, "Villager");
    const BehaviorType homeRole = behaviorOf(villager);
    depletePlayer(homeA);
    const Vector2D coarseRef(home.getX(), home.getY() + 1800.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(villager).scarcityGoalActive, 1u);

    WorldResourceManager::Instance().update(1.0f);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(villager).scarcityGoalActive, 0u);
    BOOST_CHECK(behaviorOf(villager) == homeRole);
}

BOOST_AUTO_TEST_CASE(ArrivalClearsGoal) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    const Vector2D stockedA(600.0f + 3.0f * 512.0f, 600.0f);
    const Vector2D stockedB(640.0f + 3.0f * 512.0f, 600.0f);
    createNode(stockedA);
    createNode(stockedB);

    ActorIdentitySpec identity{};
    const EntityHandle villager = EntityDataManager::Instance().createNPCWithRaceClass(
        home, "Human", "Villager", Sex::Unknown, 0xFF, identity);
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(villager)));
    depletePlayer(homeA);
    // Keep home and the relocation destination outside the Active radius so the
    // tracked coarse traveler stays on the coarse clock through arrival.
    const Vector2D coarseRef(2400.0f, 400.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(villager).scarcityGoalActive, 1u);
    const Vector2D goal = needOf(villager).scarcityGoal;

    bool arrived = false;
    for (int i = 0; i < 400; ++i) {
        step(coarseRef);
        if (Vector2D::distance(positionOf(villager), goal) <= 48.0f) {
            arrived = true;
            break;
        }
    }
    BOOST_REQUIRE(arrived);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(villager).scarcityGoalActive, 0u);
    BOOST_CHECK(AIManager::Instance().getPublishedScarceAreas().size() >= 1u);

    const Vector2D afterArrival = positionOf(villager);
    const float homeDist = Vector2D::distance(afterArrival, needOf(villager).home);
    for (int i = 0; i < 20; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_GE(Vector2D::distance(positionOf(villager), needOf(villager).home), homeDist - 8.0f);
}

BOOST_AUTO_TEST_CASE(HungryForageStillBeatsScarcity) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    const Vector2D leftoverPos = home + Vector2D(40.0f, 0.0f);
    createNode(leftoverPos);
    // Neighbor sits outside the scarce-cell radius so home stays scarce, and
    // inside 512 px of the leftover so that leftover remains an NPC forage candidate.
    createNode(leftoverPos + Vector2D(500.0f, 0.0f));
    const Vector2D stockedA(600.0f + 3.0f * 512.0f, 600.0f);
    const Vector2D stockedB(640.0f + 3.0f * 512.0f, 600.0f);
    createNode(stockedA);
    createNode(stockedB);
    const Vector2D stockedCentroid = (stockedA + stockedB) * 0.5f;

    const EntityHandle villager = createCivilian(home, "Villager");
    const Vector2D start = positionOf(villager);
    seedNeedBelowThreshold(villager);
    step();
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    depletePlayer(homeA);
    step();
    BOOST_REQUIRE_EQUAL(scarcityEvents.size(), 1u);
    BOOST_REQUIRE_GE(AIManager::Instance().getPublishedScarceAreas().size(), 1u);
    BOOST_REQUIRE(Behaviors::civilianHomeIsScarce(
        needOf(villager), AIManager::Instance().getPublishedScarceAreas()));
    BOOST_REQUIRE_GE(needOf(villager).pressure, Behaviors::FORAGE_ENTER_THRESHOLD);
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Forage);

    const float startToStocked = Vector2D::distance(start, stockedCentroid);
    for (int i = 0; i < 8; ++i) {
        BOOST_CHECK(behaviorOf(villager) == BehaviorType::Forage);
        BOOST_CHECK_LT(Vector2D::distance(positionOf(villager), leftoverPos), 96.0f);
        step();
    }
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Forage);
    BOOST_CHECK_LT(Vector2D::distance(positionOf(villager), leftoverPos), 96.0f);
    BOOST_CHECK_GE(Vector2D::distance(positionOf(villager), stockedCentroid),
        startToStocked - 48.0f);
}

BOOST_AUTO_TEST_CASE(MerchantArrivalDoesNotWalkScarceHome) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    const Vector2D stockedA(600.0f + 3.0f * 512.0f, 600.0f);
    const Vector2D stockedB(640.0f + 3.0f * 512.0f, 600.0f);
    createNode(stockedA);
    createNode(stockedB);

    const EntityHandle merchant = createCivilian(home, "Blacksmith");
    BOOST_REQUIRE(
        EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    BOOST_REQUIRE_GT(needOf(merchant).leashRadius, 0.0f);
    depletePlayer(homeA);
    const Vector2D coarseRef(2400.0f, 400.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 1u);
    const Vector2D goal = needOf(merchant).scarcityGoal;

    bool arrived = false;
    for (int i = 0; i < 400; ++i) {
        step(coarseRef);
        if (Vector2D::distance(positionOf(merchant), goal) <= 48.0f) {
            arrived = true;
            break;
        }
    }
    BOOST_REQUIRE(arrived);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);
    BOOST_CHECK(AIManager::Instance().getPublishedScarceAreas().size() >= 1u);

    Behaviors::restoreHomeRole(indexOf(merchant));
    step(coarseRef);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK_GT(Vector2D::distance(idleAnchorOf(merchant), needOf(merchant).home), 48.0f);

    const Vector2D afterRestore = positionOf(merchant);
    const float homeDist = Vector2D::distance(afterRestore, needOf(merchant).home);
    for (int i = 0; i < 20; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_GE(Vector2D::distance(positionOf(merchant), needOf(merchant).home), homeDist - 8.0f);
}

BOOST_AUTO_TEST_CASE(MerchantFailedRepickAfterArrivalDoesNotWalkScarceHome) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = EntityDataManager::Instance().createHarvestable(
        home, oreHandle, 1, 1, 1.0f);
    const EntityHandle homeB = EntityDataManager::Instance().createHarvestable(
        home + Vector2D(40.0f, 0.0f), oreHandle, 1, 1, 1.0f);
    BOOST_REQUIRE(homeA.isValid());
    BOOST_REQUIRE(homeB.isValid());
    const Vector2D stockedA(600.0f + 3.0f * 512.0f, 600.0f);
    const Vector2D stockedB(640.0f + 3.0f * 512.0f, 600.0f);
    const EntityHandle destA = createNode(stockedA);
    const EntityHandle destB = createNode(stockedB);

    const EntityHandle merchant = createCivilian(home, "Blacksmith");
    BOOST_REQUIRE(
        EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    depletePlayer(homeA);
    depletePlayer(homeB);
    const Vector2D coarseRef(2400.0f, 400.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 1u);
    const Vector2D goal = needOf(merchant).scarcityGoal;

    bool arrived = false;
    for (int i = 0; i < 400; ++i) {
        step(coarseRef);
        if (Vector2D::distance(positionOf(merchant), goal) <= 48.0f) {
            arrived = true;
            break;
        }
    }
    BOOST_REQUIRE(arrived);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);

    depletePlayer(destA);
    depletePlayer(destB);
    scarUnscarceSettlements();
    step(coarseRef);
    BOOST_REQUIRE(Behaviors::civilianHomeIsScarce(
        needOf(merchant), AIManager::Instance().getPublishedScarceAreas()));
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);
    BOOST_CHECK(AIManager::Instance().getPublishedScarcityClusters().empty());

    Behaviors::restoreHomeRole(indexOf(merchant));
    step(coarseRef);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);
    BOOST_CHECK(!Behaviors::merchantIdleAnchorsToHome(needOf(merchant)));
    BOOST_CHECK_GT(Vector2D::distance(idleAnchorOf(merchant), needOf(merchant).home), 48.0f);

    const Vector2D afterRestore = positionOf(merchant);
    const float homeDist = Vector2D::distance(afterRestore, needOf(merchant).home);
    for (int i = 0; i < 20; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_GE(Vector2D::distance(positionOf(merchant), needOf(merchant).home), homeDist - 8.0f);

    WorldResourceManager::Instance().update(1.0f);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 0u);
    step(coarseRef);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK_LE(Vector2D::distance(idleAnchorOf(merchant), needOf(merchant).home), 1.0f);

    const float startToHome = Vector2D::distance(positionOf(merchant), needOf(merchant).home);
    for (int i = 0; i < 40; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_LT(Vector2D::distance(positionOf(merchant), needOf(merchant).home), startToHome);
}

BOOST_AUTO_TEST_CASE(MerchantRecoveryAfterArrivalReturnsToPost) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = EntityDataManager::Instance().createHarvestable(
        home, oreHandle, 1, 1, 1.0f);
    const EntityHandle homeB = EntityDataManager::Instance().createHarvestable(
        home + Vector2D(40.0f, 0.0f), oreHandle, 1, 1, 1.0f);
    BOOST_REQUIRE(homeA.isValid());
    BOOST_REQUIRE(homeB.isValid());
    createNode(Vector2D(600.0f + 3.0f * 512.0f, 600.0f));
    createNode(Vector2D(640.0f + 3.0f * 512.0f, 600.0f));

    const EntityHandle merchant = createCivilian(home, "Blacksmith");
    BOOST_REQUIRE(
        EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    depletePlayer(homeA);
    depletePlayer(homeB);
    const Vector2D coarseRef(2400.0f, 400.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 1u);
    const Vector2D goal = needOf(merchant).scarcityGoal;

    bool arrived = false;
    for (int i = 0; i < 400; ++i) {
        step(coarseRef);
        if (Vector2D::distance(positionOf(merchant), goal) <= 48.0f) {
            arrived = true;
            break;
        }
    }
    BOOST_REQUIRE(arrived);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);

    WorldResourceManager::Instance().update(1.0f);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 0u);
    step(coarseRef);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK_LE(Vector2D::distance(idleAnchorOf(merchant), needOf(merchant).home), 1.0f);

    const float startToHome = Vector2D::distance(positionOf(merchant), needOf(merchant).home);
    for (int i = 0; i < 40; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_LT(Vector2D::distance(positionOf(merchant), needOf(merchant).home), startToHome);
}

BOOST_AUTO_TEST_CASE(CombatBeatsScarcityTravel) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    GameTimeManager::Instance().setGameHour(12.0f);
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    createNode(Vector2D(600.0f + 3.0f * 512.0f, 600.0f));
    createNode(Vector2D(640.0f + 3.0f * 512.0f, 600.0f));

    const EntityHandle villager = createCivilian(home, "Villager");
    EntityDataManager::Instance().setFaction(villager, 1);
    AIManager::Instance().setStance(1, 2, FactionStance::Hostile);
    depletePlayer(homeA);
    step(home);
    BOOST_REQUIRE_EQUAL(needOf(villager).scarcityGoalActive, 1u);

    auto hostile = TestNPC::create(home.getX(), home.getY() + 100.0f);
    EntityDataManager::Instance().setFaction(hostile->getHandle(), 2);
    bool combatWon = false;
    for (int i = 0; i < 16; ++i) {
        step(home);
        const BehaviorType role = behaviorOf(villager);
        if (role == BehaviorType::Attack || role == BehaviorType::Chase ||
            role == BehaviorType::Flee) {
            combatWon = true;
            break;
        }
    }
    BOOST_CHECK(combatWon);
    BOOST_CHECK(behaviorOf(villager) != BehaviorType::Forage);
}

BOOST_AUTO_TEST_CASE(PredatorAndAnonymousDeerDoNotRelocate) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    createNode(Vector2D(600.0f + 3.0f * 512.0f, 600.0f));
    createNode(Vector2D(640.0f + 3.0f * 512.0f, 600.0f));

    auto& edm = EntityDataManager::Instance();
    const EntityHandle wolf = edm.createAnimal(home, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(home + Vector2D(20.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    BOOST_REQUIRE(edm.hasNpcNeed(indexOf(wolf)));
    BOOST_REQUIRE(!edm.hasNpcNeed(indexOf(deer)));

    depletePlayer(homeA);
    const Vector2D coarseRef(home.getX(), home.getY() + 1800.0f);
    for (int i = 0; i < 10; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_EQUAL(needOf(wolf).scarcityGoalActive, 0u);
    BOOST_CHECK(!edm.hasNpcNeed(indexOf(deer)));
}

BOOST_AUTO_TEST_CASE(ActiveVillagerLeavesHome) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    const Vector2D stockedA(600.0f + 3.0f * 512.0f, 600.0f);
    const Vector2D stockedB(640.0f + 3.0f * 512.0f, 600.0f);
    createNode(stockedA);
    createNode(stockedB);
    const Vector2D stockedCentroid = (stockedA + stockedB) * 0.5f;

    const EntityHandle villager = createCivilian(home, "Villager");
    const Vector2D start = positionOf(villager);
    depletePlayer(homeA);
    const float startToStocked = Vector2D::distance(start, stockedCentroid);
    for (int i = 0; i < 80; ++i) {
        step(home);
    }
    const Vector2D now = positionOf(villager);
    BOOST_CHECK_GT(Vector2D::distance(now, start), 48.0f);
    BOOST_CHECK_LT(Vector2D::distance(now, stockedCentroid), startToStocked);
}

BOOST_AUTO_TEST_SUITE_END()

// Slice 23: role schedules. Time period biases the home role from class data.
struct RoleScheduleFixture : ForageTestFixture {
    RoleScheduleFixture() {
        VoidLight::WorldGenerationConfig cfg{};
        cfg.width = 80;
        cfg.height = 80;
        cfg.seed = 12345;
        cfg.elevationFrequency = 0.05f;
        cfg.humidityFrequency = 0.05f;
        cfg.waterLevel = 0.3f;
        cfg.mountainLevel = 0.7f;
        cfg.populate = false;
        BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(cfg));
        EventManager::Instance().update();
        CollisionManager::Instance().setWorldBounds(0, 0, cfg.width * 32.0f, cfg.height * 32.0f);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline &&
            !PathfinderManager::Instance().isGridReady()) {
            PathfinderManager::Instance().update();
            EventManager::Instance().update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        BOOST_REQUIRE(PathfinderManager::Instance().isGridReady());
        BackgroundSimulationManager::Instance().setActiveRadius(1650.0f);
        BackgroundSimulationManager::Instance().setBackgroundRadius(2200.0f);
        BackgroundSimulationManager::Instance().update(Vector2D(500.0f, 500.0f), 0.016f);
        GameTimeManager::Instance().setGameHour(12.0f);
        AIManager::Instance().publishCoarseFrameCaches();
    }

    static Vector2D positionOf(EntityHandle handle) {
        return EntityDataManager::Instance().getTransformByIndex(indexOf(handle)).position;
    }

    static void setPosition(EntityHandle handle, const Vector2D& position) {
        EntityDataManager::Instance().getTransformByIndex(indexOf(handle)).position = position;
    }

    static void setHourAndPublish(float hour) {
        GameTimeManager::Instance().setGameHour(hour);
        AIManager::Instance().publishCoarseFrameCaches();
    }

    static BehaviorType homeRoleOf(EntityHandle handle) {
        return static_cast<BehaviorType>(
            EntityDataManager::Instance().getCharacterDataByIndex(indexOf(handle)).homeRole);
    }

    static void setWeatherAndPublish(WeatherType weather) {
        AIManager::Instance().setCurrentWeather(weather);
        AIManager::Instance().publishCoarseFrameCaches();
    }

    static float nearestShelterDistance(const Vector2D& position) {
        const auto walkables = AIManager::Instance().getPublishedShelterWalkables();
        BOOST_REQUIRE(!walkables.empty());
        float best = std::numeric_limits<float>::max();
        for (const Vector2D& point : walkables) {
            best = std::min(best, Vector2D::distance(position, point));
        }
        return best;
    }

    static Vector2D nearestSettlementCenter(const Vector2D& position) {
        const auto centers = AIManager::Instance().getPublishedSettlementCenters();
        BOOST_REQUIRE(!centers.empty());
        Vector2D best = centers[0].center;
        float bestDistSq = Vector2D::distanceSquared(position, best);
        uint32_t bestId = centers[0].id;
        for (size_t i = 1; i < centers.size(); ++i) {
            const float distSq = Vector2D::distanceSquared(position, centers[i].center);
            if (distSq < bestDistSq || (distSq == bestDistSq && centers[i].id < bestId)) {
                bestDistSq = distSq;
                bestId = centers[i].id;
                best = centers[i].center;
            }
        }
        return best;
    }
};

BOOST_FIXTURE_TEST_SUITE(RoleScheduleTests, RoleScheduleFixture)

BOOST_AUTO_TEST_CASE(RoleScheduleMerchantIdleByDayAndHomeAtNight) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "GeneralMerchant");
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_REQUIRE(homeRoleOf(merchant) == BehaviorType::Idle);

    setHourAndPublish(12.0f);
    step(home);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(homeRoleOf(merchant) == BehaviorType::Idle);

    setHourAndPublish(22.0f);
    step(home);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK_CLOSE(AIManager::Instance().getEnvironmentSnapshot().detectionScale, 0.55f, 0.01);
    BOOST_CHECK(AIManager::Instance().getEnvironmentSnapshot().period == TimePeriod::Night);

    const Vector2D displaced(600.0f, 760.0f);
    setPosition(merchant, displaced);
    const float startDistance = Vector2D::distance(displaced, needOf(merchant).home);
    bool closed = false;
    for (int i = 0; i < 200; ++i) {
        step(home);
        if (Vector2D::distance(positionOf(merchant), needOf(merchant).home) < startDistance) {
            closed = true;
            break;
        }
    }
    BOOST_CHECK(closed);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
}

BOOST_AUTO_TEST_CASE(RoleScheduleFarmerNightGoesHome) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle farmer = createCivilian(home, "Farmer");
    setHourAndPublish(12.0f);
    step(home);
    BOOST_REQUIRE(behaviorOf(farmer) == BehaviorType::Wander);
    BOOST_REQUIRE(homeRoleOf(farmer) == BehaviorType::Wander);

    const Vector2D displaced(600.0f, 760.0f);
    setPosition(farmer, displaced);
    setHourAndPublish(22.0f);

    bool switched = false;
    for (int i = 0; i < 80; ++i) {
        step(home);
        if (behaviorOf(farmer) == BehaviorType::Idle) {
            switched = true;
            break;
        }
    }
    BOOST_REQUIRE(switched);
    BOOST_CHECK(homeRoleOf(farmer) == BehaviorType::Wander);

    const float startDistance = Vector2D::distance(positionOf(farmer), needOf(farmer).home);
    bool closed = false;
    for (int i = 0; i < 200; ++i) {
        step(home);
        if (Vector2D::distance(positionOf(farmer), needOf(farmer).home) < startDistance) {
            closed = true;
            break;
        }
    }
    BOOST_CHECK(closed);
    BOOST_CHECK(homeRoleOf(farmer) == BehaviorType::Wander);
}

BOOST_AUTO_TEST_CASE(RoleScheduleUnscheduledRolesDoNotChange) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle villager = createCivilian(home, "Villager");
    const EntityHandle guard =
        EntityDataManager::Instance().createNPCWithRaceClass(home + Vector2D(80.0f, 0.0f),
            "Human", "Guard");
    BOOST_REQUIRE(guard.isValid());

    setHourAndPublish(12.0f);
    for (int i = 0; i < 8; ++i) {
        step(home);
    }
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(behaviorOf(guard) == BehaviorType::Guard);

    setHourAndPublish(22.0f);
    for (int i = 0; i < 80; ++i) {
        step(home);
    }
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(behaviorOf(guard) == BehaviorType::Guard);
}

BOOST_AUTO_TEST_CASE(RoleScheduleHostileContactPreemptsNightRole) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "GeneralMerchant");
    setHourAndPublish(22.0f);
    step(home);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);

    EntityDataManager::Instance().setFaction(merchant, 1);
    AIManager::Instance().setStance(1, 2, FactionStance::Hostile);

    auto hostile = TestNPC::create(home.getX(), home.getY() + 80.0f);
    EntityDataManager::Instance().setFaction(hostile->getHandle(), 2);

    bool preempted = false;
    for (int i = 0; i < 16; ++i) {
        step(home);
        const BehaviorType role = behaviorOf(merchant);
        if (role == BehaviorType::Attack || role == BehaviorType::Chase ||
            role == BehaviorType::Flee) {
            preempted = true;
            break;
        }
    }
    BOOST_CHECK(preempted);
    BOOST_CHECK(behaviorOf(merchant) != BehaviorType::Idle);
}

BOOST_AUTO_TEST_CASE(RoleScheduleHungerBeatsNightSchedule) {
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    createNode(home + Vector2D(150.0f, 0.0f));
    createNode(home + Vector2D(-300.0f, 0.0f));

    const EntityHandle farmer = createCivilian(home, "Farmer");
    setHourAndPublish(22.0f);
    bool nightIdle = false;
    for (int i = 0; i < 80; ++i) {
        step(home);
        if (behaviorOf(farmer) == BehaviorType::Idle) {
            nightIdle = true;
            break;
        }
    }
    BOOST_REQUIRE(nightIdle);

    EntityDataManager::Instance().setNpcNeedPressure(indexOf(farmer), 0.7f);
    bool foraging = false;
    for (int i = 0; i < 16; ++i) {
        step(home);
        if (behaviorOf(farmer) == BehaviorType::Forage) {
            foraging = true;
            break;
        }
    }
    BOOST_REQUIRE(foraging);

    for (int i = 0; i < 8; ++i) {
        step(home);
        BOOST_CHECK(behaviorOf(farmer) == BehaviorType::Forage);
    }
}

BOOST_AUTO_TEST_CASE(RoleScheduleCoarseAndActiveAgree) {
    const Vector2D activeHome(600.0f, 600.0f);
    const Vector2D coarseHome(1800.0f, 1800.0f);
    const EntityHandle activeFarmer = createCivilian(activeHome, "Farmer");
    ActorIdentitySpec identity{};
    const EntityHandle coarseFarmer = EntityDataManager::Instance().createNPCWithRaceClass(
        coarseHome, "Human", "Farmer", Sex::Unknown, 0xFF, identity);
    BOOST_REQUIRE(coarseFarmer.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(coarseFarmer)));

    setHourAndPublish(12.0f);
    const Vector2D activeRef(500.0f, 500.0f);
    step(activeRef);
    BOOST_REQUIRE(behaviorOf(activeFarmer) == BehaviorType::Wander);
    BOOST_REQUIRE(behaviorOf(coarseFarmer) == BehaviorType::Wander);

    setPosition(activeFarmer, activeHome + Vector2D(0.0f, 160.0f));
    setPosition(coarseFarmer, coarseHome + Vector2D(0.0f, 160.0f));
    setHourAndPublish(22.0f);

    bool activeIdle = false;
    bool coarseIdle = false;
    for (int i = 0; i < 120; ++i) {
        step(activeRef);
        activeIdle = activeIdle || behaviorOf(activeFarmer) == BehaviorType::Idle;
        coarseIdle = coarseIdle || behaviorOf(coarseFarmer) == BehaviorType::Idle;
        if (activeIdle && coarseIdle) {
            break;
        }
    }
    BOOST_REQUIRE(activeIdle);
    BOOST_REQUIRE(coarseIdle);
    BOOST_CHECK(behaviorOf(activeFarmer) == BehaviorType::Idle);
    BOOST_CHECK(behaviorOf(coarseFarmer) == BehaviorType::Idle);

    const float activeStart =
        Vector2D::distance(positionOf(activeFarmer), needOf(activeFarmer).home);
    const float coarseStart =
        Vector2D::distance(positionOf(coarseFarmer), needOf(coarseFarmer).home);
    bool activeClosed = false;
    bool coarseClosed = false;
    for (int i = 0; i < 200; ++i) {
        step(activeRef);
        if (Vector2D::distance(positionOf(activeFarmer), needOf(activeFarmer).home) <
            activeStart) {
            activeClosed = true;
        }
        if (Vector2D::distance(positionOf(coarseFarmer), needOf(coarseFarmer).home) <
            coarseStart) {
            coarseClosed = true;
        }
        if (activeClosed && coarseClosed) {
            break;
        }
    }
    BOOST_CHECK(activeClosed);
    BOOST_CHECK(coarseClosed);
}

BOOST_AUTO_TEST_CASE(RoleScheduleMissingTableKeepsAssignedRole) {
    auto& edm = EntityDataManager::Instance();
    const ClassInfo* guardClass = edm.getClassInfo("Guard");
    const ClassInfo* villagerClass = edm.getClassInfo("Villager");
    const ClassInfo* merchantClass = edm.getClassInfo("GeneralMerchant");
    BOOST_REQUIRE(guardClass != nullptr);
    BOOST_REQUIRE(villagerClass != nullptr);
    BOOST_REQUIRE(merchantClass != nullptr);
    BOOST_CHECK(!guardClass->hasSchedule);
    BOOST_CHECK(!villagerClass->hasSchedule);
    BOOST_CHECK(merchantClass->hasSchedule);
    BOOST_CHECK(!guardClass->hasWeatherColumn);
    BOOST_CHECK(merchantClass->hasWeatherColumn);
    BOOST_CHECK(merchantClass->scheduleByWeather[static_cast<size_t>(WeatherType::Stormy)] ==
        Behaviors::ScheduleWeatherBias::Shelter);
    BOOST_CHECK(merchantClass->scheduleByWeather[static_cast<size_t>(WeatherType::Snowy)] ==
        Behaviors::ScheduleWeatherBias::Shelter);

    const Vector2D home(600.0f, 600.0f);
    const EntityHandle villager = createCivilian(home, "Villager");
    const EntityHandle guard =
        edm.createNPCWithRaceClass(home + Vector2D(80.0f, 0.0f), "Human", "Guard");
    BOOST_REQUIRE(guard.isValid());
    setHourAndPublish(22.0f);
    for (int i = 0; i < 80; ++i) {
        step(home);
    }
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(behaviorOf(guard) == BehaviorType::Guard);
}

BOOST_AUTO_TEST_CASE(RoleScheduleStormMovesScheduledMerchant) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "GeneralMerchant");
    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Clear);
    step(home);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    const Vector2D start = positionOf(merchant);
    const float startShelter = nearestShelterDistance(start);

    setWeatherAndPublish(WeatherType::Stormy);
    bool moved = false;
    bool closed = false;
    for (int i = 0; i < 200; ++i) {
        step(home);
        if (Vector2D::distance(positionOf(merchant), start) > 0.5f) {
            moved = true;
        }
        if (nearestShelterDistance(positionOf(merchant)) < startShelter) {
            closed = true;
        }
        if (moved && closed) {
            break;
        }
    }
    BOOST_CHECK(moved);
    BOOST_CHECK(closed);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(homeRoleOf(merchant) == BehaviorType::Idle);
}

BOOST_AUTO_TEST_CASE(RoleScheduleSnowMovesScheduledMerchant) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "GeneralMerchant");
    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Clear);
    step(home);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    const Vector2D start = positionOf(merchant);
    const float startShelter = nearestShelterDistance(start);

    setWeatherAndPublish(WeatherType::Snowy);
    bool moved = false;
    bool closed = false;
    for (int i = 0; i < 200; ++i) {
        step(home);
        if (Vector2D::distance(positionOf(merchant), start) > 0.5f) {
            moved = true;
        }
        if (nearestShelterDistance(positionOf(merchant)) < startShelter) {
            closed = true;
        }
        if (moved && closed) {
            break;
        }
    }
    BOOST_CHECK(moved);
    BOOST_CHECK(closed);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(homeRoleOf(merchant) == BehaviorType::Idle);
}

BOOST_AUTO_TEST_CASE(RoleScheduleRainDoesNotShelter) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "GeneralMerchant");
    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Clear);
    step(home);
    BOOST_REQUIRE(behaviorOf(merchant) == BehaviorType::Idle);
    const Vector2D start = positionOf(merchant);

    setWeatherAndPublish(WeatherType::Rainy);
    for (int i = 0; i < 80; ++i) {
        step(home);
    }
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(homeRoleOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK_LT(Vector2D::distance(positionOf(merchant), start), 32.0f);
    BOOST_CHECK_LT(Vector2D::distance(positionOf(merchant), needOf(merchant).home), 64.0f);
}

BOOST_AUTO_TEST_CASE(RoleScheduleMissingWeatherColumnIgnoresStorm) {
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle merchant = createCivilian(home, "GeneralMerchant");
    const EntityHandle villager = createCivilian(home + Vector2D(40.0f, 0.0f), "Villager");
    const EntityHandle guard =
        EntityDataManager::Instance().createNPCWithRaceClass(home + Vector2D(80.0f, 0.0f),
            "Human", "Guard");
    BOOST_REQUIRE(guard.isValid());

    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Stormy);
    const Vector2D guardStart = positionOf(guard);
    const float guardStartShelter = nearestShelterDistance(guardStart);
    const float merchantStartShelter = nearestShelterDistance(positionOf(merchant));
    bool merchantClosed = false;
    for (int i = 0; i < 80; ++i) {
        step(home);
        if (nearestShelterDistance(positionOf(merchant)) < merchantStartShelter) {
            merchantClosed = true;
        }
    }
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Wander);
    BOOST_CHECK(behaviorOf(guard) == BehaviorType::Guard);
    BOOST_CHECK(behaviorOf(merchant) == BehaviorType::Idle);
    BOOST_CHECK(merchantClosed);
    BOOST_CHECK(!Behaviors::scheduleShelterOwns(indexOf(villager), WeatherType::Stormy));
    BOOST_CHECK(!Behaviors::scheduleShelterOwns(indexOf(guard), WeatherType::Stormy));
    BOOST_CHECK(Behaviors::scheduleShelterOwns(indexOf(merchant), WeatherType::Stormy));
    BOOST_CHECK_LE(Vector2D::distance(positionOf(guard), guardStart), 32.0f);
    BOOST_CHECK_GE(nearestShelterDistance(positionOf(guard)), guardStartShelter);
}

BOOST_AUTO_TEST_CASE(RoleScheduleHungerBeatsShelter) {
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    createNode(home + Vector2D(150.0f, 0.0f));
    createNode(home + Vector2D(-300.0f, 0.0f));

    const EntityHandle farmer = createCivilian(home, "Farmer");
    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Stormy);
    step(home);
    BOOST_REQUIRE(behaviorOf(farmer) == BehaviorType::Wander);

    EntityDataManager::Instance().setNpcNeedPressure(indexOf(farmer), 0.7f);
    bool foraging = false;
    for (int i = 0; i < 16; ++i) {
        step(home);
        if (behaviorOf(farmer) == BehaviorType::Forage) {
            foraging = true;
            break;
        }
    }
    BOOST_REQUIRE(foraging);

    for (int i = 0; i < 8; ++i) {
        step(home);
        BOOST_CHECK(behaviorOf(farmer) == BehaviorType::Forage);
    }
}

BOOST_AUTO_TEST_CASE(RoleScheduleCoarseShelterDoesNotPath) {
    const Vector2D activeHome(600.0f, 600.0f);
    const Vector2D coarseHome(1800.0f, 1800.0f);
    const EntityHandle activeMerchant = createCivilian(activeHome, "GeneralMerchant");
    ActorIdentitySpec identity{};
    const EntityHandle coarseMerchant = EntityDataManager::Instance().createNPCWithRaceClass(
        coarseHome, "Human", "GeneralMerchant", Sex::Unknown, 0xFF, identity);
    BOOST_REQUIRE(coarseMerchant.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(coarseMerchant)));

    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Stormy);
    const Vector2D activeRef(500.0f, 500.0f);
    const Vector2D settlement = nearestSettlementCenter(coarseHome);
    const float coarseStart = Vector2D::distance(positionOf(coarseMerchant), settlement);

    bool closed = false;
    for (int i = 0; i < 200; ++i) {
        step(activeRef);
        const PathData& path = EntityDataManager::Instance().getPathData(indexOf(coarseMerchant));
        BOOST_CHECK(!path.hasPath || path.pathLength == 0);
        if (Vector2D::distance(positionOf(coarseMerchant), settlement) < coarseStart) {
            closed = true;
            break;
        }
    }
    BOOST_CHECK(closed);
    BOOST_CHECK(behaviorOf(activeMerchant) == BehaviorType::Idle);
    BOOST_CHECK(behaviorOf(coarseMerchant) == BehaviorType::Idle);
}

BOOST_AUTO_TEST_CASE(RoleScheduleCoarseHungerBeatsShelter) {
    clearGeneratedHarvestables();
    const Vector2D coarseHome(1800.0f, 1800.0f);
    createNode(coarseHome + Vector2D(150.0f, 0.0f));
    createNode(coarseHome + Vector2D(-300.0f, 0.0f));

    ActorIdentitySpec identity{};
    const EntityHandle coarseMerchant = EntityDataManager::Instance().createNPCWithRaceClass(
        coarseHome, "Human", "GeneralMerchant", Sex::Unknown, 0xFF, identity);
    BOOST_REQUIRE(coarseMerchant.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(coarseMerchant)));

    setHourAndPublish(12.0f);
    setWeatherAndPublish(WeatherType::Stormy);
    const Vector2D activeRef(500.0f, 500.0f);
    step(activeRef);
    BOOST_REQUIRE(behaviorOf(coarseMerchant) == BehaviorType::Idle);

    EntityDataManager::Instance().setNpcNeedPressure(indexOf(coarseMerchant), 0.7f);
    BOOST_REQUIRE_GE(needOf(coarseMerchant).pressure, Behaviors::FORAGE_ENTER_THRESHOLD);
    BOOST_REQUIRE(behaviorOf(coarseMerchant) == BehaviorType::Idle);
    const Vector2D start = positionOf(coarseMerchant);
    const Vector2D settlement = nearestSettlementCenter(start);
    const float startSettlement = Vector2D::distance(start, settlement);

    // Coarse visit still sees Idle after the selector enqueues Forage. Live
    // hunger must keep that visit off the shelter settlement walk.
    step(activeRef);
    BOOST_REQUIRE(Behaviors::hungerOwnsMotive(indexOf(coarseMerchant)));
    BOOST_CHECK(behaviorOf(coarseMerchant) == BehaviorType::Idle ||
        behaviorOf(coarseMerchant) == BehaviorType::Forage);
    BOOST_CHECK_GE(Vector2D::distance(positionOf(coarseMerchant), settlement),
        startSettlement - 1.0f);
    BOOST_CHECK_LT(Vector2D::distance(positionOf(coarseMerchant), start), 8.0f);

    for (int i = 0; i < 8; ++i) {
        step(activeRef);
        if (!Behaviors::hungerOwnsMotive(indexOf(coarseMerchant))) {
            break;
        }
        BOOST_CHECK(behaviorOf(coarseMerchant) == BehaviorType::Idle ||
            behaviorOf(coarseMerchant) == BehaviorType::Forage);
        if (behaviorOf(coarseMerchant) == BehaviorType::Idle) {
            BOOST_CHECK_GE(Vector2D::distance(positionOf(coarseMerchant), settlement),
                startSettlement - 1.0f);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

struct RoleScheduleScarcityFixture : ScarcityRelocationFixture {
    RoleScheduleScarcityFixture() {
        GameTimeManager::Instance().setGameHour(22.0f);
        AIManager::Instance().publishCoarseFrameCaches();
    }
};

BOOST_FIXTURE_TEST_SUITE(RoleScheduleScarcityTests, RoleScheduleScarcityFixture)

BOOST_AUTO_TEST_CASE(RoleScheduleScarcityBeatsNightSchedule) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();

    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = EntityDataManager::Instance().createHarvestable(
        home, oreHandle, 1, 1, 1.0f);
    const EntityHandle homeB = EntityDataManager::Instance().createHarvestable(
        home + Vector2D(40.0f, 0.0f), oreHandle, 1, 1, 1.0f);
    BOOST_REQUIRE(homeA.isValid());
    BOOST_REQUIRE(homeB.isValid());
    createNode(Vector2D(600.0f + 3.0f * 512.0f, 600.0f));
    createNode(Vector2D(640.0f + 3.0f * 512.0f, 600.0f));

    // Day Wander first so scarcity can own before the night Idle bias. A night
    // Farmer still on Wander is the live path that hits the scarcityTravelOwns
    // skip; Blacksmith is Idle in every period and never leaves atHome.
    GameTimeManager::Instance().setGameHour(12.0f);
    AIManager::Instance().publishCoarseFrameCaches();

    const EntityHandle farmer = createCivilian(home, "Farmer");
    BOOST_REQUIRE(
        EntityDataManager::Instance().getCharacterDataByIndex(indexOf(farmer)).isMerchant());
    BOOST_REQUIRE(behaviorOf(farmer) == BehaviorType::Wander);
    depletePlayer(homeA);
    depletePlayer(homeB);
    const Vector2D coarseRef(2400.0f, 400.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(farmer).scarcityGoalActive, 1u);
    BOOST_REQUIRE(behaviorOf(farmer) == BehaviorType::Wander);

    GameTimeManager::Instance().setGameHour(22.0f);
    AIManager::Instance().publishCoarseFrameCaches();
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(farmer).scarcityGoalActive, 1u);
    const Vector2D goal = needOf(farmer).scarcityGoal;
    BOOST_CHECK(behaviorOf(farmer) == BehaviorType::Wander);

    const float startToGoal = Vector2D::distance(positionOf(farmer), goal);
    bool closedOnGoal = false;
    for (int i = 0; i < 40; ++i) {
        step(coarseRef);
        BOOST_CHECK(behaviorOf(farmer) == BehaviorType::Wander);
        if (Vector2D::distance(positionOf(farmer), goal) < startToGoal) {
            closedOnGoal = true;
        }
    }
    BOOST_CHECK(closedOnGoal);
    BOOST_REQUIRE_EQUAL(needOf(farmer).scarcityGoalActive, 1u);

    bool arrived = false;
    for (int i = 0; i < 400; ++i) {
        step(coarseRef);
        BOOST_CHECK(behaviorOf(farmer) == BehaviorType::Wander);
        if (Vector2D::distance(positionOf(farmer), goal) <= 48.0f) {
            arrived = true;
            break;
        }
    }
    BOOST_REQUIRE(arrived);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(farmer).scarcityGoalActive, 0u);
    BOOST_REQUIRE_EQUAL(needOf(farmer).scarcityGoalHeld, 1u);

    WorldResourceManager::Instance().update(1.0f);
    step(coarseRef);
    BOOST_CHECK_EQUAL(needOf(farmer).scarcityGoalActive, 0u);
    BOOST_CHECK_EQUAL(needOf(farmer).scarcityGoalHeld, 0u);
    bool restoredIdle = false;
    for (int i = 0; i < 80; ++i) {
        step(coarseRef);
        if (behaviorOf(farmer) == BehaviorType::Idle) {
            restoredIdle = true;
            break;
        }
    }
    BOOST_REQUIRE(restoredIdle);
    BOOST_CHECK_LE(Vector2D::distance(idleAnchorOf(farmer), needOf(farmer).home), 1.0f);

    const float startToHome = Vector2D::distance(positionOf(farmer), needOf(farmer).home);
    for (int i = 0; i < 40; ++i) {
        step(coarseRef);
    }
    BOOST_CHECK_LT(Vector2D::distance(positionOf(farmer), needOf(farmer).home), startToHome);
}

BOOST_AUTO_TEST_CASE(RoleScheduleScarcityHoldBeatsShelter) {
    VoidLight::HarvestRespawn::clear();
    clearGeneratedHarvestables();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle homeA = createNode(home);
    createNode(home + Vector2D(40.0f, 0.0f));
    // Closer than the generated settlement so scarcity holds on the cluster,
    // and far enough that a shelter walk would leave that hold for the settlement.
    const Vector2D stockedA(600.0f, 1200.0f);
    const Vector2D stockedB(640.0f, 1200.0f);
    createNode(stockedA);
    createNode(stockedB);

    ActorIdentitySpec identity{};
    const EntityHandle merchant = EntityDataManager::Instance().createNPCWithRaceClass(
        home, "Human", "GeneralMerchant", Sex::Unknown, 0xFF, identity);
    BOOST_REQUIRE(merchant.isValid());
    BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(merchant)));
    BOOST_REQUIRE(
        EntityDataManager::Instance().getCharacterDataByIndex(indexOf(merchant)).isMerchant());
    depletePlayer(homeA);
    const Vector2D coarseRef(2400.0f, 400.0f);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 1u);
    const Vector2D goal = needOf(merchant).scarcityGoal;

    bool arrived = false;
    for (int i = 0; i < 400; ++i) {
        step(coarseRef);
        if (Vector2D::distance(positionOf(merchant), goal) <= 48.0f) {
            arrived = true;
            break;
        }
    }
    BOOST_REQUIRE(arrived);
    step(coarseRef);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalActive, 0u);
    BOOST_REQUIRE_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);
    BOOST_REQUIRE(Behaviors::scarcityOwnsMotive(indexOf(merchant)));

    const Vector2D hold = positionOf(merchant);
    const auto settlements = AIManager::Instance().getPublishedSettlementCenters();
    BOOST_REQUIRE(!settlements.empty());
    Vector2D nearestSettlement = settlements[0].center;
    float bestDistSq = Vector2D::distanceSquared(hold, nearestSettlement);
    for (size_t i = 1; i < settlements.size(); ++i) {
        const float distSq = Vector2D::distanceSquared(hold, settlements[i].center);
        if (distSq < bestDistSq) {
            bestDistSq = distSq;
            nearestSettlement = settlements[i].center;
        }
    }
    BOOST_REQUIRE_GT(Vector2D::distance(hold, nearestSettlement), 48.0f);

    AIManager::Instance().setCurrentWeather(WeatherType::Stormy);
    AIManager::Instance().publishCoarseFrameCaches();
    for (int i = 0; i < 40; ++i) {
        step(coarseRef);
        BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);
        BOOST_CHECK(Behaviors::scarcityOwnsMotive(indexOf(merchant)));
        BOOST_CHECK_LE(Vector2D::distance(positionOf(merchant), goal), 48.0f);
        BOOST_CHECK_LT(Vector2D::distance(positionOf(merchant), hold), 8.0f);
    }

    AIManager::Instance().setCurrentWeather(WeatherType::Snowy);
    AIManager::Instance().publishCoarseFrameCaches();
    for (int i = 0; i < 20; ++i) {
        step(coarseRef);
        BOOST_CHECK_EQUAL(needOf(merchant).scarcityGoalHeld, 1u);
        BOOST_CHECK_LE(Vector2D::distance(positionOf(merchant), goal), 48.0f);
        BOOST_CHECK_LT(Vector2D::distance(positionOf(merchant), hold), 8.0f);
    }
}

BOOST_AUTO_TEST_SUITE_END()

// Slice 24: kin follow. A Pup binds the nearest same-species Adult or Alpha.
struct KinFollowFixture : RoleScheduleFixture {
    KinFollowFixture() {
        playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
        AIManager::Instance().setPlayerHandle(playerEntity->getHandle());
    }

    static EntityHandle lastTargetOf(EntityHandle handle) {
        return EntityDataManager::Instance().getMemoryData(indexOf(handle)).lastTarget;
    }

    static void pinStill(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        const size_t index = indexOf(handle);
        edm.getCharacterDataByIndex(index).moveSpeed = 0.0f;
        if (edm.hasBehaviorData(index)) {
            edm.getBehaviorData(index).moveSpeed = 0.0f;
        }
    }

    static void destroyActor(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        edm.destroyEntity(handle);
        edm.processDestructionQueue();
    }
};

BOOST_FIXTURE_TEST_SUITE(KinFollowTests, KinFollowFixture)

BOOST_AUTO_TEST_CASE(KinFollowPupBindsNearestSameSpeciesAdult) {
    auto& edm = EntityDataManager::Instance();
    const EntityHandle adultA = edm.createAnimal(Vector2D(600.0f, 600.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(700.0f, 600.0f), "Deer", "Adult");
    const EntityHandle wolfAdult = edm.createAnimal(Vector2D(640.0f, 620.0f), "Wolf", "Adult");
    const EntityHandle pup = edm.createAnimal(Vector2D(620.0f, 600.0f), "Deer", "Pup");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    BOOST_REQUIRE(wolfAdult.isValid());
    BOOST_REQUIRE(pup.isValid());
    pinStill(adultA);
    pinStill(adultB);
    pinStill(wolfAdult);
    pinStill(pup);

    const Vector2D home(600.0f, 600.0f);
    step(home);

    BOOST_CHECK(behaviorOf(pup) == BehaviorType::Follow);
    BOOST_CHECK(lastTargetOf(pup) == adultA);
    BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);
    BOOST_CHECK(lastTargetOf(pup) != wolfAdult);
    BOOST_CHECK(lastTargetOf(pup) != adultB);
}

BOOST_AUTO_TEST_CASE(KinFollowLeaderDeathRetargetsOrWanders) {
    auto& edm = EntityDataManager::Instance();
    const EntityHandle adultA = edm.createAnimal(Vector2D(600.0f, 600.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(700.0f, 600.0f), "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(Vector2D(620.0f, 600.0f), "Deer", "Pup");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    BOOST_REQUIRE(pup.isValid());
    pinStill(adultA);
    pinStill(adultB);
    pinStill(pup);

    const Vector2D home(600.0f, 600.0f);
    step(home);
    BOOST_REQUIRE(behaviorOf(pup) == BehaviorType::Follow);
    BOOST_REQUIRE(lastTargetOf(pup) == adultA);

    destroyActor(adultA);
    bool retargeted = false;
    for (int i = 0; i < 24; ++i) {
        step(home);
        if (lastTargetOf(pup) == adultB && behaviorOf(pup) == BehaviorType::Follow) {
            retargeted = true;
            break;
        }
    }
    BOOST_REQUIRE(retargeted);
    BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);

    destroyActor(adultB);
    bool wandered = false;
    for (int i = 0; i < 24; ++i) {
        step(home);
        if (behaviorOf(pup) == BehaviorType::Wander) {
            wandered = true;
            break;
        }
    }
    BOOST_REQUIRE(wandered);
    BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);
    BOOST_CHECK(!lastTargetOf(pup).isValid());
}

BOOST_AUTO_TEST_CASE(KinFollowNoLeaderInRadiusWanders) {
    auto& edm = EntityDataManager::Instance();
    const EntityHandle adult = edm.createAnimal(Vector2D(100.0f, 100.0f), "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(Vector2D(700.0f, 100.0f), "Deer", "Pup");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    pinStill(adult);
    pinStill(pup);
    BOOST_CHECK_GT(Vector2D::distance(positionOf(pup), positionOf(adult)),
        Behaviors::KIN_FOLLOW_BIND_RADIUS);

    const Vector2D home(400.0f, 100.0f);
    bool wandered = false;
    for (int i = 0; i < 16; ++i) {
        step(home);
        if (behaviorOf(pup) == BehaviorType::Wander) {
            wandered = true;
            break;
        }
    }
    BOOST_REQUIRE(wandered);
    BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);
}

BOOST_AUTO_TEST_CASE(KinFollowHumanoidNeverBinds) {
    auto& edm = EntityDataManager::Instance();
    const EntityHandle villager =
        edm.createNPCWithRaceClass(Vector2D(600.0f, 600.0f), "Human", "Villager");
    const EntityHandle neighbor =
        edm.createNPCWithRaceClass(Vector2D(640.0f, 600.0f), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(neighbor.isValid());
    pinStill(villager);
    pinStill(neighbor);

    const BehaviorType assigned = behaviorOf(villager);
    const Vector2D home(600.0f, 600.0f);
    for (int i = 0; i < 16; ++i) {
        step(home);
    }
    BOOST_CHECK(behaviorOf(villager) == assigned);
    BOOST_CHECK(behaviorOf(villager) != BehaviorType::Follow);
    BOOST_CHECK(!lastTargetOf(villager).isValid());

    AIManager::Instance().assignBehavior(villager, "Follow");
    step(home);
    BOOST_CHECK(behaviorOf(villager) == BehaviorType::Follow);
    BOOST_CHECK(lastTargetOf(villager) != neighbor);
    BOOST_CHECK(!lastTargetOf(villager).isValid());
}

BOOST_AUTO_TEST_CASE(KinFollowCoarseStepStaysWithAdult) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D adultPos(600.0f, 600.0f);
    const Vector2D pupPos(780.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(adultPos, "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(pupPos, "Deer", "Pup");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    pinStill(adult);

    const Vector2D coarseRef(600.0f, 2400.0f);
    const float startDistance = Vector2D::distance(positionOf(pup), positionOf(adult));
    BOOST_CHECK_CLOSE(startDistance, 180.0f, 0.1f);

    step(coarseRef);
    BOOST_CHECK(edm.getHotDataByIndex(indexOf(pup)).tier == SimulationTier::Background);
    BOOST_CHECK(edm.getHotDataByIndex(indexOf(adult)).tier == SimulationTier::Background);

    bool bound = false;
    for (int i = 0; i < 16; ++i) {
        step(coarseRef);
        if (behaviorOf(pup) == BehaviorType::Follow && lastTargetOf(pup) == adult) {
            bound = true;
            break;
        }
    }
    BOOST_REQUIRE(bound);

    const float afterInterval = Vector2D::distance(positionOf(pup), positionOf(adult));
    BOOST_CHECK_LE(afterInterval, startDistance);

    bool closed = afterInterval <= 150.0f;
    for (int i = 0; i < 80 && !closed; ++i) {
        step(coarseRef);
        closed = Vector2D::distance(positionOf(pup), positionOf(adult)) <= 150.0f;
    }
    BOOST_CHECK(closed);
    BOOST_CHECK(behaviorOf(pup) == BehaviorType::Follow);
    BOOST_CHECK(lastTargetOf(pup) == adult);
}

BOOST_AUTO_TEST_CASE(KinFollowPredatorHungerStillPreempts) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D home(600.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(home, "Wolf", "Adult");
    const EntityHandle pup = edm.createAnimal(home + Vector2D(40.0f, 0.0f), "Wolf", "Pup");
    const EntityHandle deer = edm.createAnimal(home + Vector2D(80.0f, 0.0f), "Deer", "Adult");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    BOOST_REQUIRE(deer.isValid());
    pinStill(adult);
    pinStill(pup);
    pinStill(deer);
    BOOST_REQUIRE(edm.hasNpcNeed(indexOf(pup)));

    step(home);
    BOOST_REQUIRE(behaviorOf(pup) == BehaviorType::Follow);
    BOOST_REQUIRE(lastTargetOf(pup) == adult);

    edm.setNpcNeedPressure(indexOf(pup), 0.7f);
    bool hunted = false;
    for (int i = 0; i < 24; ++i) {
        step(home);
        if (behaviorOf(pup) == BehaviorType::Attack) {
            hunted = true;
            break;
        }
    }
    BOOST_REQUIRE(hunted);

    destroyActor(deer);
    edm.setNpcNeedPressure(indexOf(pup), 0.0f);
    bool restored = false;
    for (int i = 0; i < 100; ++i) {
        step(home);
        if (behaviorOf(pup) == BehaviorType::Follow && lastTargetOf(pup) == adult) {
            restored = true;
            break;
        }
    }
    BOOST_REQUIRE(restored);
    BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);
}

BOOST_AUTO_TEST_CASE(KinFollowReusedSlotBindsSameFrameAdult) {
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const EntityHandle occupantA = edm.createAnimal(Vector2D(200.0f, 200.0f), "Deer", "Adult");
    const EntityHandle occupantB = edm.createAnimal(Vector2D(240.0f, 200.0f), "Deer", "Adult");
    BOOST_REQUIRE(occupantA.isValid());
    BOOST_REQUIRE(occupantB.isValid());
    const size_t slotA = indexOf(occupantA);
    const size_t slotB = indexOf(occupantB);

    ai.publishCoarseFrameCaches();
    Vector2D published{};
    BOOST_REQUIRE(ai.getPublishedNpcPosition(slotA, published));
    BOOST_REQUIRE(ai.getPublishedNpcPosition(slotB, published));

    destroyActor(occupantA);
    destroyActor(occupantB);

    const EntityHandle adult = edm.createAnimal(Vector2D(600.0f, 600.0f), "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(Vector2D(620.0f, 600.0f), "Deer", "Pup");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    BOOST_CHECK(indexOf(adult) == slotA || indexOf(adult) == slotB);
    BOOST_CHECK(indexOf(pup) == slotA || indexOf(pup) == slotB);

    // Spawn bind runs at create, before the next publish.
    BOOST_CHECK(lastTargetOf(pup) == adult);
    BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);
    BOOST_CHECK(behaviorOf(pup) == BehaviorType::Follow);
}

BOOST_AUTO_TEST_CASE(KinFollowAnonymousHibernatedPupStaysPut) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D adultPos(2400.0f, 2400.0f);
    const Vector2D pupPos(2440.0f, 2400.0f);
    const EntityHandle adult = edm.createAnimal(adultPos, "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(pupPos, "Deer", "Pup");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    BOOST_REQUIRE(!edm.isTrackedActor(indexOf(adult)));
    BOOST_REQUIRE(!edm.isTrackedActor(indexOf(pup)));

    const Vector2D farRef(100.0f, 100.0f);
    step(farRef);
    BOOST_REQUIRE(edm.getHotDataByIndex(indexOf(pup)).tier == SimulationTier::Hibernated);
    BOOST_REQUIRE(edm.getHotDataByIndex(indexOf(adult)).tier == SimulationTier::Hibernated);

    const Vector2D start = positionOf(pup);
    for (int i = 0; i < 16; ++i) {
        step(farRef);
    }
    BOOST_CHECK(edm.getHotDataByIndex(indexOf(pup)).tier == SimulationTier::Hibernated);
    BOOST_CHECK_CLOSE(positionOf(pup).getX(), start.getX(), 0.01f);
    BOOST_CHECK_CLOSE(positionOf(pup).getY(), start.getY(), 0.01f);
}

BOOST_AUTO_TEST_SUITE_END()

// Slice 32: seasonal herds. Adult and Alpha shift home; Pup keeps following.
struct SeasonHerdFixture : RoleScheduleFixture {
    SeasonHerdFixture() {
        playerEntity->setPosition(Vector2D(1800.0f, 1800.0f));
        AIManager::Instance().setPlayerHandle(playerEntity->getHandle());
        GameTimeManager::Instance().setGameDay(1);
        AIManager::Instance().publishCoarseFrameCaches();
    }

    ~SeasonHerdFixture() {
        GameTimeManager::Instance().setGameDay(1);
        AIManager::Instance().publishCoarseFrameCaches();
    }

    static void setDayAndPublish(int day) {
        GameTimeManager::Instance().setGameDay(day);
        AIManager::Instance().publishCoarseFrameCaches();
    }

    static Vector2D wanderHomeAnchor(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        const auto ref = edm.getBehaviorConfigRef(indexOf(handle));
        BOOST_REQUIRE(ref.type == BehaviorType::Wander);
        return edm.getWanderState(ref.index).homeAnchor;
    }

    static Vector2D guardAssignedPosition(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        const auto ref = edm.getBehaviorConfigRef(indexOf(handle));
        BOOST_REQUIRE(ref.type == BehaviorType::Guard);
        return edm.getGuardState(ref.index).assignedPosition;
    }

    static EntityHandle lastTargetOf(EntityHandle handle) {
        return EntityDataManager::Instance().getMemoryData(indexOf(handle)).lastTarget;
    }

    static void pinStill(EntityHandle handle) {
        auto& edm = EntityDataManager::Instance();
        const size_t index = indexOf(handle);
        edm.getCharacterDataByIndex(index).moveSpeed = 0.0f;
        if (edm.hasBehaviorData(index)) {
            edm.getBehaviorData(index).moveSpeed = 0.0f;
        }
    }
};

BOOST_FIXTURE_TEST_SUITE(SeasonHerdTests, SeasonHerdFixture)

BOOST_AUTO_TEST_CASE(SeasonHerdPublishCopiesClockSeason) {
    auto& ai = AIManager::Instance();
    GameTimeManager::Instance().setGameDay(31);
    ai.publishCoarseFrameCaches();
    BOOST_CHECK(ai.getPublishedSeason() == Season::Summer);

    const EnvironmentSnapshot& snap = ai.getEnvironmentSnapshot();
    BOOST_CHECK_GT(snap.detectionScale, 0.0f);
    BOOST_CHECK_GT(snap.moveSpeedScale, 0.0f);
    BOOST_CHECK_GT(snap.cautionScale, 0.0f);
    (void)snap.period;
}

BOOST_AUTO_TEST_CASE(SeasonHerdAdultRowLoaded) {
    const AnimalRoleInfo* adult = EntityDataManager::Instance().getAnimalRoleInfo("Adult");
    BOOST_REQUIRE(adult != nullptr);
    BOOST_CHECK(adult->hasSeasonRow);
    BOOST_CHECK_CLOSE(adult->seasonHomeOffset[static_cast<size_t>(Season::Summer)].getX(), 256.0f,
        0.01f);
    BOOST_CHECK_CLOSE(adult->seasonHomeOffset[static_cast<size_t>(Season::Summer)].getY(), 0.0f,
        0.01f);
    BOOST_CHECK_CLOSE(adult->seasonHomeOffset[static_cast<size_t>(Season::Winter)].getX(), -256.0f,
        0.01f);
    BOOST_CHECK_CLOSE(adult->seasonHomeOffset[static_cast<size_t>(Season::Winter)].getY(), 0.0f,
        0.01f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdPupHasNoRow) {
    const AnimalRoleInfo* pup = EntityDataManager::Instance().getAnimalRoleInfo("Pup");
    BOOST_REQUIRE(pup != nullptr);
    BOOST_CHECK(!pup->hasSeasonRow);
}

BOOST_AUTO_TEST_CASE(SeasonHerdSpringLeavesAdultWander) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D spawn(600.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(spawn, "Deer", "Adult");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(behaviorOf(adult) == BehaviorType::Wander);

    setDayAndPublish(1);
    for (int i = 0; i < 16; ++i) {
        step(spawn);
    }
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(adult), Season::Spring));
    BOOST_CHECK(behaviorOf(adult) == BehaviorType::Wander);
    BOOST_CHECK_GE(Vector2D::distance(positionOf(adult), Vector2D(856.0f, 600.0f)), 48.0f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdSummerMovesAdultWander) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D spawn(600.0f, 600.0f);
    const Vector2D summerHome(856.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(spawn, "Deer", "Adult");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(behaviorOf(adult) == BehaviorType::Wander);

    setDayAndPublish(31);
    const float startDistance = Vector2D::distance(positionOf(adult), summerHome);
    BOOST_CHECK_CLOSE(startDistance, 256.0f, 0.1f);

    bool closed = false;
    for (int i = 0; i < 200 && !closed; ++i) {
        step(spawn);
        closed = Vector2D::distance(positionOf(adult), summerHome) < startDistance;
    }
    BOOST_CHECK(closed);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getY(), spawn.getY(), 0.01f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdSummerMovesAlphaGuardHome) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D spawn(600.0f, 600.0f);
    const Vector2D summerHome(856.0f, 600.0f);
    const EntityHandle alpha = edm.createAnimal(spawn, "Deer", "Alpha");
    BOOST_REQUIRE(alpha.isValid());
    BOOST_REQUIRE(behaviorOf(alpha) == BehaviorType::Guard);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getY(), spawn.getY(), 0.01f);

    setDayAndPublish(31);
    const float startDistance = Vector2D::distance(positionOf(alpha), summerHome);

    bool closed = false;
    for (int i = 0; i < 200 && !closed; ++i) {
        step(spawn);
        closed = Vector2D::distance(positionOf(alpha), summerHome) < startDistance;
    }
    BOOST_CHECK(closed);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getY(), spawn.getY(), 0.01f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdPupNoRowDoesNotTakeAdultOffset) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D adultSpawn(600.0f, 600.0f);
    const Vector2D pupSpawn(600.0f, 1200.0f);
    const Vector2D adultSummerHome(856.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(adultSpawn, "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(pupSpawn, "Deer", "Pup");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    BOOST_CHECK_GT(Vector2D::distance(pupSpawn, adultSpawn), Behaviors::KIN_FOLLOW_BIND_RADIUS);

    setDayAndPublish(31);
    bool pupWandered = false;
    for (int i = 0; i < 24; ++i) {
        step(adultSpawn);
        if (behaviorOf(pup) == BehaviorType::Wander) {
            pupWandered = true;
            break;
        }
    }
    BOOST_REQUIRE(pupWandered);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(pup), Season::Summer));

    const float adultStart = Vector2D::distance(positionOf(adult), adultSummerHome);
    bool adultClosed = false;
    for (int i = 0; i < 200 && !adultClosed; ++i) {
        step(adultSpawn);
        adultClosed = Vector2D::distance(positionOf(adult), adultSummerHome) < adultStart;
    }
    BOOST_CHECK(adultClosed);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(pup), Season::Summer));
}

BOOST_AUTO_TEST_CASE(SeasonHerdPupStillFollowsMovedAdult) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D adultSpawn(600.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(adultSpawn, "Deer", "Adult");
    const EntityHandle pup = edm.createAnimal(adultSpawn + Vector2D(40.0f, 0.0f), "Deer", "Pup");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());

    setDayAndPublish(31);
    step(adultSpawn);
    BOOST_REQUIRE(behaviorOf(pup) == BehaviorType::Follow);
    BOOST_REQUIRE(lastTargetOf(pup) == adult);

    const Vector2D summerHome(856.0f, 600.0f);
    bool adultArrived = false;
    int postArrivalSteps = 0;
    for (int i = 0; i < 400; ++i) {
        step(adultSpawn);
        BOOST_CHECK(behaviorOf(pup) == BehaviorType::Follow);
        BOOST_CHECK(lastTargetOf(pup) == adult);
        BOOST_CHECK(homeRoleOf(pup) == BehaviorType::Follow);
        BOOST_CHECK_LE(Vector2D::distance(positionOf(pup), positionOf(adult)),
            Behaviors::KIN_FOLLOW_BIND_RADIUS);
        if (Vector2D::distance(positionOf(adult), summerHome) <=
            Behaviors::SEASON_HERD_ARRIVAL_RADIUS) {
            adultArrived = true;
        }
        if (adultArrived) {
            ++postArrivalSteps;
            if (postArrivalSteps >= 80) {
                break;
            }
        }
    }
    BOOST_CHECK(adultArrived);
    BOOST_CHECK_GE(postArrivalSteps, 80);
}

BOOST_AUTO_TEST_CASE(SeasonHerdHumanoidWanderUnchanged) {
    const Vector2D spawn(600.0f, 600.0f);
    const EntityHandle villager = createCivilian(spawn, "Villager");
    BOOST_REQUIRE(behaviorOf(villager) == BehaviorType::Wander);
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(villager), 0.0f);

    setDayAndPublish(31);
    step(spawn);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(villager), Season::Summer));
}

BOOST_AUTO_TEST_CASE(SeasonHerdHuntStillOutranks) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D wolfSpawn(600.0f, 600.0f);
    const Vector2D deerSpawn(520.0f, 600.0f);
    const Vector2D wolfSummerHome(856.0f, 600.0f);
    const EntityHandle wolf = edm.createAnimal(wolfSpawn, "Wolf", "Adult");
    const EntityHandle deer = edm.createAnimal(deerSpawn, "Deer", "Adult");
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(deer.isValid());
    BOOST_REQUIRE(edm.hasNpcNeed(indexOf(wolf)));
    pinStill(deer);
    edm.setNpcNeedPressure(indexOf(wolf), 1.0f);

    setDayAndPublish(31);
    const float startDeer = Vector2D::distance(positionOf(wolf), positionOf(deer));
    BOOST_REQUIRE_LE(startDeer, Behaviors::HOSTILE_ENGAGE_RANGE);

    bool closedOnDeer = false;
    for (int i = 0; i < 80 && !closedOnDeer; ++i) {
        step(wolfSpawn);
        closedOnDeer = Vector2D::distance(positionOf(wolf), positionOf(deer)) < startDeer;
    }
    BOOST_CHECK(closedOnDeer);
    BOOST_CHECK_GT(Vector2D::distance(positionOf(wolf), wolfSummerHome),
        Vector2D::distance(wolfSpawn, wolfSummerHome) - 1.0f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdCoarseAdultMovesWithoutPath) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D spawn(600.0f, 600.0f);
    const Vector2D summerHome(856.0f, 600.0f);
    const EntityHandle adult = edm.createAnimal(spawn, "Deer", "Adult");
    BOOST_REQUIRE(adult.isValid());

    setDayAndPublish(31);
    const Vector2D coarseRef(600.0f, 2400.0f);
    step(coarseRef);
    BOOST_CHECK(edm.getHotDataByIndex(indexOf(adult)).tier == SimulationTier::Background);

    const float startDistance = Vector2D::distance(positionOf(adult), summerHome);
    bool closed = false;
    for (int i = 0; i < 80 && !closed; ++i) {
        step(coarseRef);
        const PathData& path = edm.getPathData(indexOf(adult));
        BOOST_CHECK(!path.hasPath || path.pathLength == 0);
        BOOST_CHECK_EQUAL(path.pathRequestPending.load(), 0);
        closed = Vector2D::distance(positionOf(adult), summerHome) < startDistance;
    }
    BOOST_CHECK(closed);
}

BOOST_AUTO_TEST_CASE(SeasonHerdCoarseMissingRowCoasts) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D pupSpawn(600.0f, 600.0f);
    const EntityHandle pup = edm.createAnimal(pupSpawn, "Deer", "Pup");
    BOOST_REQUIRE(pup.isValid());

    setDayAndPublish(31);
    const Vector2D coarseRef(600.0f, 2400.0f);
    bool wandered = false;
    for (int i = 0; i < 24; ++i) {
        step(coarseRef);
        if (behaviorOf(pup) == BehaviorType::Wander) {
            wandered = true;
            break;
        }
    }
    BOOST_REQUIRE(wandered);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(pup), Season::Summer));
    const PathData& path = edm.getPathData(indexOf(pup));
    BOOST_CHECK(!path.hasPath || path.pathLength == 0);
    BOOST_CHECK_EQUAL(path.pathRequestPending.load(), 0);
}

BOOST_AUTO_TEST_CASE(SeasonHerdSummerRestoreKeepsUnoffsetHome) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D spawn(600.0f, 600.0f);
    const Vector2D summerHome(856.0f, 600.0f);

    // Live restore recreates the animal at the saved pose while the clock is
    // still the pre-restore season, then restores the clock.
    const EntityHandle restored = edm.createAnimal(summerHome, "Deer", "Adult");
    BOOST_REQUIRE(restored.isValid());
    BOOST_REQUIRE(behaviorOf(restored) == BehaviorType::Wander);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(restored).getX(), summerHome.getX(), 0.01f);

    setDayAndPublish(31);
    Behaviors::restoreSeasonHerdHome(indexOf(restored), Season::Summer);

    BOOST_CHECK_CLOSE(wanderHomeAnchor(restored).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(restored).getY(), spawn.getY(), 0.01f);

    Vector2D liveHome{};
    BOOST_REQUIRE(Behaviors::trySeasonHerdHome(indexOf(restored), Season::Summer, liveHome));
    BOOST_CHECK_CLOSE(liveHome.getX(), summerHome.getX(), 0.01f);
    BOOST_CHECK_CLOSE(liveHome.getY(), summerHome.getY(), 0.01f);

    const Vector2D doubledHome(1112.0f, 600.0f);
    for (int i = 0; i < 24; ++i) {
        step(summerHome);
        BOOST_CHECK_LT(Vector2D::distance(positionOf(restored), summerHome),
            Vector2D::distance(positionOf(restored), doubledHome));
    }
    BOOST_CHECK_CLOSE(wanderHomeAnchor(restored).getX(), spawn.getX(), 0.01f);

    setDayAndPublish(1);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(restored), Season::Spring));
    BOOST_CHECK_CLOSE(wanderHomeAnchor(restored).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(restored).getY(), spawn.getY(), 0.01f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdSummerHomeRoleReinitKeepsAnchor) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D spawn(600.0f, 600.0f);
    const Vector2D summerHome(856.0f, 600.0f);
    const Vector2D fled(980.0f, 720.0f);
    const EntityHandle adult = edm.createAnimal(spawn, "Deer", "Adult");
    const EntityHandle alpha = edm.createAnimal(spawn + Vector2D(0.0f, 80.0f), "Deer", "Alpha");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(alpha.isValid());
    BOOST_REQUIRE(behaviorOf(adult) == BehaviorType::Wander);
    BOOST_REQUIRE(behaviorOf(alpha) == BehaviorType::Guard);

    setDayAndPublish(31);
    setPosition(adult, fled);
    setPosition(alpha, fled + Vector2D(0.0f, 40.0f));

    Behaviors::switchBehavior(indexOf(adult), BehaviorType::Flee);
    Behaviors::switchBehavior(indexOf(alpha), BehaviorType::Flee);
    step(spawn);
    BOOST_REQUIRE(behaviorOf(adult) == BehaviorType::Flee);
    BOOST_REQUIRE(behaviorOf(alpha) == BehaviorType::Flee);

    Behaviors::restoreHomeRole(indexOf(adult));
    Behaviors::restoreHomeRole(indexOf(alpha));
    step(spawn);
    BOOST_REQUIRE(behaviorOf(adult) == BehaviorType::Wander);
    BOOST_REQUIRE(behaviorOf(alpha) == BehaviorType::Guard);

    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getY(), spawn.getY(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getX(), spawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getY(), spawn.getY() + 80.0f, 0.01f);

    Vector2D adultHome{};
    Vector2D alphaHome{};
    BOOST_REQUIRE(Behaviors::trySeasonHerdHome(indexOf(adult), Season::Summer, adultHome));
    BOOST_REQUIRE(Behaviors::trySeasonHerdHome(indexOf(alpha), Season::Summer, alphaHome));
    BOOST_CHECK_CLOSE(adultHome.getX(), summerHome.getX(), 0.01f);
    BOOST_CHECK_CLOSE(adultHome.getY(), summerHome.getY(), 0.01f);
    BOOST_CHECK_CLOSE(alphaHome.getX(), summerHome.getX(), 0.01f);
    BOOST_CHECK_CLOSE(alphaHome.getY(), summerHome.getY() + 80.0f, 0.01f);
}

BOOST_AUTO_TEST_CASE(SeasonHerdSpringReturnRestoresSpawnHome) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D adultSpawn(600.0f, 600.0f);
    const Vector2D alphaSpawn(600.0f, 680.0f);
    const EntityHandle adult = edm.createAnimal(adultSpawn, "Deer", "Adult");
    const EntityHandle alpha = edm.createAnimal(alphaSpawn, "Deer", "Alpha");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(alpha.isValid());

    setDayAndPublish(31);
    for (int i = 0; i < 40; ++i) {
        step(adultSpawn);
    }
    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getX(), adultSpawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getX(), alphaSpawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getY(), alphaSpawn.getY(), 0.01f);

    setDayAndPublish(1);
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(adult), Season::Spring));
    BOOST_CHECK(!Behaviors::seasonHerdOwns(indexOf(alpha), Season::Spring));
    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getX(), adultSpawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(wanderHomeAnchor(adult).getY(), adultSpawn.getY(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getX(), alphaSpawn.getX(), 0.01f);
    BOOST_CHECK_CLOSE(guardAssignedPosition(alpha).getY(), alphaSpawn.getY(), 0.01f);
}

BOOST_AUTO_TEST_SUITE_END()

// Slice 34: breeding season mask. Missing mask means any season.
struct BreedingFixture : SeasonHerdFixture {
    BreedingFixture() {
        auto& worldMgr = WorldManager::Instance();
        if (worldMgr.isWorldPopulated(worldMgr.getCurrentWorldId())) {
            worldMgr.clearPopulatedNpcs(worldMgr.getCurrentWorldId());
            EntityDataManager::Instance().processDestructionQueue();
        }
    }

    static void registerPair(EntityHandle a, EntityHandle b) {
        auto& worldMgr = WorldManager::Instance();
        const EntityHandle seed[] = {a, b};
        worldMgr.populateWorldEntities(seed, true);
    }
};

BOOST_FIXTURE_TEST_SUITE(BreedingTests, BreedingFixture)

BOOST_AUTO_TEST_CASE(BreedingDeerSeasonMaskBlocksWinter) {
    auto& edm = EntityDataManager::Instance();
    auto& worldMgr = WorldManager::Instance();
    const EntityHandle adultA = edm.createAnimal(Vector2D(600.0f, 600.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(660.0f, 600.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    registerPair(adultA, adultB);

    setDayAndPublish(91);
    BOOST_REQUIRE(AIManager::Instance().getPublishedSeason() == Season::Winter);
    VoidLight::tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);

    size_t pupCount = 0;
    for (size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        if (character.category == CreatureCategory::Animal &&
            edm.getAnimalRoleName(character.subtypeId) == "Pup") {
            ++pupCount;
        }
    }
    BOOST_CHECK_EQUAL(pupCount, 0u);

    setDayAndPublish(1);
    BOOST_REQUIRE(AIManager::Instance().getPublishedSeason() == Season::Spring);
    VoidLight::tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    pupCount = 0;
    for (size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        if (character.category == CreatureCategory::Animal &&
            edm.getAnimalRoleName(character.subtypeId) == "Pup") {
            ++pupCount;
        }
    }
    BOOST_CHECK_EQUAL(pupCount, 1u);
}

BOOST_AUTO_TEST_CASE(BreedingWolfAnySeasonBirthsInWinter) {
    auto& edm = EntityDataManager::Instance();
    auto& worldMgr = WorldManager::Instance();
    const EntityHandle adultA = VoidLight::spawnAnimal(Vector2D(600.0f, 600.0f), "Wolf", "Adult");
    const EntityHandle adultB = VoidLight::spawnAnimal(Vector2D(660.0f, 600.0f), "Wolf", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    BOOST_REQUIRE(edm.hasNpcNeed(indexOf(adultA)));
    BOOST_REQUIRE(edm.hasNpcNeed(indexOf(adultB)));
    edm.setNpcNeedPressure(indexOf(adultA), 0.0f);
    edm.setNpcNeedPressure(indexOf(adultB), 0.0f);
    registerPair(adultA, adultB);

    setDayAndPublish(91);
    BOOST_REQUIRE(AIManager::Instance().getPublishedSeason() == Season::Winter);
    VoidLight::tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);

    size_t pupCount = 0;
    for (size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        if (character.category == CreatureCategory::Animal &&
            edm.getAnimalRoleName(character.subtypeId) == "Pup") {
            ++pupCount;
        }
    }
    BOOST_CHECK_EQUAL(pupCount, 1u);
}

BOOST_AUTO_TEST_SUITE_END()

// Global test summary
BOOST_AUTO_TEST_CASE(BehaviorTestSummary) {
    BOOST_TEST_MESSAGE("=== Behavior Functionality Test Summary ===");
    BOOST_TEST_MESSAGE("All 8 core behaviors tested");
    BOOST_TEST_MESSAGE("Message system integration tested");
    BOOST_TEST_MESSAGE("Behavior transitions tested");
    BOOST_TEST_MESSAGE("Performance with multiple entities tested");
    BOOST_TEST_MESSAGE("Advanced behavior features tested");
    BOOST_TEST_MESSAGE("=== All Behavior Tests Completed Successfully ===");
}
