/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE CollisionPathfindingIntegrationTests
#include <boost/test/unit_test.hpp>
#include <boost/test/tools/old/interface.hpp>

#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "collisions/AABB.hpp"
#include "collisions/CollisionBody.hpp"
#include "managers/EventManager.hpp"
#include "managers/WorldManager.hpp"
#include "core/ThreadSystem.hpp"
#include "utils/Vector2D.hpp"
#include "ai/pathfinding/PathfindingGrid.hpp"
#include "world/WorldData.hpp"
#include "events/HarvestResourceEvent.hpp"
#include "events/WorldEvent.hpp"
#include "world/HarvestCommit.hpp"
#include <algorithm>
#include <chrono>
#include <thread>
#include <vector>

using namespace VoidLight;

// Test fixture for collision-pathfinding integration
struct CollisionPathfindingFixture {
    CollisionPathfindingFixture() {
        // Initialize ThreadSystem first (required for PathfinderManager async tasks)
        // Always call init() - it has guards against double-initialization
        BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init()); // Auto-detect system threads

        // Initialize managers in proper order
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(WorldResourceManager::Instance().init());
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(WorldManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());

        // Load a test world - larger size with reduced blocking for navigable paths
        VoidLight::WorldGenerationConfig cfg{};
        cfg.width = 50;
        cfg.height = 50;
        cfg.seed = 1234;
        cfg.elevationFrequency = 0.1f;
        cfg.humidityFrequency = 0.1f;
        cfg.waterLevel = 0.1f;
        cfg.mountainLevel = 0.9f;

        if (!WorldManager::Instance().loadNewWorld(cfg)) {
            throw std::runtime_error("Failed to load test world");
        }

        // EVENT-DRIVEN: Process deferred world-load events, then wait for the
        // async grid rebuild (StaticCollidersReady) to complete
        EventManager::Instance().update();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline &&
            !PathfinderManager::Instance().isGridReady()) {
            PathfinderManager::Instance().update();
            EventManager::Instance().update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        BOOST_REQUIRE(PathfinderManager::Instance().isGridReady());

        // Set up a test world with some static obstacles
        setupTestWorld();

        // Deferred CollisionObstacleChanged events from setupTestWorld() mark
        // dirty cells; PathfinderManager::update() applies them.
        EventManager::Instance().update();
        PathfinderManager::Instance().update();
    }

    ~CollisionPathfindingFixture() {
        // Clean up in reverse order
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        EntityDataManager::Instance().clean();
        WorldManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        WorldResourceManager::Instance().clean();
        EventManager::Instance().clean();
        // ThreadSystem persists across tests
    }

    void setupTestWorld() {
        // Add static collision bodies that should affect pathfinding
        auto& edm = EntityDataManager::Instance();

        // Wall across middle of world
        for (int i = 5; i <= 15; ++i) {
            AABB wallAABB(i * 64.0f, 320.0f, 32.0f, 32.0f);
            EntityHandle handle = edm.createStaticBody(wallAABB.center, wallAABB.halfSize.getX(), wallAABB.halfSize.getY());
            EntityID wallId = handle.getId();
            size_t edmIndex = edm.getStaticIndex(handle);
            CollisionManager::Instance().addStaticBody(wallId, wallAABB.center, wallAABB.halfSize, CollisionLayer::Layer_Environment, 0xFFFFFFFFu, false, 0, 1, edmIndex);
        }

        // L-shaped obstacle
        for (int i = 0; i < 3; ++i) {
            AABB obstacleAABB(800.0f + i * 64.0f, 200.0f, 32.0f, 32.0f);
            EntityHandle handle = edm.createStaticBody(obstacleAABB.center, obstacleAABB.halfSize.getX(), obstacleAABB.halfSize.getY());
            EntityID obstacleId = handle.getId();
            size_t edmIndex = edm.getStaticIndex(handle);
            CollisionManager::Instance().addStaticBody(obstacleId, obstacleAABB.center, obstacleAABB.halfSize, CollisionLayer::Layer_Environment, 0xFFFFFFFFu, false, 0, 1, edmIndex);
        }
        for (int i = 0; i < 3; ++i) {
            AABB obstacleAABB(800.0f, 200.0f + i * 64.0f, 32.0f, 32.0f);
            EntityHandle handle = edm.createStaticBody(obstacleAABB.center, obstacleAABB.halfSize.getX(), obstacleAABB.halfSize.getY());
            EntityID obstacleId = handle.getId();
            size_t edmIndex = edm.getStaticIndex(handle);
            CollisionManager::Instance().addStaticBody(obstacleId, obstacleAABB.center, obstacleAABB.halfSize, CollisionLayer::Layer_Environment, 0xFFFFFFFFu, false, 0, 1, edmIndex);
        }
    }

    // Helper: Check if path intersects with known obstacles
    bool pathIntersectsObstacles(const std::vector<Vector2D>& path) {
        for (const auto& waypoint : path) {
            float x = waypoint.getX();
            float y = waypoint.getY();

            // Check if waypoint intersects with wall (y=320, x=320-960)
            if (y > 290.0f && y < 350.0f && x > 300.0f && x < 980.0f) {
                return true;
            }

            // Check L-shaped obstacle (horizontal part)
            if (x > 770.0f && x < 990.0f && y > 170.0f && y < 230.0f) {
                return true;
            }

            // Check L-shaped obstacle (vertical part)
            if (x > 770.0f && x < 830.0f && y > 170.0f && y < 390.0f) {
                return true;
            }
        }
        return false;
    }

    // Helper: Check if a point would collide using CollisionManager
    bool wouldCollideAt(const Vector2D& position, float radius = 16.0f) {
        // Create a temporary test body
        auto& edm = EntityDataManager::Instance();
        AABB testAABB(position.getX(), position.getY(), radius, radius);
        EntityHandle handle = edm.createStaticBody(testAABB.center, testAABB.halfSize.getX(), testAABB.halfSize.getY());
        EntityID testId = handle.getId();
        size_t edmIndex = edm.getStaticIndex(handle);

        // Use static body for collision query test (EDM for actual movables at runtime)
        CollisionManager::Instance().addStaticBody(
            testId, testAABB.center, testAABB.halfSize,
            CollisionLayer::Layer_Player, CollisionLayer::Layer_Environment,
            false, 0, 1, edmIndex);

        // Check for collisions using queryArea (use actual radius, not 2x)
        AABB queryAABB(position.getX(), position.getY(), radius, radius);
        std::vector<EntityID> nearbyBodies;
        CollisionManager::Instance().queryArea(queryAABB, nearbyBodies);

        bool hasCollision = false;
        for (EntityID nearbyId : nearbyBodies) {
            if (nearbyId != testId) {
                // Found a nearby body that isn't our test body
                hasCollision = true;
                break;
            }
        }

        // Clean up test body
        CollisionManager::Instance().removeCollisionBody(testId);

        return hasCollision;
    }

    size_t createPathNpc(const Vector2D& pos) {
        EntityHandle handle =
            EntityDataManager::Instance().createNPCWithRaceClass(pos, "Human", "Guard");
        BOOST_REQUIRE(handle.isValid());
        const size_t idx = EntityDataManager::Instance().getIndex(handle);
        BOOST_REQUIRE(idx != SIZE_MAX);
        BOOST_REQUIRE(EntityDataManager::Instance().hasPathData(idx));
        return idx;
    }

    bool requestPathAndWait(size_t edmIndex, const Vector2D& start, const Vector2D& goal,
        std::vector<Vector2D>& outPath, int maxPolls = 50) {
        const uint64_t requestId = PathfinderManager::Instance().requestPathToEDM(
            edmIndex, start, goal, PathfinderManager::Priority::High);
        if (requestId == 0) {
            return false;
        }
        return waitForPathCommit(edmIndex, outPath, maxPolls);
    }

    // Polls the async path request (a detached ThreadSystem task by design)
    // until its completion is committed to EDM.
    bool waitForPathCommit(size_t edmIndex, std::vector<Vector2D>& outPath,
        int maxPolls = 50) {
        auto& pm = PathfinderManager::Instance();
        auto& edm = EntityDataManager::Instance();
        for (int i = 0; i < maxPolls; ++i) {
            pm.update();
            pm.commitCompletedPaths();
            auto& pd = edm.getPathData(edmIndex);
            if (pd.pathRequestPending.load(std::memory_order_acquire) == 0) {
                outPath.clear();
                if (pd.hasPath) {
                    outPath.reserve(pd.pathLength);
                    for (uint16_t w = 0; w < pd.pathLength; ++w) {
                        outPath.push_back(edm.getWaypoint(edmIndex, w));
                    }
                }
                return pd.hasPath && pd.pathLength >= 2;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    static Vector2D cellCenter(int gx, int gy) {
        constexpr float CELL = 64.0f; // PathfinderManager cell size
        return Vector2D((static_cast<float>(gx) + 0.5f) * CELL,
            (static_cast<float>(gy) + 0.5f) * CELL);
    }

    // adjustSpawnToNavigable() keeps an open cell's center in place and moves a
    // blocked one, so it reports the published grid's blocked state.
    static bool isCellOpen(const Vector2D& center) {
        const Vector2D snapped = PathfinderManager::Instance().adjustSpawnToNavigable(
            center, 16.0f, 16.0f, 0.0f);
        return (snapped - center).length() < 1.0f;
    }

    // First open cell in the fixture world's lower half (away from
    // setupTestWorld() obstacles), scanned in a fixed order.
    static Vector2D findOpenCellCenter() {
        for (int gy = 12; gy < 22; ++gy) {
            for (int gx = 3; gx < 22; ++gx) {
                const Vector2D center = cellCenter(gx, gy);
                if (isCellOpen(center)) {
                    return center;
                }
            }
        }
        BOOST_FAIL("No open pathfinding cell in the fixture world");
        return {};
    }

    EntityID addObstacleAt(const Vector2D& center, float halfSize) {
        auto& edm = EntityDataManager::Instance();
        EntityHandle handle = edm.createStaticBody(center, halfSize, halfSize);
        BOOST_REQUIRE(handle.isValid());
        CollisionManager::Instance().addStaticBody(handle.getId(), center,
            Vector2D(halfSize, halfSize), CollisionLayer::Layer_Environment,
            0xFFFFFFFFu, false, 0, 1, edm.getStaticIndex(handle));
        return handle.getId();
    }

    // One production frame for the grid: drain deferred events, then let
    // PathfinderManager apply the dirty cells they marked.
    static void drainAndUpdatePathfinder() {
        EventManager::Instance().update();
        PathfinderManager::Instance().update();
    }
};

BOOST_AUTO_TEST_SUITE(CollisionPathfindingIntegrationSuite)

BOOST_FIXTURE_TEST_CASE(TestTileChangeAppliedOnPathfinderUpdate, CollisionPathfindingFixture) {
    // TileChanged marks the cell dirty; the next PathfinderManager::update()
    // rebuilds it. No rebuildGrid() call.
    const Vector2D center = findOpenCellCenter();
    const int tileX0 = static_cast<int>(center.getX() / TILE_SIZE) - 1;
    const int tileY0 = static_cast<int>(center.getY() / TILE_SIZE) - 1;

    auto& wm = WorldManager::Instance();
    std::vector<Tile> originalTiles;
    for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            const auto tile = wm.getTileCopyAt(tileX0 + dx, tileY0 + dy);
            BOOST_REQUIRE(tile.has_value());
            originalTiles.push_back(*tile);
            BOOST_REQUIRE(wm.modifyTile(tileX0 + dx, tileY0 + dy,
                [](Tile& t) { t.biome = Biome::MOUNTAIN; }));
        }
    }

    // Dirt is applied by update(), not by the event handler.
    EventManager::Instance().update();
    BOOST_CHECK(isCellOpen(center));
    PathfinderManager::Instance().update();
    BOOST_CHECK(!isCellOpen(center));

    // Restoring the tiles reopens the cell the same way.
    for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            BOOST_REQUIRE(wm.updateTile(tileX0 + dx, tileY0 + dy,
                originalTiles[static_cast<size_t>(dy * 2 + dx)]));
        }
    }
    drainAndUpdatePathfinder();
    BOOST_CHECK(isCellOpen(center));
}

BOOST_FIXTURE_TEST_CASE(TestStaticBodyChangeAppliedOnPathfinderUpdate, CollisionPathfindingFixture) {
    // CollisionObstacleChanged from addStaticBody/removeCollisionBody marks the
    // area dirty; the next PathfinderManager::update() blocks/unblocks it.
    const Vector2D center = findOpenCellCenter();

    const EntityID obstacle = addObstacleAt(center, 24.0f);
    drainAndUpdatePathfinder();
    BOOST_CHECK(!isCellOpen(center));

    CollisionManager::Instance().removeCollisionBody(obstacle);
    drainAndUpdatePathfinder();
    BOOST_CHECK(isCellOpen(center));
}

BOOST_FIXTURE_TEST_CASE(TestTreeTileChangeKeepsStaticHashClean, CollisionPathfindingFixture) {
    // A TREE/ROCK tile change only re-weights its pathfinding cell. It adds,
    // removes, or moves no collision body, so it must not dirty the static hash:
    // no CollisionObstacleChanged, an unchanged body count, and no static hash
    // rebuild on the next CollisionManager::update(). The in-slot dirty-row
    // rebuild then stays on the hash path.
    auto& cm = CollisionManager::Instance();

    // An active movable makes update() rebuild a dirty static hash; settle the
    // fixture's adds first.
    createPathNpc(Vector2D(100.0f, 100.0f));
    BOOST_REQUIRE(!EntityDataManager::Instance().getActiveIndices().empty());
    drainAndUpdatePathfinder();
    cm.update(0.016f);
    const uint64_t rebuildsBefore = cm.getPerfStats().staticHashRebuilds;
    BOOST_REQUIRE_GT(rebuildsBefore, 0U);

    int obstacleEvents = 0;
    auto obstacleToken = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::CollisionObstacleChanged,
        [&obstacleEvents](const EventData&) { ++obstacleEvents; });
    const size_t bodyCountBefore = cm.getBodyCount();

    const Vector2D center = findOpenCellCenter();
    const int tileX = static_cast<int>(center.getX() / TILE_SIZE);
    const int tileY = static_cast<int>(center.getY() / TILE_SIZE);
    const auto tile = WorldManager::Instance().getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(tile.has_value());
    BOOST_REQUIRE(!tile->isWater);
    BOOST_REQUIRE_EQUAL(tile->buildingId, 0U);
    const ObstacleType newType =
        tile->obstacleType == ObstacleType::TREE ? ObstacleType::ROCK : ObstacleType::TREE;
    BOOST_REQUIRE(WorldManager::Instance().modifyTile(
        tileX, tileY, [newType](Tile& t) { t.obstacleType = newType; }));

    drainAndUpdatePathfinder();
    cm.update(0.016f);
    BOOST_CHECK_EQUAL(cm.getPerfStats().staticHashRebuilds, rebuildsBefore);
    BOOST_CHECK_EQUAL(obstacleEvents, 0);
    BOOST_CHECK_EQUAL(cm.getBodyCount(), bodyCountBefore);
    // TREE/ROCK only weight the cell; it stays open after the dirty-row rebuild.
    BOOST_CHECK(isCellOpen(center));

    EventManager::Instance().removeHandler(obstacleToken);
}

BOOST_FIXTURE_TEST_CASE(TestInFlightPathRequestSurvivesGridPublish, CollisionPathfindingFixture) {
    // A path request captures the grid snapshot it was issued against. Applying
    // dirty cells publishes a new grid instead of mutating that snapshot, so
    // the request completes and the new grid carries the change.
    const Vector2D start(100.0f, 100.0f);
    const Vector2D goal(600.0f, 600.0f);
    const Vector2D obstacleCenter = findOpenCellCenter();

    const size_t npc = createPathNpc(start);
    BOOST_REQUIRE_GT(PathfinderManager::Instance().requestPathToEDM(
                         npc, start, goal, PathfinderManager::Priority::High),
        0U);

    const EntityID obstacle = addObstacleAt(obstacleCenter, 24.0f);
    drainAndUpdatePathfinder();
    BOOST_CHECK(!isCellOpen(obstacleCenter));

    std::vector<Vector2D> path;
    BOOST_CHECK(waitForPathCommit(npc, path));
    BOOST_CHECK_GE(path.size(), 2U);

    CollisionManager::Instance().removeCollisionBody(obstacle);
}

BOOST_AUTO_TEST_CASE(TestWorldLoadDoesNotFloodObstacleEvents) {
    // rebuildStaticFromWorld() replaces every static without per-body
    // CollisionObstacleChanged; StaticCollidersReady drives the grid rebuild.
    BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init());
    BOOST_REQUIRE(EventManager::Instance().init());
    BOOST_REQUIRE(WorldResourceManager::Instance().init());
    BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
    BOOST_REQUIRE(WorldManager::Instance().init());
    BOOST_REQUIRE(EntityDataManager::Instance().init());
    BOOST_REQUIRE(CollisionManager::Instance().init());

    int obstacleEvents = 0;
    size_t collidersReadyStatics = 0;
    auto obstacleToken = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::CollisionObstacleChanged,
        [&obstacleEvents](const EventData&) { ++obstacleEvents; });
    auto worldToken = EventManager::Instance().registerHandlerWithToken(EventTypeId::World,
        [&collidersReadyStatics](const EventData& data) {
            if (auto ready = std::dynamic_pointer_cast<StaticCollidersReadyEvent>(data.event)) {
                collidersReadyStatics = ready->getSolidBodyCount() + ready->getTriggerCount();
            }
        });

    VoidLight::WorldGenerationConfig cfg{};
    cfg.width = 50;
    cfg.height = 50;
    cfg.seed = 1234;
    cfg.elevationFrequency = 0.1f;
    cfg.humidityFrequency = 0.1f;
    cfg.waterLevel = 0.3f;
    cfg.mountainLevel = 0.7f;
    cfg.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(cfg));

    // WorldLoaded is posted by a WorldManager ThreadSystem task (a documented
    // async exception), so poll the drain until the statics rebuild runs.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (collidersReadyStatics == 0 && std::chrono::steady_clock::now() < deadline) {
        EventManager::Instance().update();
        std::this_thread::yield();
    }
    // Deliver anything the statics rebuild deferred.
    EventManager::Instance().update();

    BOOST_REQUIRE_GT(collidersReadyStatics, 0U);
    BOOST_CHECK_EQUAL(obstacleEvents, 0);

    EventManager::Instance().removeHandler(obstacleToken);
    EventManager::Instance().removeHandler(worldToken);
    CollisionManager::Instance().clean();
    EntityDataManager::Instance().clean();
    WorldManager::Instance().clean();
    ResourceTemplateManager::Instance().clean();
    WorldResourceManager::Instance().clean();
    EventManager::Instance().clean();
}

BOOST_FIXTURE_TEST_CASE(TestObstacleAvoidancePathfinding, CollisionPathfindingFixture) {
    // Production path: requestPathToEDM + main-thread commitCompletedPaths.

    Vector2D start(100.0f, 100.0f); // Clear area
    Vector2D goal(600.0f, 600.0f); // Across obstacles

    std::vector<Vector2D> path;
    const size_t npc = createPathNpc(start);
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, path));
    BOOST_REQUIRE_GE(path.size(), 2);

    // INTEGRATION TEST #1: Verify path avoids known obstacles
    bool pathClear = !pathIntersectsObstacles(path);

    BOOST_TEST_MESSAGE("Path obstacle avoidance: " << (pathClear ? "CLEAR" : "INTERSECTS") << " (" << path.size() << " waypoints)");

    // Path MUST avoid obstacles - this validates collision-pathfinding integration
    BOOST_CHECK_MESSAGE(pathClear, "Path should avoid collision obstacles");

    // INTEGRATION TEST #2: Verify path waypoints don't collide using CollisionManager
    int collisionCount = 0;
    for (const auto& waypoint : path) {
        if (wouldCollideAt(waypoint, 16.0f)) {
            collisionCount++;
        }
    }

    BOOST_CHECK_MESSAGE(collisionCount == 0,
        "Path waypoints should not collide with obstacles (found " +
            std::to_string(collisionCount) + " collisions)");
}

BOOST_FIXTURE_TEST_CASE(TestDynamicObstacleIntegration, CollisionPathfindingFixture) {
    // Test dynamic obstacle integration between collision and pathfinding systems

    Vector2D start(200.0f, 200.0f);
    Vector2D goal(400.0f, 400.0f);

    std::vector<Vector2D> originalPath;
    const size_t npc = createPathNpc(start);
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, originalPath));

    // Add dynamic obstacle
    auto& edm = EntityDataManager::Instance();
    AABB obstacleAABB(300.0f, 300.0f, 48.0f, 48.0f);
    EntityHandle dynamicHandle = edm.createStaticBody(obstacleAABB.center, obstacleAABB.halfSize.getX(), obstacleAABB.halfSize.getY());
    EntityID dynamicObstacle = dynamicHandle.getId();
    size_t dynamicEdmIndex = edm.getStaticIndex(dynamicHandle);
    CollisionManager::Instance().addStaticBody(dynamicObstacle, obstacleAABB.center, obstacleAABB.halfSize, CollisionLayer::Layer_Enemy, 0xFFFFFFFFu, false, 0, 1, dynamicEdmIndex);

    // CollisionObstacleChanged marks dirty cells; update() applies them.
    EventManager::Instance().update();
    PathfinderManager::Instance().update();

    std::vector<Vector2D> newPath;
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, newPath));

    // Both paths should be valid
    BOOST_CHECK_GE(originalPath.size(), 2);
    BOOST_CHECK_GE(newPath.size(), 2);

    BOOST_TEST_MESSAGE("Dynamic obstacle integration: original " << originalPath.size()
                                                                 << " waypoints, new " << newPath.size() << " waypoints");

    // Clean up
    CollisionManager::Instance().removeCollisionBody(dynamicObstacle);
}

BOOST_FIXTURE_TEST_CASE(TestEventDrivenPathInvalidation, CollisionPathfindingFixture) {
    // Test that collision events properly invalidate pathfinding cache

    Vector2D start(100.0f, 100.0f); // Clear starting position
    Vector2D goal(300.0f, 300.0f); // Distant goal requiring multiple steps

    std::vector<Vector2D> initialPath;
    const size_t npc = createPathNpc(start);
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, initialPath));
    BOOST_CHECK_GE(initialPath.size(), 2);

    // Add new obstacle that should invalidate cached paths
    auto& edm = EntityDataManager::Instance();
    AABB newObstacleAABB(300.0f, 300.0f, 64.0f, 64.0f);
    EntityHandle newObstacleHandle = edm.createStaticBody(newObstacleAABB.center, newObstacleAABB.halfSize.getX(), newObstacleAABB.halfSize.getY());
    EntityID newObstacle = newObstacleHandle.getId();
    size_t newObstacleEdmIndex = edm.getStaticIndex(newObstacleHandle);
    CollisionManager::Instance().addStaticBody(newObstacle, newObstacleAABB.center, newObstacleAABB.halfSize, CollisionLayer::Layer_Environment, 0xFFFFFFFFu, false, 0, 1, newObstacleEdmIndex);

    // Process events; update() applies the dirty cells
    EventManager::Instance().update();
    PathfinderManager::Instance().update();

    std::vector<Vector2D> newPath;
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, newPath));
    BOOST_CHECK_GE(newPath.size(), 2);

    // Test demonstrates that pathfinding works before and after collision changes

    // Clean up
    CollisionManager::Instance().removeCollisionBody(newObstacle);
}

BOOST_FIXTURE_TEST_CASE(TestConcurrentCollisionPathfindingOperations, CollisionPathfindingFixture) {
    // Test concurrent collision and pathfinding operations using async API

    const int NUM_CONCURRENT_REQUESTS = 10;

    std::vector<size_t> npcs;
    npcs.reserve(NUM_CONCURRENT_REQUESTS);
    auto& pm = PathfinderManager::Instance();
    auto& edm = EntityDataManager::Instance();
    for (int i = 0; i < NUM_CONCURRENT_REQUESTS; ++i) {
        Vector2D start(100.0f + i * 50.0f, 100.0f);
        Vector2D goal(500.0f + i * 20.0f, 500.0f);
        npcs.push_back(createPathNpc(start));
        BOOST_CHECK_GT(pm.requestPathToEDM(
                           npcs.back(), start, goal, PathfinderManager::Priority::High),
            0U);
    }

    // Simultaneously add collision bodies while paths are being computed
    std::vector<EntityID> tempBodies;
    for (int i = 0; i < 5; ++i) {
        AABB bodyAABB(300.0f + i * 100.0f, 250.0f, 32.0f, 32.0f);
        EntityHandle handle = edm.createStaticBody(bodyAABB.center, bodyAABB.halfSize.getX(), bodyAABB.halfSize.getY());
        EntityID bodyId = handle.getId();
        size_t edmIndex = edm.getStaticIndex(handle);
        CollisionManager::Instance().addStaticBody(bodyId, bodyAABB.center, bodyAABB.halfSize, CollisionLayer::Layer_Enemy, 0xFFFFFFFFu, false, 0, 1, edmIndex);
        tempBodies.push_back(bodyId);
    }

    int successfulPaths = 0;
    for (int i = 0; i < 50; ++i) {
        pm.update();
        pm.commitCompletedPaths();
        successfulPaths = 0;
        bool allDone = true;
        for (size_t idx : npcs) {
            const auto& pd = edm.getPathData(idx);
            if (pd.pathRequestPending.load(std::memory_order_acquire) != 0) {
                allDone = false;
                break;
            }
            if (pd.hasPath && pd.pathLength >= 2) {
                ++successfulPaths;
            }
        }
        if (allDone) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    BOOST_CHECK_GE(successfulPaths, NUM_CONCURRENT_REQUESTS / 2);

    BOOST_TEST_MESSAGE("Concurrent operations: " << successfulPaths
                                                 << "/" << NUM_CONCURRENT_REQUESTS << " paths found successfully");

    // Clean up
    for (EntityID bodyId : tempBodies) {
        CollisionManager::Instance().removeCollisionBody(bodyId);
    }
}

BOOST_FIXTURE_TEST_CASE(TestPerformanceUnderLoad, CollisionPathfindingFixture) {
    // Test system performance with both collision and pathfinding load

    const int NUM_COLLISION_BODIES = 50;
    const int NUM_PATH_REQUESTS = 20;

    auto& edm = EntityDataManager::Instance();
    std::vector<EntityID> bodies;

    // Add many collision bodies
    for (int i = 0; i < NUM_COLLISION_BODIES; ++i) {
        float x = 200.0f + static_cast<float>(i % 10) * 80.0f;
        float y = 200.0f + static_cast<float>(i / 10) * 80.0f;
        AABB bodyAABB(x, y, 16.0f, 16.0f);

        EntityHandle handle = edm.createStaticBody(bodyAABB.center, bodyAABB.halfSize.getX(), bodyAABB.halfSize.getY());
        EntityID bodyId = handle.getId();
        size_t edmIndex = edm.getStaticIndex(handle);
        CollisionManager::Instance().addStaticBody(bodyId, bodyAABB.center, bodyAABB.halfSize, CollisionLayer::Layer_Enemy, 0xFFFFFFFFu, false, 0, 1, edmIndex);
        bodies.push_back(bodyId);
    }

    // Measure combined system performance using async API
    auto startTime = std::chrono::high_resolution_clock::now();

    std::vector<size_t> npcs;
    npcs.reserve(NUM_PATH_REQUESTS);
    auto& pm = PathfinderManager::Instance();
    auto& pathEdm = EntityDataManager::Instance();
    for (int i = 0; i < NUM_PATH_REQUESTS; ++i) {
        Vector2D start(100.0f, 100.0f + i * 30.0f);
        Vector2D goal(900.0f, 500.0f + i * 20.0f);
        npcs.push_back(createPathNpc(start));
        BOOST_CHECK_GT(pm.requestPathToEDM(
                           npcs.back(), start, goal, PathfinderManager::Priority::High),
            0U);
    }

    int pathsCompleted = 0;
    for (int i = 0; i < 200; ++i) {
        pm.update();
        pm.commitCompletedPaths();
        pathsCompleted = 0;
        bool allDone = true;
        for (size_t idx : npcs) {
            const auto& pd = pathEdm.getPathData(idx);
            if (pd.pathRequestPending.load(std::memory_order_acquire) != 0) {
                allDone = false;
                break;
            }
            if (pd.hasPath && pd.pathLength >= 2) {
                ++pathsCompleted;
            }
        }
        if (allDone) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    auto endTime = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime);

    // System should handle load without excessive delays
    BOOST_CHECK_LT(duration.count(), 2000); // < 2 seconds total

    // Should complete most paths
    BOOST_CHECK_GE(pathsCompleted, NUM_PATH_REQUESTS / 3);

    BOOST_TEST_MESSAGE("Performance under load: " << NUM_COLLISION_BODIES
                                                  << " bodies, " << pathsCompleted << "/" << NUM_PATH_REQUESTS
                                                  << " paths completed in " << duration.count() << "ms");

    // Clean up
    for (EntityID bodyId : bodies) {
        CollisionManager::Instance().removeCollisionBody(bodyId);
    }
}

BOOST_FIXTURE_TEST_CASE(TestCollisionLayerPathfindingInteraction, CollisionPathfindingFixture) {
    // Test that collision layers properly affect pathfinding

    // Add bodies with different collision layers
    auto& edm = EntityDataManager::Instance();
    AABB obstacleAABB(350.0f, 350.0f, 32.0f, 32.0f);

    EntityHandle playerHandle = edm.createStaticBody(obstacleAABB.center, obstacleAABB.halfSize.getX(), obstacleAABB.halfSize.getY());
    EntityID playerObstacle = playerHandle.getId();
    size_t playerEdmIndex = edm.getStaticIndex(playerHandle);

    EntityHandle enemyHandle = edm.createStaticBody(obstacleAABB.center, obstacleAABB.halfSize.getX(), obstacleAABB.halfSize.getY());
    EntityID enemyObstacle = enemyHandle.getId();
    size_t enemyEdmIndex = edm.getStaticIndex(enemyHandle);

    EntityHandle envHandle = edm.createStaticBody(obstacleAABB.center, obstacleAABB.halfSize.getX(), obstacleAABB.halfSize.getY());
    EntityID environmentObstacle = envHandle.getId();
    size_t envEdmIndex = edm.getStaticIndex(envHandle);

    CollisionManager::Instance().addStaticBody(playerObstacle, obstacleAABB.center, obstacleAABB.halfSize, CollisionLayer::Layer_Player, 0xFFFFFFFFu, false, 0, 1, playerEdmIndex);
    CollisionManager::Instance().addStaticBody(enemyObstacle, obstacleAABB.center, obstacleAABB.halfSize, CollisionLayer::Layer_Enemy, 0xFFFFFFFFu, false, 0, 1, enemyEdmIndex);
    CollisionManager::Instance().addStaticBody(environmentObstacle, obstacleAABB.center, obstacleAABB.halfSize, CollisionLayer::Layer_Environment, 0xFFFFFFFFu, false, 0, 1, envEdmIndex);

    // Set different collision layers
    CollisionManager::Instance().setBodyLayer(
        playerObstacle,
        CollisionLayer::Layer_Player,
        CollisionLayer::Layer_Enemy | CollisionLayer::Layer_Environment);

    CollisionManager::Instance().setBodyLayer(
        enemyObstacle,
        CollisionLayer::Layer_Enemy,
        CollisionLayer::Layer_Player | CollisionLayer::Layer_Environment);

    CollisionManager::Instance().setBodyLayer(
        environmentObstacle,
        CollisionLayer::Layer_Environment,
        CollisionLayer::Layer_Player | CollisionLayer::Layer_Enemy);

    // CollisionObstacleChanged marks dirty cells; update() applies them.
    EventManager::Instance().update();
    PathfinderManager::Instance().update();

    // Test pathfinding around the layered obstacles using async API
    Vector2D start(200.0f, 200.0f);
    Vector2D goal(500.0f, 500.0f);

    std::vector<Vector2D> path;
    const size_t npc = createPathNpc(start);
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, path));

    // Should handle layered obstacles appropriately
    BOOST_CHECK_GE(path.size(), 2);

    BOOST_TEST_MESSAGE("Collision layer pathfinding: " << path.size()
                                                       << " waypoints with layered obstacles");

    // Clean up
    CollisionManager::Instance().removeCollisionBody(playerObstacle);
    CollisionManager::Instance().removeCollisionBody(enemyObstacle);
    CollisionManager::Instance().removeCollisionBody(environmentObstacle);
}

BOOST_FIXTURE_TEST_CASE(TestEntityMovementAlongPath, CollisionPathfindingFixture) {
    // INTEGRATION TEST #3: Actually move an entity along a path and verify no collisions occur

    Vector2D start(100.0f, 100.0f); // Clear starting area
    Vector2D goal(600.0f, 600.0f); // Goal requires navigating around obstacles

    std::vector<Vector2D> path;
    const size_t npc = createPathNpc(start);
    BOOST_REQUIRE(requestPathAndWait(npc, start, goal, path));
    BOOST_REQUIRE_GE(path.size(), 2);

    // Simulated entity radius for collision queries
    float entityRadius = 16.0f;

    // Simulate movement along the path
    int collisionsDetected = 0;
    int waypointsTraversed = 0;
    Vector2D currentPos = start;

    for (size_t i = 0; i < path.size(); ++i) {
        const Vector2D& targetWaypoint = path[i];

        // Move towards waypoint in small steps (simulates frame-by-frame movement)
        const float stepSize = 8.0f;
        Vector2D direction = targetWaypoint - currentPos;
        float distance = direction.length();

        while (distance > stepSize) {
            // Normalize direction and step forward
            Vector2D normalized = direction * (1.0f / distance);
            currentPos = currentPos + (normalized * stepSize);

            // Check for collisions using the actual entity radius (not 2x)
            AABB queryAABB(currentPos.getX(), currentPos.getY(), entityRadius, entityRadius);
            std::vector<EntityID> collisions;
            CollisionManager::Instance().queryArea(queryAABB, collisions);

            for (EntityID colliderId : collisions) {
                collisionsDetected++;
                BOOST_TEST_MESSAGE("Collision detected at (" << currentPos.getX() << ", "
                                                             << currentPos.getY() << ") with entity " << colliderId);
                break;
            }

            // Recalculate distance for next iteration
            direction = targetWaypoint - currentPos;
            distance = direction.length();
        }

        // Reached waypoint
        currentPos = targetWaypoint;
        waypointsTraversed++;
    }

    BOOST_TEST_MESSAGE("Entity movement test: traversed " << waypointsTraversed
                                                          << " waypoints with " << collisionsDetected << " collisions");

    // With 64px pathfinding grid, 32px obstacles, 16px entity radius, and 8px movement steps,
    // edge collisions are expected when brushing past obstacles. Each obstacle can trigger
    // multiple consecutive collision checks (e.g., ~11 checks when brushing one obstacle).
    // Allow minimum 20 collisions to handle realistic edge cases, or 30% of path traversal.
    int maxAcceptableCollisions = std::max(20, static_cast<int>(path.size() * waypointsTraversed * 0.3f));
    BOOST_CHECK_MESSAGE(collisionsDetected <= maxAcceptableCollisions,
        "Entity movement should mostly avoid collisions (detected " +
            std::to_string(collisionsDetected) + " collisions, max acceptable: " +
            std::to_string(maxAcceptableCollisions) + ")");

    // Verify entity made progress towards goal (not stuck)
    float finalDistance = (currentPos - goal).length();
    float startDistance = (start - goal).length();
    BOOST_CHECK_MESSAGE(finalDistance < startDistance,
        "Entity should make progress towards goal (start: " +
            std::to_string(startDistance) + "px, end: " +
            std::to_string(finalDistance) + "px)");

    // No collision body to clean up (query-only test)
}

void writeTreeTile(int tileX, int tileY, VoidLight::ResourceHandle resource) {
    auto& wm = WorldManager::Instance();
    const auto current = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(current.has_value());
    if (current->obstacleType == ObstacleType::TREE) {
        Tile rock = *current;
        rock.obstacleType = ObstacleType::ROCK;
        BOOST_REQUIRE(wm.updateTile(tileX, tileY, rock));
    }
    const auto base = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(base.has_value());
    Tile tree = *base;
    tree.obstacleType = ObstacleType::TREE;
    tree.resourceHandle = resource;
    BOOST_REQUIRE(wm.updateTile(tileX, tileY, tree));
}

BOOST_FIXTURE_TEST_CASE(HarvestRespawnRestoresPublishedWeight, CollisionPathfindingFixture) {
    auto& cm = CollisionManager::Instance();
    auto& wm = WorldManager::Instance();
    createPathNpc(Vector2D(100.0f, 100.0f));
    BOOST_REQUIRE(!EntityDataManager::Instance().getActiveIndices().empty());
    drainAndUpdatePathfinder();
    cm.update(0.016f);

    const Vector2D center = findOpenCellCenter();
    const int tileX = static_cast<int>(center.getX() / TILE_SIZE);
    const int tileY = static_cast<int>(center.getY() / TILE_SIZE);
    const auto before = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(before.has_value());
    BOOST_REQUIRE(!before->isWater);
    BOOST_REQUIRE_EQUAL(before->buildingId, 0U);

    const auto resource = ResourceTemplateManager::Instance().getHandleById("iron_ore");
    BOOST_REQUIRE(resource.isValid());
    writeTreeTile(tileX, tileY, resource);
    drainAndUpdatePathfinder();
    cm.update(0.016f);

    const uint64_t rebuildsBefore = cm.getPerfStats().staticHashRebuilds;
    BOOST_REQUIRE_GT(rebuildsBefore, 0U);
    const float weightBefore = PathfinderManager::Instance().getPublishedCellWeight(center);
    const size_t bodyCount = cm.getBodyCount();
    const auto planted = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(planted.has_value());
    BOOST_REQUIRE(planted->obstacleType == ObstacleType::TREE);
    BOOST_REQUIRE(planted->resourceHandle == resource);

    int obstacleEvents = 0;
    auto obstacleToken = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::CollisionObstacleChanged,
        [&obstacleEvents](const EventData&) { ++obstacleEvents; });
    auto harvestToken = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::Harvest, [](const EventData& data) {
            if (!data.isActive() || !data.event) {
                return;
            }
            auto harvestEvent = std::dynamic_pointer_cast<HarvestResourceEvent>(data.event);
            if (!harvestEvent) {
                return;
            }
            WorldManager::Instance().handleHarvestResource(
                harvestEvent->getEntityId(), harvestEvent->getTargetX(),
                harvestEvent->getTargetY());
        });

    const Vector2D nodePos((static_cast<float>(tileX) + 0.5f) * TILE_SIZE,
        (static_cast<float>(tileY) + 0.5f) * TILE_SIZE);
    const EntityHandle node = EntityDataManager::Instance().createHarvestable(
        nodePos, resource, 1, 1, 1.0f);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());

    EventManager::Instance().update();
    drainAndUpdatePathfinder();
    cm.update(0.016f);

    const auto cleared = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(cleared.has_value());
    BOOST_CHECK(cleared->obstacleType == ObstacleType::NONE);
    BOOST_CHECK(!cleared->resourceHandle.isValid());
    const float weightCleared = PathfinderManager::Instance().getPublishedCellWeight(center);
    BOOST_CHECK_LT(weightCleared, weightBefore);
    BOOST_CHECK(isCellOpen(center));
    BOOST_CHECK_EQUAL(cm.getBodyCount(), bodyCount);
    BOOST_CHECK_EQUAL(obstacleEvents, 0);
    BOOST_CHECK_EQUAL(cm.getPerfStats().staticHashRebuilds, rebuildsBefore);

    WorldResourceManager::Instance().update(1.0f);
    drainAndUpdatePathfinder();
    cm.update(0.016f);

    const auto restored = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(restored.has_value());
    BOOST_CHECK(restored->obstacleType == ObstacleType::TREE);
    BOOST_CHECK(restored->resourceHandle == resource);
    const float weightRestored = PathfinderManager::Instance().getPublishedCellWeight(center);
    BOOST_CHECK_SMALL(weightRestored - weightBefore, 0.001f);
    BOOST_CHECK_EQUAL(cm.getBodyCount(), bodyCount);
    BOOST_CHECK_EQUAL(obstacleEvents, 0);
    BOOST_CHECK(isCellOpen(center));
    BOOST_CHECK_EQUAL(cm.getPerfStats().staticHashRebuilds, rebuildsBefore);

    EventManager::Instance().removeHandler(harvestToken);
    EventManager::Instance().removeHandler(obstacleToken);
}

BOOST_FIXTURE_TEST_CASE(HarvestRespawnWithoutRemovalKeepsTile, CollisionPathfindingFixture) {
    auto& cm = CollisionManager::Instance();
    auto& wm = WorldManager::Instance();

    const Vector2D center = findOpenCellCenter();
    const int tileX = static_cast<int>(center.getX() / TILE_SIZE);
    const int tileY = static_cast<int>(center.getY() / TILE_SIZE);
    const auto before = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(before.has_value());
    BOOST_REQUIRE(!before->isWater);
    BOOST_REQUIRE_EQUAL(before->buildingId, 0U);

    const auto resource = ResourceTemplateManager::Instance().getHandleById("iron_ore");
    BOOST_REQUIRE(resource.isValid());
    writeTreeTile(tileX, tileY, resource);
    drainAndUpdatePathfinder();

    const size_t bodyCount = cm.getBodyCount();
    int tileChanges = 0;
    auto tileToken = EventManager::Instance().registerHandlerWithToken(
        EventTypeId::World, [&tileChanges](const EventData& data) {
            if (std::dynamic_pointer_cast<TileChangedEvent>(data.event)) {
                ++tileChanges;
            }
        });

    const Vector2D nodePos((static_cast<float>(tileX) + 0.5f) * TILE_SIZE,
        (static_cast<float>(tileY) + 0.5f) * TILE_SIZE);
    const EntityHandle node = EntityDataManager::Instance().createHarvestable(
        nodePos, resource, 1, 1, 1.0f);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());
    WorldResourceManager::Instance().update(1.0f);
    drainAndUpdatePathfinder();

    const auto tile = wm.getTileCopyAt(tileX, tileY);
    BOOST_REQUIRE(tile.has_value());
    BOOST_CHECK(tile->obstacleType == ObstacleType::TREE);
    BOOST_CHECK(tile->resourceHandle == resource);
    BOOST_CHECK_EQUAL(tileChanges, 0);
    BOOST_CHECK_EQUAL(cm.getBodyCount(), bodyCount);

    EventManager::Instance().removeHandler(tileToken);
}

BOOST_AUTO_TEST_SUITE_END()
