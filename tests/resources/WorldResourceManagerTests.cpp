/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE WorldResourceManagerTests
#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "core/ThreadSystem.hpp"
#include "entities/Resource.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/Season.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/HarvestCommit.hpp"
#include "world/HarvestRespawn.hpp"
#include "world/WorldData.hpp"

// Helper function to find resource handle by name
VoidLight::ResourceHandle
findResourceByName(ResourceTemplateManager* manager, const std::string& name) {
    for (int cat = 0; cat < static_cast<int>(ResourceCategory::COUNT); ++cat) {
        auto resources =
            manager->getResourcesByCategory(static_cast<ResourceCategory>(cat));
        for (const auto& resource : resources) {
            if (resource && resource->getName() == name) {
                return resource->getHandle();
            }
        }
    }
    return VoidLight::ResourceHandle(); // Invalid handle
}

// Helper function to get or load resource by name
VoidLight::ResourceHandle
getOrLoadResourceByName(ResourceTemplateManager* manager,
    const std::string& name) {
    auto handle = findResourceByName(manager, name);
    if (handle.isValid()) {
        return handle;
    }

    BOOST_REQUIRE(manager->loadResourcesFromJson("res/data/materials.json"));

    handle = findResourceByName(manager, name);
    return handle;
}

class WorldResourceManagerTestFixture {
public:
    WorldResourceManagerTestFixture() {
        // Initialize ThreadSystem first for threading tests
        threadSystem = &VoidLight::ThreadSystem::Instance();
        if (threadSystem->isShutdown() || threadSystem->getThreadCount() == 0) {
            bool initSuccess = threadSystem->init();
            if (!initSuccess && threadSystem->getThreadCount() == 0) {
                throw std::runtime_error("Failed to initialize ThreadSystem for threading tests");
            }
        }

        // Initialize ResourceTemplateManager singleton first (required for EDM)
        templateManager = &ResourceTemplateManager::Instance();
        BOOST_REQUIRE(templateManager != nullptr);
        bool templateInitialized = templateManager->init();
        BOOST_REQUIRE(templateInitialized);

        // Initialize EntityDataManager for inventory operations
        entityDataManager = &EntityDataManager::Instance();
        BOOST_REQUIRE(entityDataManager != nullptr);
        bool edmInitialized = entityDataManager->init();
        BOOST_REQUIRE(edmInitialized);

        // Initialize WorldResourceManager singleton
        worldManager = &WorldResourceManager::Instance();
        BOOST_REQUIRE(worldManager != nullptr);
        bool worldInitialized = worldManager->init();
        BOOST_REQUIRE(worldInitialized);

        // Get common resource handles for tests
        goldHandle = getOrLoadResourceByName(templateManager, "Platinum Coins");
        potionHandle = getOrLoadResourceByName(templateManager, "Super Health Potion");
        oreHandle = getOrLoadResourceByName(templateManager, "Mithril Ore");
        swordHandle = getOrLoadResourceByName(templateManager, "Magic Sword");
    }

    ~WorldResourceManagerTestFixture() {
        worldManager->clean();
        entityDataManager->clean();
        templateManager->clean();
    }

protected:
    ResourceTemplateManager* templateManager;
    EntityDataManager* entityDataManager;
    WorldResourceManager* worldManager;
    VoidLight::ThreadSystem* threadSystem;

    // Common resource handles
    VoidLight::ResourceHandle goldHandle;
    VoidLight::ResourceHandle potionHandle;
    VoidLight::ResourceHandle oreHandle;
    VoidLight::ResourceHandle swordHandle;
};

BOOST_FIXTURE_TEST_SUITE(WorldResourceManagerTestSuite,
    WorldResourceManagerTestFixture)

//==============================================================================
// Singleton and Initialization Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestSingletonPattern) {
    WorldResourceManager* instance1 = &WorldResourceManager::Instance();
    WorldResourceManager* instance2 = &WorldResourceManager::Instance();

    BOOST_CHECK(instance1 == instance2);
    BOOST_CHECK(instance1 == worldManager);
}

BOOST_AUTO_TEST_CASE(TestInitialization) {
    BOOST_CHECK(worldManager->isInitialized());

    // Test that we start with a default world
    auto worlds = worldManager->getWorldIds();
    BOOST_CHECK_EQUAL(worlds.size(), 1);
    BOOST_CHECK(worldManager->hasWorld("default"));
}

//==============================================================================
// World Creation and Removal Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestWorldCreationAndRemoval) {
    const std::string worldId = "test_world";

    // Test world creation
    bool created = worldManager->createWorld(worldId);
    BOOST_CHECK(created);
    BOOST_CHECK(worldManager->hasWorld(worldId));

    // Test that creating the same world again fails
    bool createdAgain = worldManager->createWorld(worldId);
    BOOST_CHECK(!createdAgain);

    // Test getting all worlds (should include default + test_world)
    auto worlds = worldManager->getWorldIds();
    BOOST_CHECK_EQUAL(worlds.size(), 2);
    BOOST_CHECK(std::find(worlds.begin(), worlds.end(), worldId) != worlds.end());
    BOOST_CHECK(std::find(worlds.begin(), worlds.end(), "default") != worlds.end());

    // Test world removal
    bool removed = worldManager->removeWorld(worldId);
    BOOST_CHECK(removed);
    BOOST_CHECK(!worldManager->hasWorld(worldId));

    // Test that removing a non-existent world fails
    bool removedAgain = worldManager->removeWorld(worldId);
    BOOST_CHECK(!removedAgain);

    // Test that we're back to just default world
    worlds = worldManager->getWorldIds();
    BOOST_CHECK_EQUAL(worlds.size(), 1);
    BOOST_CHECK(std::find(worlds.begin(), worlds.end(), "default") != worlds.end());
}

BOOST_AUTO_TEST_CASE(TestRemoveWorldClearsSpatialIndices) {
    const std::string worldId = "spatial_cleanup_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(goldHandle.isValid());
    BOOST_REQUIRE(oreHandle.isValid());

    EntityHandle droppedItem = entityDataManager->createDroppedItem(
        Vector2D(64.0f, 64.0f), goldHandle, 3, worldId);
    EntityHandle harvestable = entityDataManager->createHarvestable(
        Vector2D(96.0f, 64.0f), oreHandle, 1, 2, 30.0f, worldId);
    EntityHandle container = entityDataManager->createContainer(
        Vector2D(128.0f, 64.0f), ContainerType::Chest, 8, 0, worldId);
    BOOST_REQUIRE(droppedItem.isValid());
    BOOST_REQUIRE(harvestable.isValid());
    BOOST_REQUIRE(container.isValid());

    std::vector<size_t> indices;
    BOOST_CHECK_GT(worldManager->queryDroppedItemsInRadius(Vector2D(64.0f, 64.0f), 32.0f, indices), 0);
    BOOST_CHECK_GT(worldManager->queryHarvestablesInRadius(Vector2D(96.0f, 64.0f), 32.0f, indices), 0);
    BOOST_CHECK_GT(worldManager->queryContainersInRadius(Vector2D(128.0f, 64.0f), 32.0f, indices), 0);

    BOOST_REQUIRE(worldManager->removeWorld(worldId));

    BOOST_CHECK(worldManager->getActiveWorld().empty());
    BOOST_CHECK_EQUAL(worldManager->queryDroppedItemsInRadius(Vector2D(64.0f, 64.0f), 32.0f, indices), 0);
    BOOST_CHECK(indices.empty());
    indices.push_back(999);
    BOOST_CHECK_EQUAL(worldManager->queryHarvestablesInRadius(Vector2D(96.0f, 64.0f), 32.0f, indices), 0);
    BOOST_CHECK(indices.empty());
    indices.push_back(999);
    BOOST_CHECK_EQUAL(worldManager->queryContainersInRadius(Vector2D(128.0f, 64.0f), 32.0f, indices), 0);
    BOOST_CHECK(indices.empty());
}

BOOST_AUTO_TEST_CASE(TestDestroyContainerUnregistersInventory) {
    const std::string worldId = "container_inventory_cleanup_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);

    EntityHandle container = entityDataManager->createContainer(
        Vector2D(128.0f, 64.0f), ContainerType::Chest, 8, 0, worldId);
    BOOST_REQUIRE(container.isValid());

    std::vector<size_t> containerIndices;
    BOOST_REQUIRE_EQUAL(
        worldManager->queryContainersInRadius(Vector2D(128.0f, 64.0f), 32.0f, containerIndices),
        1);
    const size_t staticIndex = containerIndices.front();
    BOOST_REQUIRE_NE(staticIndex, SIZE_MAX);
    const auto& hot = entityDataManager->getStaticHotDataByIndex(staticIndex);
    const uint32_t inventoryIndex =
        entityDataManager->getContainerData(hot.typeLocalIndex).inventoryIndex;
    BOOST_REQUIRE_NE(inventoryIndex, INVALID_INVENTORY_INDEX);
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 1);

    entityDataManager->destroyEntity(container);

    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 0);
    BOOST_CHECK(!entityDataManager->isValidInventoryIndex(inventoryIndex));
}

//==============================================================================
// Inventory Registration Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestInventoryRegistration) {
    const std::string worldId = "inventory_test_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(goldHandle.isValid());

    // Create an EDM inventory
    uint32_t inventoryIndex = entityDataManager->createInventory(20, true);
    BOOST_REQUIRE(inventoryIndex != INVALID_INVENTORY_INDEX);

    // Register it with the world
    worldManager->registerInventory(inventoryIndex, worldId);
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 1);

    // Add resources to the inventory via EDM
    bool added = entityDataManager->addToInventory(inventoryIndex, goldHandle, 100);
    BOOST_CHECK(added);

    // Query via WorldResourceManager - should see the resources
    auto total = worldManager->queryInventoryTotal(worldId, goldHandle);
    BOOST_CHECK_EQUAL(total, 100);

    // Unregister inventory
    worldManager->unregisterInventory(inventoryIndex);
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 0);

    // Query should return 0 now (inventory unregistered)
    total = worldManager->queryInventoryTotal(worldId, goldHandle);
    BOOST_CHECK_EQUAL(total, 0);

    // Cleanup
    entityDataManager->destroyInventory(inventoryIndex);
    worldManager->removeWorld(worldId);
}

BOOST_AUTO_TEST_CASE(TestMultipleInventoriesInWorld) {
    const std::string worldId = "multi_inventory_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(goldHandle.isValid());
    BOOST_REQUIRE(oreHandle.isValid());

    // Create multiple inventories
    uint32_t inv1 = entityDataManager->createInventory(10, true);
    uint32_t inv2 = entityDataManager->createInventory(10, true);
    uint32_t inv3 = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(inv1 != INVALID_INVENTORY_INDEX && inv2 != INVALID_INVENTORY_INDEX && inv3 != INVALID_INVENTORY_INDEX);

    // Register all with the world
    worldManager->registerInventory(inv1, worldId);
    worldManager->registerInventory(inv2, worldId);
    worldManager->registerInventory(inv3, worldId);
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 3);

    // Add different amounts to each inventory
    entityDataManager->addToInventory(inv1, goldHandle, 100);
    entityDataManager->addToInventory(inv2, goldHandle, 200);
    entityDataManager->addToInventory(inv3, goldHandle, 300);
    entityDataManager->addToInventory(inv1, oreHandle, 50);

    // Query totals
    auto goldTotal = worldManager->queryInventoryTotal(worldId, goldHandle);
    BOOST_CHECK_EQUAL(goldTotal, 600); // 100 + 200 + 300

    auto oreTotal = worldManager->queryInventoryTotal(worldId, oreHandle);
    BOOST_CHECK_EQUAL(oreTotal, 50);

    // Get all world resources
    auto allResources = worldManager->getWorldResources(worldId);
    BOOST_CHECK(allResources.find(goldHandle) != allResources.end());
    BOOST_CHECK_EQUAL(allResources[goldHandle], 600);

    // Cleanup
    entityDataManager->destroyInventory(inv1);
    entityDataManager->destroyInventory(inv2);
    entityDataManager->destroyInventory(inv3);
    worldManager->removeWorld(worldId);
}

//==============================================================================
// Harvestable Registration Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestHarvestableRegistration) {
    const std::string worldId = "harvestable_test_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(oreHandle.isValid());

    // Create a harvestable via EDM
    Vector2D pos(100.0f, 100.0f);
    EntityHandle harvestableHandle = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 5, 60.0f); // yields 1-5, respawns in 60s
    BOOST_REQUIRE(harvestableHandle.isValid());

    size_t edmIndex = entityDataManager->getIndex(harvestableHandle);
    BOOST_REQUIRE(edmIndex != SIZE_MAX);

    // Register with world
    worldManager->registerHarvestable(edmIndex, pos, worldId);
    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(worldId), 1);

    // Query harvestable total (should return yieldMax for non-depleted)
    auto total = worldManager->queryHarvestableTotal(worldId, oreHandle);
    BOOST_CHECK_GE(total, 1); // At least yieldMax

    // Unregister
    worldManager->unregisterHarvestable(edmIndex);
    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(worldId), 0);

    // Cleanup
    entityDataManager->destroyEntity(harvestableHandle);
    worldManager->removeWorld(worldId);
}

BOOST_AUTO_TEST_CASE(TestCombinedInventoryAndHarvestableQuery) {
    const std::string worldId = "combined_query_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(oreHandle.isValid());

    // Create inventory with ore
    uint32_t invIndex = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);
    worldManager->registerInventory(invIndex, worldId);
    entityDataManager->addToInventory(invIndex, oreHandle, 100);

    // Create harvestable with ore yield
    Vector2D pos(100.0f, 100.0f);
    EntityHandle harvHandle = entityDataManager->createHarvestable(
        pos, oreHandle, 5, 10, 60.0f);
    BOOST_REQUIRE(harvHandle.isValid());
    size_t harvIndex = entityDataManager->getIndex(harvHandle);
    worldManager->registerHarvestable(harvIndex, pos, worldId);

    // Query inventory total only
    auto invTotal = worldManager->queryInventoryTotal(worldId, oreHandle);
    BOOST_CHECK_EQUAL(invTotal, 100);

    // Query harvestable total only
    auto harvTotal = worldManager->queryHarvestableTotal(worldId, oreHandle);
    BOOST_CHECK_GE(harvTotal, 5); // At least yieldMax

    // Query combined world total
    auto worldTotal = worldManager->queryWorldTotal(worldId, oreHandle);
    BOOST_CHECK_GE(worldTotal, invTotal + harvTotal);

    // Cleanup
    entityDataManager->destroyInventory(invIndex);
    entityDataManager->destroyEntity(harvHandle);
    worldManager->removeWorld(worldId);
}

//==============================================================================
// Query Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestQueryNonexistentWorld) {
    // Query a world that doesn't exist
    auto total = worldManager->queryInventoryTotal("nonexistent_world", goldHandle);
    BOOST_CHECK_EQUAL(total, 0);

    auto harvTotal = worldManager->queryHarvestableTotal("nonexistent_world", goldHandle);
    BOOST_CHECK_EQUAL(harvTotal, 0);

    auto worldTotal = worldManager->queryWorldTotal("nonexistent_world", goldHandle);
    BOOST_CHECK_EQUAL(worldTotal, 0);
}

BOOST_AUTO_TEST_CASE(TestQueryInvalidResourceHandle) {
    const std::string worldId = "default";
    VoidLight::ResourceHandle invalidHandle;

    auto total = worldManager->queryInventoryTotal(worldId, invalidHandle);
    BOOST_CHECK_EQUAL(total, 0);
}

BOOST_AUTO_TEST_CASE(TestHasResource) {
    const std::string worldId = "has_resource_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(goldHandle.isValid());

    // Create inventory
    uint32_t invIndex = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);
    worldManager->registerInventory(invIndex, worldId);

    // Add resources
    entityDataManager->addToInventory(invIndex, goldHandle, 50);

    // Test hasResource
    BOOST_CHECK(worldManager->hasResource(worldId, goldHandle, 1));
    BOOST_CHECK(worldManager->hasResource(worldId, goldHandle, 50));
    BOOST_CHECK(!worldManager->hasResource(worldId, goldHandle, 100));
    BOOST_CHECK(!worldManager->hasResource(worldId, potionHandle, 1));

    // Cleanup
    entityDataManager->destroyInventory(invIndex);
    worldManager->removeWorld(worldId);
}

//==============================================================================
// Multiple World Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestMultipleWorlds) {
    std::vector<std::string> worldIds = {"world1", "world2", "world3"};
    BOOST_REQUIRE(goldHandle.isValid());

    // Create multiple worlds
    for (const auto& worldId : worldIds) {
        BOOST_REQUIRE(worldManager->createWorld(worldId));
    }

    // Create inventories for each world
    std::vector<uint32_t> inventories;
    for (size_t i = 0; i < worldIds.size(); ++i) {
        uint32_t invIndex = entityDataManager->createInventory(10, true);
        BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);
        worldManager->registerInventory(invIndex, worldIds[i]);
        inventories.push_back(invIndex);

        // Add different amounts to each world
        int64_t amount = (i + 1) * 100; // 100, 200, 300
        entityDataManager->addToInventory(invIndex, goldHandle, static_cast<int>(amount));
    }

    // Verify each world has the correct amount
    for (size_t i = 0; i < worldIds.size(); ++i) {
        int64_t expected = (i + 1) * 100;
        int64_t actual = worldManager->queryInventoryTotal(worldIds[i], goldHandle);
        BOOST_CHECK_EQUAL(actual, expected);
    }

    // Cleanup
    for (auto invIndex : inventories) {
        entityDataManager->destroyInventory(invIndex);
    }
    for (const auto& worldId : worldIds) {
        worldManager->removeWorld(worldId);
    }
}

BOOST_AUTO_TEST_CASE(TestWorldIsolation) {
    const std::string world1 = "world1";
    const std::string world2 = "world2";
    BOOST_REQUIRE(goldHandle.isValid());

    BOOST_REQUIRE(worldManager->createWorld(world1));
    BOOST_REQUIRE(worldManager->createWorld(world2));

    // Create inventories for each world
    uint32_t inv1 = entityDataManager->createInventory(10, true);
    uint32_t inv2 = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(inv1 != INVALID_INVENTORY_INDEX && inv2 != INVALID_INVENTORY_INDEX);

    worldManager->registerInventory(inv1, world1);
    worldManager->registerInventory(inv2, world2);

    // Add different amounts
    // Note: EDM uses hardcoded maxStack=99, so 10 slots * 99 = 990 max capacity
    entityDataManager->addToInventory(inv1, goldHandle, 100);
    entityDataManager->addToInventory(inv2, goldHandle, 500);

    // Verify isolation
    BOOST_CHECK_EQUAL(worldManager->queryInventoryTotal(world1, goldHandle), 100);
    BOOST_CHECK_EQUAL(worldManager->queryInventoryTotal(world2, goldHandle), 500);

    // Modify one world (add 500 more, staying within capacity limits)
    entityDataManager->addToInventory(inv1, goldHandle, 500);

    BOOST_CHECK_EQUAL(worldManager->queryInventoryTotal(world1, goldHandle), 600);
    BOOST_CHECK_EQUAL(worldManager->queryInventoryTotal(world2, goldHandle), 500); // Unchanged

    // Cleanup
    entityDataManager->destroyInventory(inv1);
    entityDataManager->destroyInventory(inv2);
    worldManager->removeWorld(world1);
    worldManager->removeWorld(world2);
}

//==============================================================================
// Statistics Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestStatistics) {
    const std::string worldId = "stats_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));

    // Reset stats for this test
    worldManager->resetStats();

    // Create and register inventory
    uint32_t invIndex = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);
    worldManager->registerInventory(invIndex, worldId);

    // Perform some queries and verify they return valid results
    auto goldQty = worldManager->queryInventoryTotal(worldId, goldHandle);
    auto oreQty = worldManager->queryInventoryTotal(worldId, oreHandle);
    auto potionQty = worldManager->queryWorldTotal(worldId, potionHandle);

    BOOST_CHECK_GE(goldQty, 0);
    BOOST_CHECK_GE(oreQty, 0);
    BOOST_CHECK_GE(potionQty, 0);

    // Check stats
    auto stats = worldManager->getStats();
    BOOST_CHECK_GE(stats.queryCount.load(), 3);
    BOOST_CHECK_GE(stats.inventoriesRegistered.load(), 1);

    // Reset stats
    worldManager->resetStats();
    auto resetStats = worldManager->getStats();
    BOOST_CHECK_EQUAL(resetStats.queryCount.load(), 0);

    // Cleanup
    entityDataManager->destroyInventory(invIndex);
    worldManager->removeWorld(worldId);
}

//==============================================================================
// Thread Safety Tests
//==============================================================================

BOOST_AUTO_TEST_CASE(TestConcurrentInventoryOperations) {
    const int NUM_THREADS = 5;
    const int OPERATIONS_PER_THREAD = 50;
    const std::string worldId = "concurrent_test_world";

    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(goldHandle.isValid());

    // Create initial inventory
    uint32_t invIndex = entityDataManager->createInventory(100, true);
    BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);
    worldManager->registerInventory(invIndex, worldId);

    std::atomic<int> successfulAdds{0};
    std::atomic<int> successfulQueries{0};
    std::atomic<bool> inventoryStayedValid{true};
    std::vector<std::future<void>> futures;

    // Create tasks that perform concurrent operations
    for (int i = 0; i < NUM_THREADS; ++i) {
        auto future = threadSystem->enqueueTaskWithResult(
            [=, this, &successfulAdds, &successfulQueries, &inventoryStayedValid]() -> void {
                for (int j = 0; j < OPERATIONS_PER_THREAD; ++j) {
                    if (!entityDataManager->isValidInventoryIndex(invIndex)) {
                        inventoryStayedValid.store(false, std::memory_order_relaxed);
                    }

                    // Concurrent add to inventory
                    if (entityDataManager->addToInventory(invIndex, goldHandle, 1)) {
                        successfulAdds.fetch_add(1, std::memory_order_relaxed);
                    }

                    // Concurrent query
                    auto qty = worldManager->queryInventoryTotal(worldId, goldHandle);
                    if (qty >= 0) {
                        successfulQueries.fetch_add(1, std::memory_order_relaxed);
                    }

                    std::this_thread::sleep_for(std::chrono::microseconds(1));
                }
            },
            VoidLight::TaskPriority::Normal, "ConcurrentInventoryTask");

        futures.push_back(std::move(future));
    }

    // Wait for all tasks
    for (auto& future : futures) {
        future.wait();
    }

    // Verify operations completed
    BOOST_CHECK(successfulAdds.load() > 0);
    BOOST_CHECK_EQUAL(successfulQueries.load(), NUM_THREADS * OPERATIONS_PER_THREAD);
    BOOST_CHECK(inventoryStayedValid.load());

    // Verify supported concurrent inventory adds preserve every successful mutation.
    auto finalQty = worldManager->queryInventoryTotal(worldId, goldHandle);
    BOOST_CHECK_EQUAL(finalQty, successfulAdds.load());

    // Cleanup
    entityDataManager->destroyInventory(invIndex);
    BOOST_CHECK(!entityDataManager->isValidInventoryIndex(invIndex));
    worldManager->removeWorld(worldId);
}

BOOST_AUTO_TEST_CASE(TestConcurrentWorldOperations) {
    const int NUM_THREADS = 5;
    const int WORLDS_PER_THREAD = 10;

    std::atomic<int> worldsCreated{0};
    std::atomic<int> worldsRemoved{0};
    std::vector<std::future<void>> futures;

    for (int i = 0; i < NUM_THREADS; ++i) {
        auto future = threadSystem->enqueueTaskWithResult(
            [=, this, &worldsCreated, &worldsRemoved]() -> void {
                for (int j = 0; j < WORLDS_PER_THREAD; ++j) {
                    std::string worldId = "concurrent_world_" + std::to_string(i) + "_" + std::to_string(j);

                    if (worldManager->createWorld(worldId)) {
                        worldsCreated.fetch_add(1, std::memory_order_relaxed);

                        if (worldManager->removeWorld(worldId)) {
                            worldsRemoved.fetch_add(1, std::memory_order_relaxed);
                        }
                    }

                    std::this_thread::sleep_for(std::chrono::microseconds(1));
                }
            },
            VoidLight::TaskPriority::Normal, "ConcurrentWorldTask");

        futures.push_back(std::move(future));
    }

    // Wait for all tasks
    for (auto& future : futures) {
        future.wait();
    }

    // Verify all created worlds were removed
    BOOST_CHECK_EQUAL(worldsCreated.load(), worldsRemoved.load());
    BOOST_CHECK_EQUAL(worldsCreated.load(), NUM_THREADS * WORLDS_PER_THREAD);

    // Only default world should remain
    auto remainingWorlds = worldManager->getWorldIds();
    BOOST_CHECK_EQUAL(remainingWorlds.size(), 1);
    BOOST_CHECK(worldManager->hasWorld("default"));
}

//==============================================================================
// Edge Cases
//==============================================================================

BOOST_AUTO_TEST_CASE(TestEmptyWorldIdHandling) {
    // Empty world ID should not be created
    bool created = worldManager->createWorld("");
    BOOST_CHECK(!created);

    // Queries on empty world ID should return 0
    auto total = worldManager->queryInventoryTotal("", goldHandle);
    BOOST_CHECK_EQUAL(total, 0);
}

BOOST_AUTO_TEST_CASE(TestDoubleRegistration) {
    const std::string worldId = "double_reg_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));

    uint32_t invIndex = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);

    // Register once
    worldManager->registerInventory(invIndex, worldId);
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 1);

    // Register again (should not duplicate)
    worldManager->registerInventory(invIndex, worldId);
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 1);

    // Cleanup
    entityDataManager->destroyInventory(invIndex);
    worldManager->removeWorld(worldId);
}

BOOST_AUTO_TEST_CASE(TestUnregisterNonexistentInventory) {
    // Unregistering an inventory that was never registered should not crash
    BOOST_CHECK_NO_THROW(worldManager->unregisterInventory(99999));
}

BOOST_AUTO_TEST_CASE(TestWorldRemovalClearsRegistrations) {
    const std::string worldId = "removal_test_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));

    // Create and register inventory
    uint32_t invIndex = entityDataManager->createInventory(10, true);
    BOOST_REQUIRE(invIndex != INVALID_INVENTORY_INDEX);
    worldManager->registerInventory(invIndex, worldId);
    entityDataManager->addToInventory(invIndex, goldHandle, 100);

    // Verify registration
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 1);
    BOOST_CHECK_EQUAL(worldManager->queryInventoryTotal(worldId, goldHandle), 100);

    // Remove the world
    worldManager->removeWorld(worldId);

    // World should be gone
    BOOST_CHECK(!worldManager->hasWorld(worldId));

    // Recreate world - should be empty
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_CHECK_EQUAL(worldManager->getInventoryCount(worldId), 0);
    BOOST_CHECK_EQUAL(worldManager->queryInventoryTotal(worldId, goldHandle), 0);

    // Note: The inventory still exists in EDM, just not registered
    // The calling code is responsible for cleaning up EDM entities

    // Cleanup
    entityDataManager->destroyInventory(invIndex);
    worldManager->removeWorld(worldId);
}

//==============================================================================
// Harvestable Version and Availability Tests (Slice 6)
//==============================================================================

BOOST_AUTO_TEST_CASE(VersionBumpsOnRegisterUnregisterClearAndNotify) {
    const std::string worldId = "version_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(oreHandle.isValid());

    uint64_t version = worldManager->getHarvestableVersion();
    worldManager->setActiveWorld(worldId);
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    version = worldManager->getHarvestableVersion();
    EntityHandle harvestable = entityDataManager->createHarvestable(
        Vector2D(100.0f, 100.0f), oreHandle, 1, 2, 30.0f, worldId);
    BOOST_REQUIRE(harvestable.isValid());
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    const size_t edmIndex = entityDataManager->getIndex(harvestable);
    BOOST_REQUIRE(edmIndex != SIZE_MAX);

    version = worldManager->getHarvestableVersion();
    worldManager->notifyHarvestableStateChanged();
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    version = worldManager->getHarvestableVersion();
    worldManager->unregisterHarvestable(edmIndex);
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    version = worldManager->getHarvestableVersion();
    worldManager->registerHarvestable(edmIndex, Vector2D(100.0f, 100.0f), worldId);
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    version = worldManager->getHarvestableVersion();
    worldManager->clearSpatialDataForWorld(worldId);
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    version = worldManager->getHarvestableVersion();
    BOOST_REQUIRE(worldManager->removeWorld(worldId));
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    version = worldManager->getHarvestableVersion();
    worldManager->prepareForStateTransition();
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);

    // Version is monotonic across clean(): a cached snapshot version never
    // collides with a fresh registry.
    version = worldManager->getHarvestableVersion();
    worldManager->clean();
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), version);
    BOOST_REQUIRE(worldManager->init());
}

BOOST_AUTO_TEST_CASE(ClearSpatialDataForWorldClearsHarvestableCountAndCopy) {
    const std::string worldId = "clear_spatial_harvestable_world";
    const std::string otherWorldId = "clear_spatial_other_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(worldManager->createWorld(otherWorldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D posA(200.0f, 200.0f);
    const EntityHandle a = entityDataManager->createHarvestable(posA, oreHandle, 1, 2, 30.0f, worldId);
    const EntityHandle b =
        entityDataManager->createHarvestable(Vector2D(400.0f, 200.0f), oreHandle, 1, 2, 30.0f, worldId);
    const EntityHandle other =
        entityDataManager->createHarvestable(Vector2D(200.0f, 200.0f), oreHandle, 1, 2, 30.0f, otherWorldId);
    BOOST_REQUIRE(a.isValid());
    BOOST_REQUIRE(b.isValid());
    BOOST_REQUIRE(other.isValid());

    std::vector<size_t> indices;
    worldManager->copyHarvestableIndices(worldId, indices);
    BOOST_REQUIRE_EQUAL(worldManager->getHarvestableCount(worldId), 2u);
    BOOST_REQUIRE_EQUAL(indices.size(), 2u);
    const uint64_t registeredBefore = worldManager->getStats().harvestablesRegistered.load();

    worldManager->clearSpatialDataForWorld(worldId);

    // Count, copy, radius query and totals all read the same container.
    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(worldId), 0u);
    worldManager->copyHarvestableIndices(worldId, indices);
    BOOST_CHECK(indices.empty());
    BOOST_CHECK_EQUAL(worldManager->queryHarvestablesInRadius(posA, 500.0f, indices), 0u);
    BOOST_CHECK_EQUAL(worldManager->queryHarvestableTotal(worldId, oreHandle), 0);
    BOOST_CHECK_EQUAL(worldManager->getStats().harvestablesRegistered.load(), registeredBefore - 2u);

    // Other worlds are untouched.
    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(otherWorldId), 1u);

    // Reverse lookup was cleared: re-registering restores membership.
    const size_t aIndex = entityDataManager->getIndex(a);
    BOOST_REQUIRE(aIndex != SIZE_MAX);
    worldManager->registerHarvestable(aIndex, posA, worldId);
    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(worldId), 1u);
    worldManager->copyHarvestableIndices(worldId, indices);
    BOOST_REQUIRE_EQUAL(indices.size(), 1u);
    BOOST_CHECK_EQUAL(indices.front(), aIndex);
}

BOOST_AUTO_TEST_CASE(RemoveWorldLowersHarvestablesRegistered) {
    const std::string worldId = "remove_world_stat_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    BOOST_REQUIRE(oreHandle.isValid());

    BOOST_REQUIRE(
        entityDataManager->createHarvestable(Vector2D(100.0f, 100.0f), oreHandle, 1, 2, 30.0f, worldId).isValid());
    BOOST_REQUIRE(
        entityDataManager->createHarvestable(Vector2D(300.0f, 100.0f), oreHandle, 1, 2, 30.0f, worldId).isValid());
    BOOST_REQUIRE_EQUAL(worldManager->getHarvestableCount(worldId), 2u);
    const uint64_t registeredBefore = worldManager->getStats().harvestablesRegistered.load();

    BOOST_REQUIRE(worldManager->removeWorld(worldId));

    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(worldId), 0u);
    BOOST_CHECK_EQUAL(worldManager->getStats().harvestablesRegistered.load(), registeredBefore - 2u);
}

BOOST_AUTO_TEST_CASE(ReRegisterHarvestableMovesWorldMembership) {
    const std::string fromWorld = "reregister_from_world";
    const std::string toWorld = "reregister_to_world";
    BOOST_REQUIRE(worldManager->createWorld(fromWorld));
    BOOST_REQUIRE(worldManager->createWorld(toWorld));
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(150.0f, 150.0f);
    const EntityHandle handle = entityDataManager->createHarvestable(pos, oreHandle, 1, 2, 30.0f, fromWorld);
    BOOST_REQUIRE(handle.isValid());
    const size_t edmIndex = entityDataManager->getIndex(handle);
    BOOST_REQUIRE(edmIndex != SIZE_MAX);
    BOOST_REQUIRE_EQUAL(worldManager->getHarvestableCount(fromWorld), 1u);
    BOOST_REQUIRE_EQUAL(worldManager->getHarvestableCount(toWorld), 0u);
    const uint64_t registeredBefore = worldManager->getStats().harvestablesRegistered.load();

    worldManager->registerHarvestable(edmIndex, pos, toWorld);

    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(fromWorld), 0u);
    BOOST_CHECK_EQUAL(worldManager->getHarvestableCount(toWorld), 1u);
    BOOST_CHECK_EQUAL(worldManager->getStats().harvestablesRegistered.load(), registeredBefore);
    std::vector<size_t> indices;
    worldManager->copyHarvestableIndices(fromWorld, indices);
    BOOST_CHECK(indices.empty());
    worldManager->copyHarvestableIndices(toWorld, indices);
    BOOST_REQUIRE_EQUAL(indices.size(), 1u);
    BOOST_CHECK_EQUAL(indices.front(), edmIndex);
}

BOOST_AUTO_TEST_CASE(CleanThenInitDropsContainerSpatialData) {
    const std::string worldId = "container_lifecycle_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);

    // WRM stores EDM indices only; a container index needs no live EDM entity here.
    constexpr size_t CONTAINER_INDEX = 4242;
    const Vector2D pos(500.0f, 500.0f);
    worldManager->registerContainerSpatial(CONTAINER_INDEX, pos, worldId);
    std::vector<size_t> indices;
    BOOST_REQUIRE_EQUAL(worldManager->queryContainersInRadius(pos, 64.0f, indices), 1u);

    worldManager->clean();
    BOOST_REQUIRE(worldManager->init());
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);

    BOOST_CHECK_EQUAL(worldManager->queryContainersInRadius(pos, 64.0f, indices), 0u);
    BOOST_CHECK(indices.empty());
}

BOOST_AUTO_TEST_CASE(CountAvailableExcludesDepleted) {
    const std::string worldId = "count_available_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D center(1000.0f, 1000.0f);
    EntityHandle a = entityDataManager->createHarvestable(
        Vector2D(1000.0f, 1000.0f), oreHandle, 1, 2, 30.0f, worldId);
    EntityHandle b = entityDataManager->createHarvestable(
        Vector2D(1100.0f, 1000.0f), oreHandle, 1, 2, 30.0f, worldId);
    EntityHandle c = entityDataManager->createHarvestable(
        Vector2D(1000.0f, 1150.0f), oreHandle, 1, 2, 30.0f, worldId);
    EntityHandle far = entityDataManager->createHarvestable(
        Vector2D(1500.0f, 1000.0f), oreHandle, 1, 2, 30.0f, worldId);
    BOOST_REQUIRE(a.isValid());
    BOOST_REQUIRE(b.isValid());
    BOOST_REQUIRE(c.isValid());
    BOOST_REQUIRE(far.isValid());

    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(center, 200.0f), 3u);

    const size_t bIndex = entityDataManager->getIndex(b);
    BOOST_REQUIRE(bIndex != SIZE_MAX);
    entityDataManager->markHarvestableDepleted(
        entityDataManager->getStaticHotDataByIndex(bIndex).typeLocalIndex);

    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(center, 200.0f), 2u);
    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(center, 600.0f), 3u);
    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(Vector2D(5000.0f, 5000.0f), 200.0f), 0u);
}

BOOST_AUTO_TEST_CASE(RespawnRestoresNodeAndBumpsVersionOnce) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;

    const std::string worldId = "respawn_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(400.0f, 400.0f);
    const EntityHandle node = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(node.isValid());
    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(pos, 200.0f), 1u);

    const uint64_t versionBefore = worldManager->getHarvestableVersion();
    const auto yield = VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0);
    BOOST_REQUIRE(yield.has_value());
    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(pos, 200.0f), 0u);
    const uint64_t versionAfterCommit = worldManager->getHarvestableVersion();
    BOOST_CHECK_GT(versionAfterCommit, versionBefore);

    const size_t index = entityDataManager->getIndex(node);
    BOOST_REQUIRE(index != SIZE_MAX);
    HarvestableData& data = entityDataManager->getHarvestableData(
        entityDataManager->getStaticHotDataByIndex(index).typeLocalIndex);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 1.0f);

    worldManager->update(0.5f);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 0.5f);
    BOOST_CHECK_EQUAL(worldManager->getHarvestableVersion(), versionAfterCommit);

    worldManager->update(0.5f);
    BOOST_CHECK(!data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 0.0f);
    BOOST_CHECK_EQUAL(worldManager->getHarvestableVersion(), versionAfterCommit + 1);
    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(pos, 200.0f), 1u);
}

BOOST_AUTO_TEST_CASE(ScarceRecordEntersOnLastLocalDepletion) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    VoidLight::HarvestRespawn::clear();

    const std::string worldId = "scarce_enter_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D firstPos(1000.0f, 1000.0f);
    const Vector2D secondPos(1100.0f, 1000.0f);
    const EntityHandle first = entityDataManager->createHarvestable(
        firstPos, oreHandle, 1, 1, 30.0f, worldId);
    const EntityHandle second = entityDataManager->createHarvestable(
        secondPos, oreHandle, 1, 1, 30.0f, worldId);
    BOOST_REQUIRE(first.isValid());
    BOOST_REQUIRE(second.isValid());
    BOOST_CHECK_EQUAL(
        worldManager->countAvailableHarvestablesInRadius(firstPos, VoidLight::HarvestCommit::SCARCITY_RADIUS),
        2u);

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(first, EntityHandle{}, 0).has_value());
    BOOST_CHECK_EQUAL(
        worldManager->countAvailableHarvestablesInRadius(firstPos, VoidLight::HarvestCommit::SCARCITY_RADIUS),
        1u);

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarce;
    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_REQUIRE_EQUAL(scarce.size(), 1u);
    BOOST_CHECK_EQUAL(scarce[0].cellX,
        static_cast<int32_t>(std::floor(firstPos.getX() / VoidLight::HarvestCommit::SCARCITY_RADIUS)));
    BOOST_CHECK_EQUAL(scarce[0].cellY,
        static_cast<int32_t>(std::floor(firstPos.getY() / VoidLight::HarvestCommit::SCARCITY_RADIUS)));
}

BOOST_AUTO_TEST_CASE(ScarceRecordDropsWhenRespawnRefillsReserve) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    VoidLight::HarvestRespawn::clear();

    const std::string worldId = "scarce_respawn_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D firstPos(1000.0f, 1000.0f);
    const Vector2D secondPos(1100.0f, 1000.0f);
    const EntityHandle first = entityDataManager->createHarvestable(
        firstPos, oreHandle, 1, 1, 1.0f, worldId);
    const EntityHandle second = entityDataManager->createHarvestable(
        secondPos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(first.isValid());
    BOOST_REQUIRE(second.isValid());

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(first, EntityHandle{}, 0).has_value());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(second, EntityHandle{}, 0).has_value());

    worldManager->update(1.0f);
    BOOST_CHECK_GE(
        worldManager->countAvailableHarvestablesInRadius(firstPos, VoidLight::HarvestCommit::SCARCITY_RADIUS),
        2u);

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarce;
    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_CHECK_EQUAL(scarce.size(), 0u);
}

BOOST_AUTO_TEST_CASE(ScarceRecordClearsOnPrepareForStateTransition) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    VoidLight::HarvestRespawn::clear();

    const std::string worldId = "scarce_transition_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D firstPos(1000.0f, 1000.0f);
    const EntityHandle first = entityDataManager->createHarvestable(
        firstPos, oreHandle, 1, 1, 30.0f, worldId);
    const EntityHandle second = entityDataManager->createHarvestable(
        Vector2D(1100.0f, 1000.0f), oreHandle, 1, 1, 30.0f, worldId);
    BOOST_REQUIRE(first.isValid());
    BOOST_REQUIRE(second.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(first, EntityHandle{}, 0).has_value());

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarce;
    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_REQUIRE_EQUAL(scarce.size(), 1u);

    worldManager->prepareForStateTransition();
    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_CHECK_EQUAL(scarce.size(), 0u);
}

BOOST_AUTO_TEST_CASE(QueryCountIncrementsOnHarvestableQueries) {
    const std::string worldId = "query_count_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());
    BOOST_REQUIRE(entityDataManager->createHarvestable(
                                       Vector2D(64.0f, 64.0f), oreHandle, 1, 2, 30.0f, worldId)
            .isValid());

    worldManager->resetStats();
    std::vector<size_t> indices;

    worldManager->copyHarvestableIndices(worldId, indices);
    BOOST_CHECK_EQUAL(indices.size(), 1u);
    BOOST_CHECK_EQUAL(worldManager->getStats().queryCount.load(), 1u);

    BOOST_CHECK_EQUAL(worldManager->queryHarvestablesInRadius(Vector2D(64.0f, 64.0f), 32.0f, indices), 1u);
    BOOST_CHECK_EQUAL(worldManager->getStats().queryCount.load(), 2u);

    BOOST_CHECK_EQUAL(worldManager->countAvailableHarvestablesInRadius(Vector2D(64.0f, 64.0f), 32.0f), 1u);
    BOOST_CHECK_EQUAL(worldManager->getStats().queryCount.load(), 3u);
}

BOOST_AUTO_TEST_CASE(TestHarvestRestoreKeepsDepletionTimerAndScarceCell) {
    BOOST_REQUIRE(EventManager::Instance().init());
    BOOST_REQUIRE(WorldManager::Instance().init());
    VoidLight::HarvestRespawn::clear();

    const std::string worldId = "slice27_harvest_restore";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D firstPos(1000.0f, 1000.0f);
    const Vector2D secondPos(960.0f, 1000.0f);
    const float respawnTime = 30.0f;
    EntityHandle first = entityDataManager->createHarvestable(
        firstPos, oreHandle, 1, 1, respawnTime, worldId);
    EntityHandle second = entityDataManager->createHarvestable(
        secondPos, oreHandle, 1, 1, respawnTime, worldId);
    BOOST_REQUIRE(first.isValid());
    BOOST_REQUIRE(second.isValid());

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(first, EntityHandle{}, 0).has_value());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(second, EntityHandle{}, 0).has_value());
    worldManager->update(0.25f);

    const size_t firstIndex = entityDataManager->getIndex(first);
    const size_t secondIndex = entityDataManager->getIndex(second);
    BOOST_REQUIRE(firstIndex != SIZE_MAX);
    BOOST_REQUIRE(secondIndex != SIZE_MAX);
    HarvestableData& liveFirst = entityDataManager->getHarvestableData(
        entityDataManager->getStaticHotDataByIndex(firstIndex).typeLocalIndex);
    HarvestableData& liveSecond = entityDataManager->getHarvestableData(
        entityDataManager->getStaticHotDataByIndex(secondIndex).typeLocalIndex);
    BOOST_CHECK_CLOSE(liveFirst.currentRespawn, respawnTime - 0.25f, 0.001f);
    BOOST_CHECK_CLOSE(liveSecond.currentRespawn, respawnTime - 0.25f, 0.001f);

    WorldSaveBlob blob;
    blob.worldId = worldId;
    VoidLight::HarvestRespawn::copyDepletedSaveRecords(blob.harvestables);
    BOOST_REQUIRE_EQUAL(blob.harvestables.size(), 2u);
    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarceBefore;
    VoidLight::HarvestRespawn::copyScarceAreas(scarceBefore);
    BOOST_REQUIRE_EQUAL(scarceBefore.size(), 1u);
    blob.scarceCells.reserve(scarceBefore.size());
    for (const auto& cell : scarceBefore) {
        ScarceCellSaveRecord record{};
        record.cellX = cell.cellX;
        record.cellY = cell.cellY;
        record.centerX = cell.center.getX();
        record.centerY = cell.center.getY();
        blob.scarceCells.push_back(record);
    }

    VoidLight::HarvestRespawn::clear();
    const uint64_t versionBefore = worldManager->getHarvestableVersion();
    VoidLight::HarvestRespawn::restoreWorldHarvest(blob, worldId);
    BOOST_CHECK_GT(worldManager->getHarvestableVersion(), versionBefore);

    BOOST_CHECK(liveFirst.isDepleted);
    BOOST_CHECK(liveSecond.isDepleted);
    BOOST_CHECK_CLOSE(liveFirst.currentRespawn, respawnTime - 0.25f, 0.001f);
    BOOST_CHECK_CLOSE(liveSecond.currentRespawn, respawnTime - 0.25f, 0.001f);
    BOOST_CHECK(liveFirst.currentRespawn < liveFirst.respawnTime);

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAfter;
    VoidLight::HarvestRespawn::copyScarceAreas(scarceAfter);
    BOOST_REQUIRE_EQUAL(scarceAfter.size(), 1u);
    BOOST_CHECK_EQUAL(scarceAfter[0].cellX, scarceBefore[0].cellX);
    BOOST_CHECK_EQUAL(scarceAfter[0].cellY, scarceBefore[0].cellY);

    const float remaining = liveFirst.currentRespawn;
    worldManager->update(remaining);
    BOOST_CHECK(!liveFirst.isDepleted);
    BOOST_CHECK(!liveSecond.isDepleted);

    worldManager->removeWorld(worldId);
    WorldManager::Instance().clean();
    EventManager::Instance().clean();
}

BOOST_AUTO_TEST_CASE(TestHarvestRestoreClearsDepletedObstacleTile) {
    BOOST_REQUIRE(EventManager::Instance().init());
    BOOST_REQUIRE(WorldManager::Instance().init());

    VoidLight::WorldGenerationConfig config;
    config.width = 50;
    config.height = 50;
    config.seed = 33333;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.1f;
    config.mountainLevel = 0.9f;
    config.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

    const std::string worldId = WorldManager::Instance().getCurrentWorldId();
    std::vector<size_t> indices;
    worldManager->copyHarvestableIndices(worldId, indices);
    EntityHandle tree{};
    int tileX = -1;
    int tileY = -1;
    for (size_t staticIndex : indices) {
        const EntityHandle handle = entityDataManager->getStaticHandle(staticIndex);
        if (!handle.isValid()) {
            continue;
        }
        const Vector2D& position =
            entityDataManager->getStaticHotDataByIndex(staticIndex).transform.position;
        const int x = static_cast<int>(position.getX() / VoidLight::TILE_SIZE);
        const int y = static_cast<int>(position.getY() / VoidLight::TILE_SIZE);
        const auto obstacle = WorldManager::Instance().getTileObstacleTypeAt(x, y);
        if (obstacle.has_value() && *obstacle != VoidLight::ObstacleType::NONE) {
            tree = handle;
            tileX = x;
            tileY = y;
            break;
        }
    }
    BOOST_REQUIRE(tree.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(tree, EntityHandle{}, 0).has_value());
    WorldManager::Instance().handleHarvestResource(static_cast<int>(tree.getId()), tileX, tileY);
    worldManager->update(0.25f);

    const Vector2D depletedPos =
        entityDataManager->getStaticHotDataByIndex(entityDataManager->getIndex(tree))
            .transform.position;
    if (worldManager->countAvailableHarvestablesInRadius(
            depletedPos, VoidLight::HarvestCommit::SCARCITY_RADIUS) >=
        VoidLight::HarvestCommit::SCARCITY_THRESHOLD) {
        worldManager->copyHarvestableIndices(worldId, indices);
        for (size_t staticIndex : indices) {
            if (worldManager->countAvailableHarvestablesInRadius(
                    depletedPos, VoidLight::HarvestCommit::SCARCITY_RADIUS) <
                VoidLight::HarvestCommit::SCARCITY_THRESHOLD) {
                break;
            }
            const EntityHandle handle = entityDataManager->getStaticHandle(staticIndex);
            if (!handle.isValid() || handle == tree) {
                continue;
            }
            const Vector2D& position =
                entityDataManager->getStaticHotDataByIndex(staticIndex).transform.position;
            const int cellX = static_cast<int>(
                std::floor(position.getX() / VoidLight::HarvestCommit::SCARCITY_RADIUS));
            const int cellY = static_cast<int>(
                std::floor(position.getY() / VoidLight::HarvestCommit::SCARCITY_RADIUS));
            const int depletedCellX = static_cast<int>(
                std::floor(depletedPos.getX() / VoidLight::HarvestCommit::SCARCITY_RADIUS));
            const int depletedCellY = static_cast<int>(
                std::floor(depletedPos.getY() / VoidLight::HarvestCommit::SCARCITY_RADIUS));
            if (cellX != depletedCellX || cellY != depletedCellY) {
                continue;
            }
            const size_t candidateIndex = entityDataManager->getIndex(handle);
            BOOST_REQUIRE(candidateIndex != SIZE_MAX);
            HarvestableData& candidate = entityDataManager->getHarvestableData(
                entityDataManager->getStaticHotDataByIndex(candidateIndex).typeLocalIndex);
            if (candidate.isDepleted) {
                continue;
            }
            BOOST_REQUIRE(VoidLight::HarvestCommit::commit(handle, EntityHandle{}, 0).has_value());
        }
    }

    const size_t liveIndex = entityDataManager->getIndex(tree);
    BOOST_REQUIRE(liveIndex != SIZE_MAX);
    HarvestableData& liveTree = entityDataManager->getHarvestableData(
        entityDataManager->getStaticHotDataByIndex(liveIndex).typeLocalIndex);
    const float savedRemaining = liveTree.currentRespawn;
    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarceBefore;
    VoidLight::HarvestRespawn::copyScarceAreas(scarceBefore);

    WorldSaveBlob blob;
    blob.worldId = worldId;
    BOOST_REQUIRE(WorldManager::Instance().copyGenerationConfig(blob.config));
    VoidLight::HarvestRespawn::copyDepletedSaveRecords(blob.harvestables);
    BOOST_REQUIRE(!blob.harvestables.empty());
    blob.scarceCells.reserve(scarceBefore.size());
    for (const auto& cell : scarceBefore) {
        ScarceCellSaveRecord record{};
        record.cellX = cell.cellX;
        record.cellY = cell.cellY;
        record.centerX = cell.center.getX();
        record.centerY = cell.center.getY();
        blob.scarceCells.push_back(record);
    }

    WorldManager::Instance().unloadWorld();
    BOOST_REQUIRE(WorldManager::Instance().loadWorld(blob.config));
    VoidLight::HarvestRespawn::restoreWorldHarvest(blob, WorldManager::Instance().getCurrentWorldId());
    const auto obstacle = WorldManager::Instance().getTileObstacleTypeAt(tileX, tileY);
    BOOST_REQUIRE(obstacle.has_value());
    BOOST_CHECK_EQUAL(*obstacle, VoidLight::ObstacleType::NONE);

    const std::string restoredWorldId = WorldManager::Instance().getCurrentWorldId();
    worldManager->copyHarvestableIndices(restoredWorldId, indices);
    EntityHandle restoredTree{};
    for (size_t staticIndex : indices) {
        const EntityHandle handle = entityDataManager->getStaticHandle(staticIndex);
        if (!handle.isValid()) {
            continue;
        }
        const Vector2D& position =
            entityDataManager->getStaticHotDataByIndex(staticIndex).transform.position;
        const int x = static_cast<int>(position.getX() / VoidLight::TILE_SIZE);
        const int y = static_cast<int>(position.getY() / VoidLight::TILE_SIZE);
        if (x == tileX && y == tileY) {
            restoredTree = handle;
            break;
        }
    }
    BOOST_REQUIRE(restoredTree.isValid());
    const size_t restoredIndex = entityDataManager->getIndex(restoredTree);
    BOOST_REQUIRE(restoredIndex != SIZE_MAX);
    HarvestableData& restoredData = entityDataManager->getHarvestableData(
        entityDataManager->getStaticHotDataByIndex(restoredIndex).typeLocalIndex);
    BOOST_CHECK(restoredData.isDepleted);
    BOOST_CHECK_CLOSE(restoredData.currentRespawn, savedRemaining, 0.001f);

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAfter;
    VoidLight::HarvestRespawn::copyScarceAreas(scarceAfter);
    BOOST_REQUIRE_EQUAL(scarceAfter.size(), scarceBefore.size());
    for (size_t i = 0; i < scarceBefore.size(); ++i) {
        BOOST_CHECK_EQUAL(scarceAfter[i].cellX, scarceBefore[i].cellX);
        BOOST_CHECK_EQUAL(scarceAfter[i].cellY, scarceBefore[i].cellY);
        BOOST_CHECK_CLOSE(scarceAfter[i].center.getX(), scarceBefore[i].center.getX(), 0.001f);
        BOOST_CHECK_CLOSE(scarceAfter[i].center.getY(), scarceBefore[i].center.getY(), 0.001f);
    }

    WorldManager::Instance().unloadWorld();
    WorldManager::Instance().clean();
    EventManager::Instance().clean();
}

struct SeasonClockScope {
    SeasonClockScope() {
        BOOST_REQUIRE(GameTimeManager::Instance().init());
        GameTimeManager::Instance().setGameDay(1);
    }
    ~SeasonClockScope() { GameTimeManager::Instance().setGameDay(1); }
};

HarvestableData& harvestableDataFor(EntityDataManager* entityDataManager,
    EntityHandle node) {
    const size_t index = entityDataManager->getIndex(node);
    BOOST_REQUIRE(index != SIZE_MAX);
    return entityDataManager->getHarvestableData(
        entityDataManager->getStaticHotDataByIndex(index).typeLocalIndex);
}

BOOST_AUTO_TEST_CASE(MissingOrIdentitySeasonScaleKeepsCurrentRespawn) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    SeasonClockScope clock;
    VoidLight::HarvestRespawn::clear();

    BOOST_CHECK_EQUAL(VoidLight::HarvestRespawn::seasonRespawnScale(), 1.0f);
    BOOST_CHECK_EQUAL(
        VoidLight::HarvestRespawn::seasonRespawnScale(static_cast<Season>(255)), 1.0f);

    const std::string worldId = "season_identity_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(400.0f, 400.0f);
    const EntityHandle node = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());

    HarvestableData& data = harvestableDataFor(entityDataManager, node);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 1.0f);

    worldManager->update(0.5f);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 0.5f);
}

BOOST_AUTO_TEST_CASE(SummerSeasonScaleRestoresSooner) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    SeasonClockScope clock;
    VoidLight::HarvestRespawn::clear();

    GameTimeManager::Instance().setGameDay(31);
    BOOST_CHECK_EQUAL(VoidLight::HarvestRespawn::seasonRespawnScale(), 2.0f);

    const std::string worldId = "season_summer_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(400.0f, 400.0f);
    const EntityHandle node = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());

    HarvestableData& data = harvestableDataFor(entityDataManager, node);
    BOOST_CHECK(data.isDepleted);

    worldManager->update(0.5f);
    BOOST_CHECK(!data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 0.0f);
}

BOOST_AUTO_TEST_CASE(WinterSeasonScaleLengthensWait) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    SeasonClockScope clock;
    VoidLight::HarvestRespawn::clear();

    GameTimeManager::Instance().setGameDay(91);
    BOOST_CHECK_EQUAL(VoidLight::HarvestRespawn::seasonRespawnScale(), 0.5f);

    const std::string worldId = "season_winter_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(400.0f, 400.0f);
    const EntityHandle node = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());

    HarvestableData& data = harvestableDataFor(entityDataManager, node);
    BOOST_CHECK(data.isDepleted);

    worldManager->update(0.5f);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_CLOSE(data.currentRespawn, 0.75f, 0.001f);

    worldManager->update(1.5f);
    BOOST_CHECK(!data.isDepleted);
    BOOST_CHECK_EQUAL(data.currentRespawn, 0.0f);
}

BOOST_AUTO_TEST_CASE(SameNodeRefillsSoonerInSummerThanWinter) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    SeasonClockScope clock;
    VoidLight::HarvestRespawn::clear();

    const std::string worldId = "season_summer_winter_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(400.0f, 400.0f);
    const EntityHandle node = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(node.isValid());
    HarvestableData& data = harvestableDataFor(entityDataManager, node);

    GameTimeManager::Instance().setGameDay(91);
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());
    worldManager->update(0.5f);
    const bool winterStillDepleted = data.isDepleted;
    BOOST_CHECK(winterStillDepleted);

    worldManager->update(1.5f);
    BOOST_REQUIRE(!data.isDepleted);

    GameTimeManager::Instance().setGameDay(31);
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());
    worldManager->update(0.5f);
    BOOST_CHECK(!data.isDepleted);
    BOOST_CHECK(winterStillDepleted);
}

BOOST_AUTO_TEST_CASE(SeasonChangeMidTimerUsesLiveScale) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    SeasonClockScope clock;
    VoidLight::HarvestRespawn::clear();

    const std::string worldId = "season_mid_timer_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D pos(400.0f, 400.0f);
    const EntityHandle node = entityDataManager->createHarvestable(
        pos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(node.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(node, EntityHandle{}, 0).has_value());

    HarvestableData& data = harvestableDataFor(entityDataManager, node);
    worldManager->update(0.25f);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_CLOSE(data.currentRespawn, 0.75f, 0.001f);

    GameTimeManager::Instance().setGameDay(31);
    worldManager->update(0.25f);
    BOOST_CHECK(data.isDepleted);
    BOOST_CHECK_CLOSE(data.currentRespawn, 0.25f, 0.001f);
}

BOOST_AUTO_TEST_CASE(ScaledRespawnClearsScarceRecord) {
    struct EventScope {
        EventScope() { BOOST_REQUIRE(EventManager::Instance().init()); }
        ~EventScope() { EventManager::Instance().clean(); }
    } events;
    SeasonClockScope clock;
    VoidLight::HarvestRespawn::clear();

    GameTimeManager::Instance().setGameDay(31);
    BOOST_CHECK_EQUAL(VoidLight::HarvestRespawn::seasonRespawnScale(), 2.0f);

    const std::string worldId = "season_scarce_world";
    BOOST_REQUIRE(worldManager->createWorld(worldId));
    worldManager->setActiveWorld(worldId);
    BOOST_REQUIRE(oreHandle.isValid());

    const Vector2D firstPos(1000.0f, 1000.0f);
    const Vector2D secondPos(960.0f, 1000.0f);
    const EntityHandle first = entityDataManager->createHarvestable(
        firstPos, oreHandle, 1, 1, 1.0f, worldId);
    const EntityHandle second = entityDataManager->createHarvestable(
        secondPos, oreHandle, 1, 1, 1.0f, worldId);
    BOOST_REQUIRE(first.isValid());
    BOOST_REQUIRE(second.isValid());

    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(first, EntityHandle{}, 0).has_value());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(second, EntityHandle{}, 0).has_value());

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarce;
    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_REQUIRE_EQUAL(scarce.size(), 1u);

    worldManager->update(0.5f);
    BOOST_CHECK_GE(
        worldManager->countAvailableHarvestablesInRadius(
            firstPos, VoidLight::HarvestCommit::SCARCITY_RADIUS),
        2u);

    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_CHECK_EQUAL(scarce.size(), 0u);
}

BOOST_AUTO_TEST_SUITE_END()
