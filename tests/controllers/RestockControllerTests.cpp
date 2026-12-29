/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

/**
 * @file RestockControllerTests.cpp
 * @brief Tests for RestockController village merchant restock
 */

#define BOOST_TEST_MODULE RestockControllerTests
#include <boost/test/unit_test.hpp>

#include "controllers/social/RestockController.hpp"
#include "core/ThreadSystem.hpp"
#include "managers/AIManager.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/NpcSpawn.hpp"
#include "world/WorldData.hpp"
#include "../events/EventManagerTestAccess.hpp"
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

class RestockControllerTestFixture {
public:
    RestockControllerTestFixture() {
        EventManagerTestAccess::reset();
        BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init());
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(GameTimeManager::Instance().init());
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(WorldResourceManager::Instance().init());
        BOOST_REQUIRE(WorldManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());
        BOOST_REQUIRE(AIManager::Instance().init());
        BOOST_REQUIRE(BackgroundSimulationManager::Instance().init());

        VoidLight::WorldGenerationConfig cfg{};
        cfg.width = 30;
        cfg.height = 30;
        cfg.seed = 12345;
        cfg.elevationFrequency = 0.05f;
        cfg.humidityFrequency = 0.05f;
        cfg.waterLevel = 0.3f;
        cfg.mountainLevel = 0.7f;
        cfg.populate = false;
        BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(cfg));
        EventManager::Instance().update();

        const float worldPixels =
            static_cast<float>(cfg.width) * VoidLight::TILE_SIZE;
        CollisionManager::Instance().setWorldBounds(0, 0, worldPixels, worldPixels);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline &&
            !PathfinderManager::Instance().isGridReady()) {
            PathfinderManager::Instance().update();
            EventManager::Instance().update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        BOOST_REQUIRE(PathfinderManager::Instance().isGridReady());

        settlements = WorldManager::Instance().getSettlements();
        BOOST_REQUIRE(!settlements.empty());
        settlementCenter = settlementPixelCenter(settlements.front());

        oreHandle = ResourceTemplateManager::Instance().getHandleById("iron_ore");
        goldHandle = ResourceTemplateManager::Instance().getHandleById("gold_coins");
        stoneHandle = ResourceTemplateManager::Instance().getHandleById("stone");
        BOOST_REQUIRE(oreHandle.isValid());
        BOOST_REQUIRE(goldHandle.isValid());
        BOOST_REQUIRE(stoneHandle.isValid());

        EntityDataManager::Instance().setRestockRecordingEnabled(true);
        controller.subscribe();
        BOOST_REQUIRE(controller.isSubscribed());
    }

    ~RestockControllerTestFixture() {
        BackgroundSimulationManager::Instance().clean();
        AIManager::Instance().clean();
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        EntityDataManager::Instance().clean();
        WorldManager::Instance().clean();
        WorldResourceManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        EventManager::Instance().clean();
    }

    RestockControllerTestFixture(const RestockControllerTestFixture&) = delete;
    RestockControllerTestFixture& operator=(const RestockControllerTestFixture&) = delete;

protected:
    static Vector2D settlementPixelCenter(const VoidLight::SettlementRecord& settlement) {
        return Vector2D(
            (static_cast<float>(settlement.centerTileX) + 0.5f) * VoidLight::TILE_SIZE,
            (static_cast<float>(settlement.centerTileY) + 0.5f) * VoidLight::TILE_SIZE);
    }

    static size_t indexOf(EntityHandle handle) {
        const size_t index = EntityDataManager::Instance().getIndex(handle);
        BOOST_REQUIRE(index != SIZE_MAX);
        return index;
    }

    static uint32_t inventoryOf(EntityHandle handle) {
        const uint32_t inventory =
            EntityDataManager::Instance().getNPCInventoryIndex(handle);
        BOOST_REQUIRE(inventory != INVALID_INVENTORY_INDEX);
        return inventory;
    }

    static int quantityOf(EntityHandle handle, VoidLight::ResourceHandle resource) {
        return EntityDataManager::Instance().getInventoryQuantity(inventoryOf(handle), resource);
    }

    EntityHandle spawnMerchant(const Vector2D& position) {
        const EntityHandle merchant =
            EntityDataManager::Instance().createNPCWithRaceClass(position, "Human", "GeneralMerchant");
        BOOST_REQUIRE(merchant.isValid());
        BOOST_REQUIRE(EntityDataManager::Instance().isNPCMerchant(merchant));
        return merchant;
    }

    EntityHandle spawnVillager(const Vector2D& position) {
        const EntityHandle villager =
            EntityDataManager::Instance().createNPCWithRaceClass(position, "Human", "Villager");
        BOOST_REQUIRE(villager.isValid());
        BOOST_REQUIRE(EntityDataManager::Instance().hasNpcNeed(indexOf(villager)));
        return villager;
    }

    void give(EntityHandle handle, VoidLight::ResourceHandle resource, int quantity) {
        BOOST_REQUIRE(EntityDataManager::Instance().addToInventory(
            inventoryOf(handle), resource, quantity));
    }

    void queueYield(EntityHandle forager, VoidLight::ResourceHandle resource, int quantity) {
        EntityDataManager::Instance().appendRestockPending(forager, resource, quantity);
    }

    void drain() {
        controller.update(0.016f);
    }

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

    EntityHandle createOreNode(const Vector2D& position) {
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

    void fillInventoryWithOre(EntityHandle npc) {
        auto& edm = EntityDataManager::Instance();
        const uint32_t inventory = inventoryOf(npc);
        for (int chunk = 4096; chunk > 0; chunk /= 2) {
            while (edm.canAddToInventory(inventory, oreHandle, chunk)) {
                BOOST_REQUIRE(edm.addToInventory(inventory, oreHandle, chunk));
            }
        }
        BOOST_REQUIRE(!edm.canAddToInventory(inventory, oreHandle, 1));
    }

    void step(const Vector2D& referencePoint) {
        BackgroundSimulationManager::Instance().invalidateTiers();
        BackgroundSimulationManager::Instance().update(referencePoint, 0.1f);
        AIManager::Instance().update(0.1f);
        EventManager::Instance().update();
    }

    Vector2D outsideSettlements() const {
        const Vector2D candidates[] = {
            Vector2D(8.0f, 8.0f),
            Vector2D(8.0f, 30.0f * VoidLight::TILE_SIZE - 8.0f),
            Vector2D(30.0f * VoidLight::TILE_SIZE - 8.0f, 8.0f),
            Vector2D(30.0f * VoidLight::TILE_SIZE - 8.0f, 30.0f * VoidLight::TILE_SIZE - 8.0f),
        };
        auto& world = WorldManager::Instance();
        for (const Vector2D& candidate : candidates) {
            if (!world.findSettlementAtPixel(candidate.getX(), candidate.getY())) {
                return candidate;
            }
        }
        BOOST_FAIL("No pixel outside every settlement");
        return Vector2D(8.0f, 8.0f);
    }

    RestockController controller;
    std::vector<VoidLight::SettlementRecord> settlements;
    Vector2D settlementCenter{};
    VoidLight::ResourceHandle oreHandle;
    VoidLight::ResourceHandle goldHandle;
    VoidLight::ResourceHandle stoneHandle;
};

BOOST_FIXTURE_TEST_SUITE(RestockControllerTests, RestockControllerTestFixture)

BOOST_AUTO_TEST_CASE(TestVillageForageRestocksMerchant) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    const int landed = 3;
    give(villager, oreHandle, landed);
    const int merchantGold = quantityOf(merchant, goldHandle);
    const int merchantOreBefore = quantityOf(merchant, oreHandle);
    const int villagerOreBefore = quantityOf(villager, oreHandle);
    queueYield(villager, oreHandle, landed);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), merchantOreBefore + landed);
    BOOST_CHECK_EQUAL(quantityOf(villager, oreHandle), villagerOreBefore - landed);
    BOOST_CHECK_EQUAL(quantityOf(merchant, goldHandle), merchantGold);
}

BOOST_AUTO_TEST_CASE(TestFarFullPackVillagerStillRestocksAfterShed) {
    clearGeneratedHarvestables();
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

    const Vector2D start = settlementCenter + Vector2D(32.0f, 0.0f);
    Vector2D ref = start + Vector2D(400.0f, 0.0f);
    const float worldPixels = 30.0f * VoidLight::TILE_SIZE;
    if (ref.getX() > worldPixels - 8.0f) {
        ref = start + Vector2D(-400.0f, 0.0f);
    }
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle target = createOreNode(start + Vector2D(48.0f, 0.0f));
    createOreNode(start + Vector2D(-80.0f, 0.0f));
    createOreNode(start + Vector2D(-80.0f, 80.0f));

    const EntityHandle villager = VoidLight::spawnNpc(start, "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    fillInventoryWithOre(villager);
    const int oreBefore = quantityOf(villager, oreHandle);
    const int goldBefore = quantityOf(villager, goldHandle);
    const int merchantOreBefore = quantityOf(merchant, oreHandle);
    const int merchantGold = quantityOf(merchant, goldHandle);
    EntityDataManager::Instance().getMemoryData(indexOf(villager)).personality.loyalty = 0.5f;
    EntityDataManager::Instance().setNpcNeedPressure(indexOf(villager), 1.0f);

    step(ref);
    BOOST_REQUIRE_EQUAL(static_cast<int>(EntityDataManager::Instance().getHotData(villager).tier),
        static_cast<int>(SimulationTier::Hibernated));

    for (int i = 0; i < 300 && !isDepleted(target); ++i) {
        step(ref);
    }
    BOOST_REQUIRE(isDepleted(target));
    BOOST_CHECK_EQUAL(quantityOf(villager, oreHandle), oreBefore);
    BOOST_CHECK_EQUAL(quantityOf(villager, goldHandle), goldBefore);

    std::vector<RestockPending> pending;
    EntityDataManager::Instance().copyRestockPending(pending);
    BOOST_REQUIRE_EQUAL(pending.size(), 1u);
    BOOST_CHECK_EQUAL(pending[0].quantity, 1);
    const int landed = pending[0].quantity;

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), merchantOreBefore + landed);
    BOOST_CHECK_EQUAL(quantityOf(villager, goldHandle), goldBefore);
    BOOST_CHECK_EQUAL(quantityOf(merchant, goldHandle), merchantGold);
}

BOOST_AUTO_TEST_CASE(TestMissingRowDoesNotRestock) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    give(villager, oreHandle, 2);
    const int merchantOreBefore = quantityOf(merchant, oreHandle);
    const int villagerOreBefore = quantityOf(villager, oreHandle);
    controller.clearRows();
    queueYield(villager, oreHandle, 2);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), merchantOreBefore);
    BOOST_CHECK_EQUAL(quantityOf(villager, oreHandle), villagerOreBefore);
}

BOOST_AUTO_TEST_CASE(TestUnacceptedHandleDoesNotRestock) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    give(villager, stoneHandle, 2);
    const int merchantStoneBefore = quantityOf(merchant, stoneHandle);
    const int villagerStoneBefore = quantityOf(villager, stoneHandle);
    queueYield(villager, stoneHandle, 2);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, stoneHandle), merchantStoneBefore);
    BOOST_CHECK_EQUAL(quantityOf(villager, stoneHandle), villagerStoneBefore);
}

BOOST_AUTO_TEST_CASE(TestMerchantAtCeilingDoesNotRestock) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    give(merchant, oreHandle, 20);
    give(villager, oreHandle, 2);
    const int merchantOreBefore = quantityOf(merchant, oreHandle);
    const int villagerOreBefore = quantityOf(villager, oreHandle);
    BOOST_REQUIRE_EQUAL(merchantOreBefore, 20);
    queueYield(villager, oreHandle, 2);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), 20);
    BOOST_CHECK_EQUAL(quantityOf(villager, oreHandle), villagerOreBefore);
}

BOOST_AUTO_TEST_CASE(TestPartialCeilingTransferKeepsRemainder) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    constexpr int ironOreCeiling = 20;
    give(merchant, oreHandle, ironOreCeiling - 1);
    const int landed = 4;
    give(villager, oreHandle, landed);
    BOOST_REQUIRE_EQUAL(quantityOf(merchant, oreHandle), ironOreCeiling - 1);
    const int merchantGold = quantityOf(merchant, goldHandle);
    const int villagerGold = quantityOf(villager, goldHandle);
    queueYield(villager, oreHandle, landed);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), ironOreCeiling);
    BOOST_CHECK_EQUAL(quantityOf(villager, oreHandle), landed - 1);
    BOOST_CHECK_EQUAL(quantityOf(merchant, goldHandle), merchantGold);
    BOOST_CHECK_EQUAL(quantityOf(villager, goldHandle), villagerGold);
}

BOOST_AUTO_TEST_CASE(TestMerchantSelfForageSkipsMove) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    give(merchant, oreHandle, 4);
    const int merchantOreAfterHarvest = quantityOf(merchant, oreHandle);
    queueYield(merchant, oreHandle, 4);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), merchantOreAfterHarvest);
}

BOOST_AUTO_TEST_CASE(TestStaleForagerDropsRecord) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    give(villager, oreHandle, 2);
    const int merchantOreBefore = quantityOf(merchant, oreHandle);
    queueYield(villager, oreHandle, 2);

    EntityDataManager::Instance().destroyEntity(villager);
    EntityDataManager::Instance().processDestructionQueue();
    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), merchantOreBefore);
    std::vector<RestockPending> pending;
    EntityDataManager::Instance().copyRestockPending(pending);
    BOOST_CHECK(pending.empty());
}

BOOST_AUTO_TEST_CASE(TestNoSettlementDoesNotRestock) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const Vector2D outside = outsideSettlements();
    const EntityHandle villager = spawnVillager(outside);
    NpcNeedData* need =
        EntityDataManager::Instance().npcNeedSidecar().get(static_cast<uint32_t>(indexOf(villager)));
    BOOST_REQUIRE(need != nullptr);
    need->home = outside;
    give(villager, oreHandle, 2);
    const int merchantOreBefore = quantityOf(merchant, oreHandle);
    const int villagerOreBefore = quantityOf(villager, oreHandle);
    queueYield(villager, oreHandle, 2);

    drain();

    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), merchantOreBefore);
    BOOST_CHECK_EQUAL(quantityOf(villager, oreHandle), villagerOreBefore);
}

BOOST_AUTO_TEST_CASE(TestDrainClearsConsumedRecords) {
    const EntityHandle merchant = spawnMerchant(settlementCenter);
    const EntityHandle villager = spawnVillager(settlementCenter + Vector2D(32.0f, 0.0f));
    give(villager, oreHandle, 2);
    queueYield(villager, oreHandle, 2);

    drain();

    std::vector<RestockPending> pending;
    EntityDataManager::Instance().copyRestockPending(pending);
    BOOST_CHECK(pending.empty());
    BOOST_CHECK_EQUAL(quantityOf(merchant, oreHandle), 2);
}

BOOST_AUTO_TEST_SUITE_END()
