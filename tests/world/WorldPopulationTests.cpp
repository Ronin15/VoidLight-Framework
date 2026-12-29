/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE WorldPopulationTests
#include <boost/test/unit_test.hpp>

#include "ai/BehaviorConfig.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/Breeding.hpp"
#include "ai/FactionStance.hpp"
#include "controllers/social/SocialController.hpp"
#include "core/ThreadSystem.hpp"
#include "entities/Player.hpp"
#include "events/EntityEvents.hpp"
#include "events/StanceChangedEvent.hpp"
#include "managers/AIManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/SaveGameManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "utils/BinarySerializer.hpp"
#include "world/HarvestCommit.hpp"
#include "world/HarvestRespawn.hpp"
#include "world/NpcSpawn.hpp"
#include "world/WorldData.hpp"
#include "world/WorldPopulation.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace VoidLight;

namespace {

WorldGenerationConfig makePopulatedWorldConfig(int seed) {
    WorldGenerationConfig config;
    config.width = 100;
    config.height = 100;
    config.seed = seed;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.2f;
    config.mountainLevel = 0.9f;
    return config;
}

struct NpcSnapshot {
    EntityHandle handle;
    bool merchant{false};
    uint8_t homeRole{0};
    uint8_t behaviorType{0};
    uint8_t faction{0};
    CreatureCategory category{CreatureCategory::NPC};
    uint32_t typeId{0};
};

[[nodiscard]] std::vector<NpcSnapshot> collectNpcs() {
    auto& edm = EntityDataManager::Instance();
    auto npcSpan = edm.getIndicesByKind(EntityKind::NPC);
    std::vector<NpcSnapshot> npcs;
    npcs.reserve(npcSpan.size());
    for (size_t idx : npcSpan) {
        EntityHandle handle = edm.getHandle(idx);
        if (!handle.isValid() || edm.getIndex(handle) == SIZE_MAX) {
            continue;
        }
        const auto& charData = edm.getCharacterDataByIndex(idx);
        npcs.push_back({handle, charData.isMerchant(), charData.homeRole,
            charData.behaviorType, charData.faction, charData.category, charData.typeId});
    }
    return npcs;
}

} // namespace

struct ThreadSystemFixture {
    ThreadSystemFixture() {
        if (!ThreadSystem::Instance().init()) {
            throw std::runtime_error("Failed to initialize ThreadSystem for world population tests");
        }
    }
    ~ThreadSystemFixture() {
        ThreadSystem::Instance().clean();
    }
};
BOOST_GLOBAL_FIXTURE(ThreadSystemFixture);

struct WorldPopulationFixture {
    WorldPopulationFixture() {
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());
        BOOST_REQUIRE(AIManager::Instance().init());
        BOOST_REQUIRE(WorldResourceManager::Instance().init());
        BOOST_REQUIRE(WorldManager::Instance().init());
        std::error_code ec;
        std::filesystem::create_directories("tests/test_data", ec);
        BOOST_REQUIRE(!ec);
        SaveGameManager::Instance().setSaveDirectory("tests/test_data");
        BOOST_REQUIRE(SaveGameManager::Instance().init());
    }

    ~WorldPopulationFixture() {
        try {
            std::filesystem::remove("tests/test_data/game_saves/slice20_restore.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_deer.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_mismatch.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_preslice.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_dup.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice24_kin.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice25_dead.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice25_live.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_herd.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_deadherd.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_older.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_mismatch.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_deadwolf.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_alldead.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_trade.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_player.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_older.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_mismatch.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_herd.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_stock.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_wolf.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_older.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice34_anon.dat");
        } catch (...) {}
        WorldManager::Instance().clean();
        WorldResourceManager::Instance().clean();
        AIManager::Instance().clean();
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        EntityDataManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        EventManager::Instance().clean();
    }
};

BOOST_FIXTURE_TEST_SUITE(WorldPopulationTestSuite, WorldPopulationFixture)

BOOST_AUTO_TEST_CASE(TestLoadNewWorldPopulatesSettlementNpcs) {
    auto& worldMgr = WorldManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const std::string worldId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE(!worldId.empty());
    BOOST_CHECK(worldMgr.isWorldPopulated(worldId));
    BOOST_CHECK_GT(worldMgr.getPopulatedNpcCount(worldId), 0u);
    BOOST_CHECK_LE(worldMgr.getPopulatedNpcCount(worldId),
        WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD);

    const auto npcs = collectNpcs();
    BOOST_REQUIRE(!npcs.empty());

    const auto settlements = worldMgr.getSettlements();
    BOOST_REQUIRE(!settlements.empty());

    size_t merchantCount = 0;
    size_t idleCount = 0;
    size_t guardCount = 0;
    size_t wanderCount = 0;
    size_t wildernessCount = 0;
    size_t wildlifeCount = 0;
    for (const auto& npc : npcs) {
        BOOST_CHECK_EQUAL(npc.behaviorType, npc.homeRole);
        BOOST_CHECK_NE(npc.homeRole, static_cast<uint8_t>(BehaviorType::None));
        if (npc.category != CreatureCategory::NPC) {
            ++wildlifeCount;
            continue;
        }
        BOOST_CHECK(npc.faction == 0 || npc.faction == 1);
        if (npc.merchant) {
            ++merchantCount;
        }
        if (npc.homeRole == static_cast<uint8_t>(BehaviorType::Idle)) {
            ++idleCount;
        }
        if (npc.homeRole == static_cast<uint8_t>(BehaviorType::Guard)) {
            ++guardCount;
        }
        if (npc.homeRole == static_cast<uint8_t>(BehaviorType::Wander)) {
            ++wanderCount;
        }
        if (npc.faction == 1) {
            BOOST_CHECK_EQUAL(npc.homeRole, static_cast<uint8_t>(BehaviorType::Chase));
            BOOST_CHECK(AIManager::Instance().getStance(1, 0) == FactionStance::Neutral);
            ++wildernessCount;
        }
    }

    BOOST_CHECK_EQUAL(merchantCount, settlements.size());
    BOOST_CHECK_EQUAL(idleCount, settlements.size());
    BOOST_CHECK_EQUAL(guardCount, 2 * settlements.size());
    BOOST_CHECK_EQUAL(wanderCount, 4 * settlements.size());
    BOOST_CHECK_LE(wildernessCount, WorldPopulation::MAX_WILDERNESS_NPCS_PER_WORLD);
    BOOST_CHECK_GT(wildlifeCount, 0u);
    BOOST_CHECK(AIManager::Instance().getStance(kMonsterFactionId, 0) == FactionStance::Hostile);
    BOOST_CHECK(AIManager::Instance().getStance(kMonsterFactionId, 1) == FactionStance::Hostile);
}

BOOST_AUTO_TEST_CASE(TestUnloadThenReloadReplacesPopulatedNpcs) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();

    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));
    const std::string firstWorldId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE(worldMgr.isWorldPopulated(firstWorldId));

    const auto firstNpcs = collectNpcs();
    BOOST_REQUIRE(!firstNpcs.empty());
    std::vector<EntityHandle> firstHandles;
    firstHandles.reserve(firstNpcs.size());
    for (const auto& npc : firstNpcs) {
        firstHandles.push_back(npc.handle);
    }

    worldMgr.unloadWorld();
    BOOST_CHECK(!worldMgr.isWorldPopulated(firstWorldId));
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(firstWorldId), 0u);
    BOOST_CHECK(worldMgr.getSettlements().empty());
    for (const EntityHandle& handle : firstHandles) {
        BOOST_CHECK_EQUAL(edm.getIndex(handle), SIZE_MAX);
    }

    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(77777)));
    const std::string secondWorldId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE(!secondWorldId.empty());
    BOOST_CHECK(worldMgr.isWorldPopulated(secondWorldId));
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(firstWorldId), 0u);
    BOOST_CHECK_GT(worldMgr.getPopulatedNpcCount(secondWorldId), 0u);

    const auto secondNpcs = collectNpcs();
    BOOST_REQUIRE(!secondNpcs.empty());
    for (const EntityHandle& handle : firstHandles) {
        BOOST_CHECK_EQUAL(edm.getIndex(handle), SIZE_MAX);
    }
    for (const auto& npc : secondNpcs) {
        BOOST_CHECK_NE(edm.getIndex(npc.handle), SIZE_MAX);
    }
}

BOOST_AUTO_TEST_CASE(TestSettlementPointQueries) {
    auto& worldMgr = WorldManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const auto settlements = worldMgr.getSettlements();
    BOOST_REQUIRE(!settlements.empty());

    const SettlementRecord& record = settlements.front();
    const auto atCenterTile = worldMgr.findSettlementAtTile(record.centerTileX, record.centerTileY);
    BOOST_REQUIRE(atCenterTile.has_value());
    BOOST_CHECK_EQUAL(atCenterTile->id, record.id);

    const float centerPixelX =
        (static_cast<float>(record.centerTileX) + 0.5f) * TILE_SIZE;
    const float centerPixelY =
        (static_cast<float>(record.centerTileY) + 0.5f) * TILE_SIZE;
    const auto atCenterPixel = worldMgr.findSettlementAtPixel(centerPixelX, centerPixelY);
    BOOST_REQUIRE(atCenterPixel.has_value());
    BOOST_CHECK_EQUAL(atCenterPixel->id, record.id);

    const int outsideTileX = record.centerTileX + record.radiusTiles + 1;
    const int outsideTileY = record.centerTileY;
    BOOST_CHECK(!worldMgr.findSettlementAtTile(outsideTileX, outsideTileY).has_value());

    const float outsidePixelX = centerPixelX + static_cast<float>(record.radiusTiles + 1) * TILE_SIZE;
    BOOST_CHECK(!worldMgr.findSettlementAtPixel(outsidePixelX, centerPixelY).has_value());
}

BOOST_AUTO_TEST_CASE(TestPauseDoesNotPopulate) {
    // GamePlayState::pause/resume never call loadNewWorld. This suite
    // asserts the populate registry is unchanged under AI pause.
    auto& worldMgr = WorldManager::Instance();
    auto& ai = AIManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const std::string worldId = worldMgr.getCurrentWorldId();
    const size_t countAfterLoad = worldMgr.getPopulatedNpcCount(worldId);
    BOOST_REQUIRE_GT(countAfterLoad, 0u);

    ai.setGlobalPause(true);
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(worldId), countAfterLoad);
    ai.setGlobalPause(false);
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(worldId), countAfterLoad);
}

BOOST_AUTO_TEST_CASE(TestDistantPopulatedNpcsRetier) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const auto npcs = collectNpcs();
    BOOST_REQUIRE(!npcs.empty());

    edm.updateSimulationTiers(Vector2D(0.0f, 0.0f), 50.0f, 100.0f);

    bool sawNonActive = false;
    for (const auto& npc : npcs) {
        const size_t idx = edm.getIndex(npc.handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        if (edm.getHotDataByIndex(idx).tier != SimulationTier::Active) {
            sawNonActive = true;
            break;
        }
    }
    BOOST_CHECK(sawNonActive);
}

BOOST_AUTO_TEST_CASE(TestUnloadDestroysHarvestablesWithoutEdmTransition) {
    // Public unload drains NPCs and immediately destroys static harvestables.
    // No EntityDataManager::prepareForStateTransition is required.
    auto& worldMgr = WorldManager::Instance();
    auto& wrm = WorldResourceManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const std::string worldId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE_GT(wrm.getHarvestableCount(worldId), 0u);
    BOOST_REQUIRE_GT(edm.getEntityCount(EntityKind::Harvestable), 0u);

    worldMgr.unloadWorld();

    BOOST_CHECK_EQUAL(wrm.getHarvestableCount(worldId), 0u);
    BOOST_CHECK_EQUAL(edm.getEntityCount(EntityKind::Harvestable), 0u);
    BOOST_CHECK(!worldMgr.isWorldPopulated(worldId));
}

BOOST_AUTO_TEST_CASE(TestSpawnNpcHelperBehaviorOverride) {
    auto& edm = EntityDataManager::Instance();

    EntityHandle guard = spawnNpc(Vector2D(32.0f, 32.0f), "Human", "Guard");
    BOOST_REQUIRE(guard.isValid());
    const size_t guardIdx = edm.getIndex(guard);
    BOOST_REQUIRE_NE(guardIdx, SIZE_MAX);
    const auto& guardData = edm.getCharacterDataByIndex(guardIdx);
    BOOST_CHECK_EQUAL(guardData.homeRole, static_cast<uint8_t>(BehaviorType::Guard));
    BOOST_CHECK_EQUAL(guardData.behaviorType, static_cast<uint8_t>(BehaviorType::Guard));

    EntityHandle warrior = spawnNpc(Vector2D(64.0f, 32.0f), "Human", "Warrior",
        Sex::Unknown, 1, "Attack");
    BOOST_REQUIRE(warrior.isValid());
    const size_t warriorIdx = edm.getIndex(warrior);
    BOOST_REQUIRE_NE(warriorIdx, SIZE_MAX);
    const auto& warriorData = edm.getCharacterDataByIndex(warriorIdx);
    BOOST_CHECK_EQUAL(warriorData.homeRole, static_cast<uint8_t>(BehaviorType::Attack));
    BOOST_CHECK_EQUAL(warriorData.behaviorType, static_cast<uint8_t>(BehaviorType::Attack));
    BOOST_CHECK_EQUAL(warriorData.faction, 1);
}

BOOST_AUTO_TEST_CASE(TestPopulatedNpcsHaveTrackedIdentity) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const auto npcs = collectNpcs();
    BOOST_REQUIRE(!npcs.empty());
    size_t trackedHumanoids = 0;
    for (const auto& npc : npcs) {
        const size_t idx = edm.getIndex(npc.handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        if (npc.category != CreatureCategory::NPC) {
            continue;
        }
        BOOST_REQUIRE(edm.isTrackedActor(idx));
        const ActorIdentity* identity = edm.getActorIdentity(idx);
        BOOST_REQUIRE(identity != nullptr);
        BOOST_CHECK_NE(identity->id, 0u);
        BOOST_CHECK_NE(identity->id, static_cast<uint32_t>(idx));
        BOOST_CHECK_EQUAL(identity->significance, ActorIdentity::SIGNIFICANCE_TRACKED);
        BOOST_CHECK_EQUAL(identity->nameLength, 0);
        ++trackedHumanoids;
    }
    BOOST_CHECK_GT(trackedHumanoids, 0u);

    const EntityHandle anonymous = edm.createNPCWithRaceClass(
        Vector2D(16.0f, 16.0f), "Human", "Guard");
    BOOST_REQUIRE(anonymous.isValid());
    BOOST_CHECK(!edm.hasActorIdentity(edm.getIndex(anonymous)));
}

BOOST_AUTO_TEST_CASE(TestClearPopulatedNpcsKeepsWorld) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const std::string worldId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE(worldMgr.isWorldPopulated(worldId));
    BOOST_REQUIRE(!worldMgr.getSettlements().empty());

    worldMgr.clearPopulatedNpcs(worldId);
    edm.processDestructionQueue();

    BOOST_CHECK(!worldMgr.isWorldPopulated(worldId));
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(worldId), 0u);
    BOOST_CHECK(worldMgr.hasActiveWorld());
    BOOST_CHECK(!worldMgr.getSettlements().empty());
    BOOST_CHECK(collectNpcs().empty());
}

BOOST_AUTO_TEST_CASE(TestPopulateFalseLoadsWorldWithoutNpcs) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& wrm = WorldResourceManager::Instance();

    WorldGenerationConfig config = makePopulatedWorldConfig(55555);
    config.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(config));

    const std::string worldId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE(!worldId.empty());
    BOOST_CHECK(!worldMgr.isWorldPopulated(worldId));
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(worldId), 0u);
    BOOST_CHECK_EQUAL(edm.getEntityCount(EntityKind::NPC), 0u);
    BOOST_CHECK(collectNpcs().empty());
    BOOST_CHECK_GT(wrm.getHarvestableCount(worldId), 0u);
    BOOST_CHECK_GT(edm.getEntityCount(EntityKind::Harvestable), 0u);
    BOOST_CHECK(!worldMgr.getSettlements().empty());
}

BOOST_AUTO_TEST_CASE(TestPopulatedMerchantHasLeashedNeed) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    // No AI update has run: each need entry's home is the NPC's spawn position.
    size_t leashedMerchants = 0;
    size_t unleashedCivilians = 0;
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(idx));
        if (npc.merchant) {
            BOOST_REQUIRE(need != nullptr);
        }
        if (need == nullptr) {
            continue;
        }
        const Vector2D position = edm.getTransformByIndex(idx).position;
        BOOST_CHECK_EQUAL(need->home.getX(), position.getX());
        BOOST_CHECK_EQUAL(need->home.getY(), position.getY());
        if (npc.merchant) {
            BOOST_CHECK_EQUAL(need->leashRadius, Behaviors::MERCHANT_FORAGE_LEASH_RADIUS);
            ++leashedMerchants;
        } else {
            BOOST_CHECK_EQUAL(need->leashRadius, 0.0f);
            ++unleashedCivilians;
        }
    }
    BOOST_CHECK_GT(leashedMerchants, 0u);
    BOOST_CHECK_GT(unleashedCivilians, 0u);
}

BOOST_AUTO_TEST_CASE(TestPopulateUsesSettlementFaction) {
    WorldData world;
    world.worldId = "settlement-faction";
    constexpr int kSize = 16;
    world.grid.assign(static_cast<size_t>(kSize), std::vector<Tile>(static_cast<size_t>(kSize)));

    SettlementRecord record;
    record.id = 1;
    record.centerTileX = 8;
    record.centerTileY = 8;
    record.radiusTiles = 5;
    record.faction = 3;
    world.settlements.push_back(record);

    std::vector<EntityHandle> handles;
    WorldPopulation::populate(world, handles);
    BOOST_REQUIRE(!handles.empty());

    auto& edm = EntityDataManager::Instance();
    size_t settlementNpcs = 0;
    for (const EntityHandle& handle : handles) {
        const size_t idx = edm.getIndex(handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        const auto& character = edm.getCharacterDataByIndex(idx);
        if (character.category != CreatureCategory::NPC) {
            continue;
        }
        BOOST_CHECK_EQUAL(character.faction, record.faction);
        ++settlementNpcs;
    }
    BOOST_CHECK_EQUAL(settlementNpcs, 7u);
}

BOOST_AUTO_TEST_CASE(TestQueryTerritoryAtVillageCenter) {
    auto& worldMgr = WorldManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const auto settlements = worldMgr.getSettlements();
    BOOST_REQUIRE(!settlements.empty());
    const SettlementRecord& record = settlements.front();

    const float centerPixelX =
        (static_cast<float>(record.centerTileX) + 0.5f) * TILE_SIZE;
    const float centerPixelY =
        (static_cast<float>(record.centerTileY) + 0.5f) * TILE_SIZE;
    const auto atCenter =
        AIManager::Instance().queryTerritoryAtPixel(centerPixelX, centerPixelY);
    BOOST_REQUIRE(atCenter.has_value());
    BOOST_CHECK_EQUAL(atCenter->settlementId, record.id);
    BOOST_CHECK_EQUAL(atCenter->faction, record.faction);

    const auto atTile = AIManager::Instance().queryTerritoryAtTile(
        record.centerTileX, record.centerTileY);
    BOOST_REQUIRE(atTile.has_value());
    BOOST_CHECK_EQUAL(atTile->settlementId, record.id);
    BOOST_CHECK_EQUAL(atTile->faction, record.faction);

    const float outsidePixelX =
        centerPixelX + static_cast<float>(record.radiusTiles + 1) * TILE_SIZE;
    BOOST_CHECK(!AIManager::Instance()
            .queryTerritoryAtPixel(outsidePixelX, centerPixelY)
            .has_value());
}

BOOST_AUTO_TEST_CASE(TestPlayerIncidentsOnPopulatedWorldIsolateFactions) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    // Populated settlement merchant (Idle, settlement faction).
    EntityHandle merchant{};
    for (const auto& npc : collectNpcs()) {
        if (npc.merchant) {
            merchant = npc.handle;
            break;
        }
    }
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIdx = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIdx, SIZE_MAX);
    BOOST_REQUIRE(edm.getBehaviorConfigRef(merchantIdx).type == BehaviorType::Idle);
    const uint8_t villageFaction = edm.getCharacterDataByIndex(merchantIdx).faction;
    BOOST_REQUIRE_NE(villageFaction, 1);
    const Vector2D merchantPos = edm.getHotDataByIndex(merchantIdx).transform.position;
    const auto village = ai.queryTerritoryAtPixel(merchantPos.getX(), merchantPos.getY());
    BOOST_REQUIRE(village.has_value());
    BOOST_REQUIRE_NE(village->settlementId, 0u);

    const EntityHandle player =
        edm.registerPlayer(990001, merchantPos + Vector2D(80.0f, 0.0f));
    BOOST_REQUIRE(player.isValid());
    ai.setPlayerHandle(player);

    // Faction-1 Warrior right next to the merchant.
    const EntityHandle warrior = spawnNpc(merchantPos + Vector2D(40.0f, 0.0f),
        "Human", "Warrior", Sex::Unknown, 1);
    BOOST_REQUIRE(warrior.isValid());

    int factionEvents = 0;
    int towardPlayerEvents = 0;
    uint8_t eventFaction = 255;
    uint32_t eventSettlement = 0;
    eventMgr.registerHandler(EventTypeId::StanceChanged, [&](const EventData& data) {
        const auto* event = dynamic_cast<const StanceChangedEvent*>(data.event.get());
        if (!event) {
            return;
        }
        if (!event->isTowardPlayer()) {
            ++factionEvents;
            return;
        }
        ++towardPlayerEvents;
        eventFaction = event->getFromFaction();
        eventSettlement = event->getSettlementId();
    });

    // Player hits the Warrior: standing with faction 1 only; no stance write.
    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, player, warrior, 10.0f);
    eventMgr.dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_CHECK(ai.getStance(villageFaction, 1) == FactionStance::Neutral);
    BOOST_CHECK(ai.getStance(1, villageFaction) == FactionStance::Neutral);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(player, 1), AIManager::PLAYER_STANDING_ASSAULT_DELTA);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(player, villageFaction), 0);
    BOOST_CHECK_EQUAL(factionEvents, 0);

    edm.updateSimulationTiers(merchantPos, 1500.0f, 3000.0f);
    for (int i = 0; i < 10; ++i) {
        ai.update(0.016f);
    }
    BOOST_CHECK(edm.getBehaviorConfigRef(merchantIdx).type == BehaviorType::Idle);
    BOOST_CHECK(ai.getStance(villageFaction, 1) == FactionStance::Neutral);
    BOOST_CHECK(ai.getStance(1, villageFaction) == FactionStance::Neutral);

    // Theft and gift against the merchant touch only the village faction's standing.
    ai.recordPlayerIncident(AIManager::PlayerIncident::Theft, player, merchant);
    ai.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, merchant);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(player, villageFaction),
        AIManager::PLAYER_STANDING_THEFT_DELTA + AIManager::PLAYER_STANDING_GIFT_DELTA);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(player, 1), AIManager::PLAYER_STANDING_ASSAULT_DELTA);
    BOOST_CHECK_EQUAL(towardPlayerEvents, 0);

    // Crossing the Hostile threshold inside the village reports that settlement.
    while (ai.getPlayerRelation(villageFaction) != FactionStance::Hostile) {
        ai.recordPlayerIncident(AIManager::PlayerIncident::Theft, player, merchant);
    }
    BOOST_CHECK_EQUAL(towardPlayerEvents, 1);
    BOOST_CHECK_EQUAL(eventFaction, villageFaction);
    BOOST_CHECK_EQUAL(eventSettlement, village->settlementId);
    BOOST_CHECK_EQUAL(factionEvents, 0);
    BOOST_CHECK(ai.getPlayerRelation(1) == FactionStance::Neutral);
}

BOOST_AUTO_TEST_CASE(TestNpcCombatStanceEventCarriesTerritorySettlement) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle merchant{};
    for (const auto& npc : collectNpcs()) {
        if (npc.merchant) {
            merchant = npc.handle;
            break;
        }
    }
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIdx = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIdx, SIZE_MAX);
    const uint8_t villageFaction = edm.getCharacterDataByIndex(merchantIdx).faction;
    BOOST_REQUIRE_NE(villageFaction, 1);
    const Vector2D merchantPos = edm.getHotDataByIndex(merchantIdx).transform.position;
    const auto village = ai.queryTerritoryAtPixel(merchantPos.getX(), merchantPos.getY());
    BOOST_REQUIRE(village.has_value());
    BOOST_REQUIRE_NE(village->settlementId, 0u);

    std::vector<uint32_t> factionEventSettlements;
    int towardPlayerEvents = 0;
    eventMgr.registerHandler(EventTypeId::StanceChanged, [&](const EventData& data) {
        const auto* event = dynamic_cast<const StanceChangedEvent*>(data.event.get());
        if (!event) {
            return;
        }
        if (event->isTowardPlayer()) {
            ++towardPlayerEvents;
            return;
        }
        factionEventSettlements.push_back(event->getSettlementId());
    });

    // A faction-1 NPC hits the village merchant inside the village: both
    // directed cells turn Hostile and both events carry the village id.
    const EntityHandle raider = spawnNpc(merchantPos + Vector2D(20.0f, 0.0f),
        "Human", "Warrior", Sex::Unknown, 1);
    BOOST_REQUIRE(raider.isValid());
    auto villageHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, raider, merchant, 10.0f);
    eventMgr.dispatchEvent(villageHit, EventManager::DispatchMode::Immediate);
    BOOST_CHECK(ai.isHostileTo(villageFaction, 1));
    BOOST_CHECK(ai.isHostileTo(1, villageFaction));
    BOOST_REQUIRE_EQUAL(factionEventSettlements.size(), 2u);
    BOOST_CHECK_EQUAL(factionEventSettlements[0], village->settlementId);
    BOOST_CHECK_EQUAL(factionEventSettlements[1], village->settlementId);

    // A wilderness hit (victim outside every settlement) carries 0.
    std::optional<Vector2D> wildernessPos;
    for (int ty = 1; ty < 99 && !wildernessPos; ty += 7) {
        for (int tx = 1; tx < 99; tx += 7) {
            const Vector2D pos((static_cast<float>(tx) + 0.5f) * TILE_SIZE,
                (static_cast<float>(ty) + 0.5f) * TILE_SIZE);
            if (!ai.queryTerritoryAtPixel(pos.getX(), pos.getY()).has_value()) {
                wildernessPos = pos;
                break;
            }
        }
    }
    BOOST_REQUIRE(wildernessPos.has_value());
    const EntityHandle wildAttacker = spawnNpc(*wildernessPos, "Human", "Warrior",
        Sex::Unknown, 2);
    const EntityHandle wildVictim = spawnNpc(*wildernessPos + Vector2D(20.0f, 0.0f),
        "Human", "Warrior", Sex::Unknown, 3);
    BOOST_REQUIRE(wildAttacker.isValid());
    BOOST_REQUIRE(wildVictim.isValid());
    const size_t wildVictimIdx = edm.getIndex(wildVictim);
    BOOST_REQUIRE_NE(wildVictimIdx, SIZE_MAX);
    const Vector2D wildVictimPos = edm.getHotDataByIndex(wildVictimIdx).transform.position;
    BOOST_REQUIRE(!ai.queryTerritoryAtPixel(wildVictimPos.getX(), wildVictimPos.getY())
            .has_value());

    factionEventSettlements.clear();
    auto wildHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, wildAttacker, wildVictim, 10.0f);
    eventMgr.dispatchEvent(wildHit, EventManager::DispatchMode::Immediate);
    BOOST_CHECK(ai.isHostileTo(3, 2));
    BOOST_CHECK(ai.isHostileTo(2, 3));
    BOOST_REQUIRE_EQUAL(factionEventSettlements.size(), 2u);
    BOOST_CHECK_EQUAL(factionEventSettlements[0], 0u);
    BOOST_CHECK_EQUAL(factionEventSettlements[1], 0u);
    BOOST_CHECK_EQUAL(towardPlayerEvents, 0);
}

BOOST_AUTO_TEST_CASE(TestLoadNewWorldPlacesWildlifeWithIdentityAndScore) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const auto npcs = collectNpcs();
    BOOST_REQUIRE(!npcs.empty());

    size_t monsterCount = 0;
    size_t animalCount = 0;
    bool sawWolf = false;
    bool sawDeer = false;
    BOOST_REQUIRE(edm.getMonsterTypeInfo("Dragon") != nullptr);
    for (const auto& npc : npcs) {
        const size_t idx = edm.getIndex(npc.handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        if (npc.category == CreatureCategory::Monster) {
            ++monsterCount;
            const MonsterTypeInfo* monsterType = edm.getMonsterTypeInfoById(npc.typeId);
            BOOST_REQUIRE(monsterType != nullptr);
            BOOST_CHECK(monsterType->name == "Goblin" || monsterType->name == "Skeleton" ||
                monsterType->name == "Slime");
            BOOST_CHECK_NE(monsterType->name, "Dragon");
            BOOST_REQUIRE(edm.isTrackedActor(idx));
            const ActorIdentity* identity = edm.getActorIdentity(idx);
            BOOST_REQUIRE(identity != nullptr);
            BOOST_CHECK_EQUAL(identity->nameLength, 0);
            BOOST_CHECK_EQUAL(identity->significance, ActorIdentity::SIGNIFICANCE_TRACKED);
            BOOST_CHECK(edm.hasPlayerCreatureRelation(idx));
        } else if (npc.category == CreatureCategory::Animal) {
            ++animalCount;
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            BOOST_REQUIRE(species != nullptr);
            BOOST_CHECK(edm.hasPlayerCreatureRelation(idx));
            if (species->predator) {
                BOOST_REQUIRE(edm.isTrackedActor(idx));
                const ActorIdentity* identity = edm.getActorIdentity(idx);
                BOOST_REQUIRE(identity != nullptr);
                BOOST_CHECK_EQUAL(identity->nameLength, 0);
                if (species->name == "Wolf") {
                    sawWolf = true;
                    BOOST_CHECK_EQUAL(ai.getPlayerCreatureScore(idx),
                        AIManager::PLAYER_STANDING_HOSTILE_AT);
                    BOOST_CHECK(ai.getPlayerCreatureRelation(idx) == FactionStance::Hostile);
                }
            } else {
                BOOST_CHECK(!edm.hasActorIdentity(idx));
                if (species->name == "Deer") {
                    sawDeer = true;
                    BOOST_CHECK_EQUAL(ai.getPlayerCreatureScore(idx), 0);
                    BOOST_CHECK(ai.getPlayerCreatureRelation(idx) == FactionStance::Neutral);
                }
            }
        }
    }

    BOOST_CHECK_GT(monsterCount, 0u);
    BOOST_CHECK_GT(monsterCount + animalCount, 0u);
    BOOST_CHECK_LE(animalCount, WorldPopulation::MAX_WILDERNESS_ANIMALS_PER_WORLD);
    BOOST_CHECK_LE(monsterCount, WorldPopulation::MAX_WILDERNESS_MONSTERS_PER_WORLD);
    BOOST_CHECK_LE(worldMgr.getPopulatedNpcCount(worldMgr.getCurrentWorldId()),
        WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD);
    BOOST_REQUIRE(sawWolf);
    BOOST_REQUIRE(sawDeer);

    const EntityHandle anonymousDeer = edm.createAnimal(
        Vector2D(16.0f, 16.0f), "Deer", "Adult");
    BOOST_REQUIRE(anonymousDeer.isValid());
    BOOST_CHECK(!edm.hasActorIdentity(edm.getIndex(anonymousDeer)));
}

BOOST_AUTO_TEST_CASE(TestUnloadThenReloadReplacesWildlife) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    std::vector<EntityHandle> firstWildlife;
    for (const auto& npc : collectNpcs()) {
        if (npc.category == CreatureCategory::Monster ||
            npc.category == CreatureCategory::Animal) {
            firstWildlife.push_back(npc.handle);
        }
    }
    BOOST_REQUIRE(!firstWildlife.empty());
    const std::string firstWorldId = worldMgr.getCurrentWorldId();

    worldMgr.unloadWorld();
    BOOST_CHECK(!worldMgr.isWorldPopulated(firstWorldId));
    for (const EntityHandle& handle : firstWildlife) {
        BOOST_CHECK_EQUAL(edm.getIndex(handle), SIZE_MAX);
    }

    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(77777)));
    const std::string secondWorldId = worldMgr.getCurrentWorldId();
    BOOST_CHECK(worldMgr.isWorldPopulated(secondWorldId));
    size_t secondWildlife = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category == CreatureCategory::Monster ||
            npc.category == CreatureCategory::Animal) {
            ++secondWildlife;
            BOOST_CHECK_NE(edm.getIndex(npc.handle), SIZE_MAX);
        }
    }
    BOOST_CHECK_GT(secondWildlife, 0u);
    for (const EntityHandle& handle : firstWildlife) {
        BOOST_CHECK_EQUAL(edm.getIndex(handle), SIZE_MAX);
    }
}

void fillDiscoveryBlob(DiscoverySaveBlob& blob) {
    auto& worldMgr = WorldManager::Instance();
    std::string worldId;
    int chunksX = 0;
    int chunksY = 0;
    BOOST_REQUIRE(worldMgr.copyDiscovery(worldId, chunksX, chunksY, blob.bytes));
    blob.worldId = worldId;
    blob.chunksX = static_cast<uint16_t>(chunksX);
    blob.chunksY = static_cast<uint16_t>(chunksY);
}

void fillStandingBlob(PlayerStandingSaveBlob& blob, EntityHandle player) {
    blob.worldId = WorldManager::Instance().getCurrentWorldId();
    auto& ai = AIManager::Instance();
    for (uint8_t faction = 0; faction < AIManager::MAX_FACTIONS; ++faction) {
        blob.scores[faction] = ai.getPlayerStanding(player, faction);
    }
}

[[nodiscard]] size_t countLiveActorId(uint32_t actorId) {
    auto& edm = EntityDataManager::Instance();
    size_t count = 0;
    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    for (size_t i = 0; i < identities.size(); ++i) {
        if (identities[i].id != actorId) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(owners[i]);
        if (handle.isValid() && edm.getIndex(handle) != SIZE_MAX) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] size_t findLiveActorIndex(uint32_t actorId) {
    auto& edm = EntityDataManager::Instance();
    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    for (size_t i = 0; i < identities.size(); ++i) {
        if (identities[i].id != actorId) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(owners[i]);
        if (handle.isValid() && edm.getIndex(handle) != SIZE_MAX) {
            return owners[i];
        }
    }
    return SIZE_MAX;
}

void writeVersion3StandingSlot(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    BOOST_REQUIRE(writer.writeString(discovery.worldId));
    BOOST_REQUIRE(writer.write(discovery.chunksX));
    BOOST_REQUIRE(writer.write(discovery.chunksY));
    const uint32_t byteCount = static_cast<uint32_t>(discovery.bytes.size());
    BOOST_REQUIRE(writer.write(byteCount));
    if (byteCount > 0) {
        file.write(reinterpret_cast<const char*>(discovery.bytes.data()),
            static_cast<std::streamsize>(byteCount));
        BOOST_REQUIRE(file.good());
    }
    BOOST_REQUIRE(writer.writeString(standing.worldId));
    const uint8_t scoreCount = static_cast<uint8_t>(standing.scores.size());
    BOOST_REQUIRE(writer.write(scoreCount));
    for (int8_t score : standing.scores) {
        BOOST_REQUIRE(writer.write(score));
    }
    const std::streampos dataEnd = file.tellp();
    const uint32_t dataSize = static_cast<uint32_t>(dataEnd - dataStart);
    file.seekp(0);
    SaveGameHeader header{};
    const char signature[9] = {'F', 'O', 'R', 'G', 'E', 'S', 'A', 'V', 'E'};
    std::memcpy(header.signature, signature, 9);
    header.version = 3;
    header.timestamp = std::time(nullptr);
    header.dataSize = dataSize;
    file.write(reinterpret_cast<const char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
}

BOOST_AUTO_TEST_CASE(TestRestoreTrackedWolfAndVillagerThenPopulate) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& saves = SaveGameManager::Instance();

    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle wolf{};
    EntityHandle villager{};
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        if (!wolf.isValid() && npc.category == CreatureCategory::Animal) {
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            if (species != nullptr && species->name == "Wolf" && edm.isTrackedActor(idx)) {
                wolf = npc.handle;
            }
        }
        if (!villager.isValid() && npc.category == CreatureCategory::NPC) {
            const std::string_view className =
                edm.getClassName(edm.getCharacterDataByIndex(idx).subtypeId);
            if (className == "Villager") {
                villager = npc.handle;
            }
        }
    }
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(villager.isValid());

    const size_t wolfIdx = edm.getIndex(wolf);
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE_NE(wolfIdx, SIZE_MAX);
    BOOST_REQUIRE_NE(villagerIdx, SIZE_MAX);

    const ActorIdentity* wolfIdentity = edm.getActorIdentity(wolfIdx);
    BOOST_REQUIRE(wolfIdentity != nullptr);
    ActorIdentitySpec namedWolf{};
    namedWolf.id = wolfIdentity->id;
    namedWolf.significance = ActorIdentity::SIGNIFICANCE_TRACKED;
    namedWolf.nameLength = 3;
    namedWolf.name[0] = 'R';
    namedWolf.name[1] = 'i';
    namedWolf.name[2] = 'p';
    edm.storeActorIdentity(wolfIdx, namedWolf);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    ai.setPlayerHandle(playerHandle);
    BOOST_CHECK_EQUAL(ai.getPlayerCreatureScore(wolfIdx), AIManager::PLAYER_STANDING_HOSTILE_AT);
    ai.recordPlayerIncident(AIManager::PlayerIncident::Gift, playerHandle, wolf);
    const int8_t wolfScoreAfterGift = ai.getPlayerCreatureScore(wolfIdx);

    BOOST_REQUIRE(edm.hasNpcNeed(wolfIdx));
    BOOST_REQUIRE(edm.hasNpcNeed(villagerIdx));
    edm.setNpcNeedPressure(wolfIdx, 0.8f);
    edm.setNpcNeedPressure(villagerIdx, 0.4f);

    const uint32_t savedWolfId = edm.getActorIdentity(wolfIdx)->id;
    const uint32_t savedVillagerId = edm.getActorIdentity(villagerIdx)->id;
    const Vector2D savedWolfPos = edm.getTransformByIndex(wolfIdx).position;
    const Vector2D savedVillagerPos = edm.getTransformByIndex(villagerIdx).position;
    const uint8_t villagerFaction = edm.getCharacterDataByIndex(villagerIdx).faction;
    const int8_t savedWolfScore = ai.getPlayerCreatureScore(wolfIdx);
    BOOST_CHECK_EQUAL(savedWolfScore, wolfScoreAfterGift);
    const float savedWolfPressure = edm.getNpcNeedPressure(wolfIdx);
    const float savedVillagerPressure = edm.getNpcNeedPressure(villagerIdx);
    BOOST_CHECK_CLOSE(savedWolfPressure, 0.8f, 0.001f);
    BOOST_CHECK_CLOSE(savedVillagerPressure, 0.4f, 0.001f);

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    fillStandingBlob(standing, playerHandle);
    const int8_t savedVillagerStanding = standing.scores[villagerFaction];
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_REQUIRE(saves.save("slice20_restore.dat", player, discovery, standing, actors));

    const EntityHandle firstDeer = [&]() {
        for (const auto& npc : collectNpcs()) {
            if (npc.category != CreatureCategory::Animal) {
                continue;
            }
            const size_t idx = edm.getIndex(npc.handle);
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            if (species != nullptr && species->name == "Deer" && !edm.hasActorIdentity(idx)) {
                return npc.handle;
            }
        }
        return EntityHandle{};
    }();
    BOOST_REQUIRE(firstDeer.isValid());

    worldMgr.unloadWorld();
    BOOST_CHECK_EQUAL(edm.getIndex(wolf), SIZE_MAX);
    BOOST_CHECK_EQUAL(edm.getIndex(villager), SIZE_MAX);
    BOOST_CHECK_EQUAL(edm.getIndex(firstDeer), SIZE_MAX);

    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));
    BOOST_CHECK_EQUAL(edm.getEntityCount(EntityKind::NPC), 0u);

    Player loadedPlayer;
    loadedPlayer.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_restore.dat", loadedPlayer, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_REQUIRE(worldMgr.restoreDiscovery(loadedDiscovery.worldId, loadedDiscovery.chunksX,
        loadedDiscovery.chunksY, loadedDiscovery.bytes));

    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    BOOST_REQUIRE(!restoredHandles.empty());
    worldMgr.populateWorldEntities(restoredHandles);

    Player restoredPlayer;
    restoredPlayer.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle restoredPlayerHandle = restoredPlayer.getHandle();
    BOOST_REQUIRE(restoredPlayerHandle.isValid());
    ai.restorePlayerFactionStanding(restoredPlayerHandle, loadedStanding.worldId,
        loadedStanding.scores, worldMgr.getCurrentWorldId());
    ai.setPlayerHandle(restoredPlayerHandle);

    const size_t restoredWolfIdx = findLiveActorIndex(savedWolfId);
    BOOST_REQUIRE_NE(restoredWolfIdx, SIZE_MAX);
    const ActorIdentity* restoredWolfIdentity = edm.getActorIdentity(restoredWolfIdx);
    BOOST_REQUIRE(restoredWolfIdentity != nullptr);
    BOOST_CHECK_EQUAL(restoredWolfIdentity->nameLength, 3);
    BOOST_CHECK_EQUAL(restoredWolfIdentity->name[0], 'R');
    BOOST_CHECK_EQUAL(restoredWolfIdentity->name[1], 'i');
    BOOST_CHECK_EQUAL(restoredWolfIdentity->name[2], 'p');
    const Vector2D restoredWolfPos = edm.getTransformByIndex(restoredWolfIdx).position;
    BOOST_CHECK_CLOSE(restoredWolfPos.getX(), savedWolfPos.getX(), 0.001f);
    BOOST_CHECK_CLOSE(restoredWolfPos.getY(), savedWolfPos.getY(), 0.001f);
    BOOST_CHECK_EQUAL(ai.getPlayerCreatureScore(restoredWolfIdx), savedWolfScore);
    BOOST_CHECK_CLOSE(edm.getNpcNeedPressure(restoredWolfIdx), 0.8f, 0.001f);

    const size_t restoredVillagerIdx = findLiveActorIndex(savedVillagerId);
    BOOST_REQUIRE_NE(restoredVillagerIdx, SIZE_MAX);
    const Vector2D restoredVillagerPos = edm.getTransformByIndex(restoredVillagerIdx).position;
    BOOST_CHECK_CLOSE(restoredVillagerPos.getX(), savedVillagerPos.getX(), 0.001f);
    BOOST_CHECK_CLOSE(restoredVillagerPos.getY(), savedVillagerPos.getY(), 0.001f);
    BOOST_CHECK_CLOSE(edm.getNpcNeedPressure(restoredVillagerIdx), 0.4f, 0.001f);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(restoredPlayerHandle, villagerFaction),
        savedVillagerStanding);

    BOOST_CHECK_EQUAL(countLiveActorId(savedWolfId), 1u);
    BOOST_CHECK_EQUAL(countLiveActorId(savedVillagerId), 1u);

    bool sawAnonymousDeer = false;
    size_t animalCount = 0;
    size_t monsterCount = 0;
    size_t wildlifeCount = 0;
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        if (npc.category == CreatureCategory::Animal) {
            ++animalCount;
            ++wildlifeCount;
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            if (species != nullptr && species->name == "Deer") {
                BOOST_CHECK(!edm.hasActorIdentity(idx));
                sawAnonymousDeer = true;
            }
        } else if (npc.category == CreatureCategory::Monster) {
            ++monsterCount;
            ++wildlifeCount;
        }
    }
    BOOST_CHECK(sawAnonymousDeer);
    BOOST_CHECK_EQUAL(edm.getIndex(firstDeer), SIZE_MAX);
    BOOST_CHECK_LE(worldMgr.getPopulatedNpcCount(worldMgr.getCurrentWorldId()), 256u);
    BOOST_CHECK_LE(animalCount, 32u);
    BOOST_CHECK_LE(monsterCount, 16u);
    BOOST_CHECK_GT(monsterCount, 0u);
    BOOST_CHECK_GT(wildlifeCount, 0u);
}

BOOST_AUTO_TEST_CASE(TestAnonymousDeerDoesNotKeepHandleAcrossReload) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle deer{};
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Deer") {
            BOOST_CHECK(!edm.hasActorIdentity(idx));
            deer = npc.handle;
            break;
        }
    }
    BOOST_REQUIRE(deer.isValid());

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_REQUIRE(saves.save("slice20_deer.dat", player, discovery, standing, actors));

    worldMgr.unloadWorld();
    BOOST_CHECK_EQUAL(edm.getIndex(deer), SIZE_MAX);

    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_deer.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    worldMgr.populateWorldEntities(restoredHandles);

    BOOST_CHECK_EQUAL(edm.getIndex(deer), SIZE_MAX);
    bool sawAnonymousDeer = false;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Deer") {
            BOOST_CHECK(!edm.hasActorIdentity(idx));
            sawAnonymousDeer = true;
            break;
        }
    }
    BOOST_CHECK(sawAnonymousDeer);
}

BOOST_AUTO_TEST_CASE(TestWorldIdMismatchDropsActorsAndPopulatesFresh) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    uint32_t savedWolfId = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Wolf" && edm.isTrackedActor(idx)) {
            savedWolfId = edm.getActorIdentity(idx)->id;
            break;
        }
    }
    BOOST_REQUIRE_NE(savedWolfId, 0u);

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_REQUIRE(saves.save("slice20_mismatch.dat", player, discovery, standing, actors));

    worldMgr.unloadWorld();

    WorldGenerationConfig worldB = makePopulatedWorldConfig(77777);
    worldB.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(worldB));
    const std::string worldBId = worldMgr.getCurrentWorldId();
    BOOST_REQUIRE(!worldBId.empty());
    BOOST_CHECK_NE(worldBId, actors.worldId);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_mismatch.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));

    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldBId, restoredHandles);
    BOOST_CHECK(restoredHandles.empty());
    worldMgr.populateWorldEntities(restoredHandles);

    BOOST_CHECK_EQUAL(countLiveActorId(savedWolfId), 0u);
    size_t merchantCount = 0;
    bool sawAnonymousDeer = false;
    for (const auto& npc : collectNpcs()) {
        if (npc.merchant) {
            ++merchantCount;
        }
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Deer") {
            BOOST_CHECK(!edm.hasActorIdentity(idx));
            sawAnonymousDeer = true;
        }
    }
    BOOST_CHECK_EQUAL(merchantCount, worldMgr.getSettlements().size());
    BOOST_CHECK(sawAnonymousDeer);
}

BOOST_AUTO_TEST_CASE(TestPreSliceSlotPopulatesFreshAndKeepsStanding) {
    auto& worldMgr = WorldManager::Instance();
    auto& ai = AIManager::Instance();
    auto& saves = SaveGameManager::Instance();

    WorldGenerationConfig config = makePopulatedWorldConfig(55555);
    config.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(config));

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    standing.scores[1] = -50;
    writeVersion3StandingSlot("slice20_preslice.dat", source, discovery, standing);

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadNewWorld(config));

    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_preslice.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_CHECK(loadedActors.worldId.empty());
    BOOST_CHECK(loadedActors.records.empty());

    Player player;
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    ai.restorePlayerFactionStanding(playerHandle, loadedStanding.worldId, loadedStanding.scores,
        worldMgr.getCurrentWorldId());
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(playerHandle, 1), -50);

    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    BOOST_CHECK(restoredHandles.empty());
    worldMgr.populateWorldEntities(restoredHandles);

    BOOST_CHECK(worldMgr.isWorldPopulated(worldMgr.getCurrentWorldId()));
    BOOST_CHECK_GT(worldMgr.getPopulatedNpcCount(worldMgr.getCurrentWorldId()), 0u);
    BOOST_CHECK(!collectNpcs().empty());
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(playerHandle, 1), -50);
}

BOOST_AUTO_TEST_CASE(TestPopulateSkipDoesNotDuplicateRestoredId) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    uint32_t savedVillagerId = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::NPC) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const std::string_view className =
            edm.getClassName(edm.getCharacterDataByIndex(idx).subtypeId);
        if (className == "Villager" && edm.isTrackedActor(idx)) {
            savedVillagerId = edm.getActorIdentity(idx)->id;
            break;
        }
    }
    BOOST_REQUIRE_NE(savedVillagerId, 0u);

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_REQUIRE(saves.save("slice20_dup.dat", player, discovery, standing, actors));

    worldMgr.unloadWorld();

    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_dup.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));

    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    BOOST_REQUIRE(!restoredHandles.empty());
    worldMgr.populateWorldEntities(restoredHandles);

    BOOST_CHECK_EQUAL(countLiveActorId(savedVillagerId), 1u);
    size_t merchantCount = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.merchant) {
            ++merchantCount;
        }
    }
    BOOST_CHECK_EQUAL(merchantCount, worldMgr.getSettlements().size());
}

BOOST_AUTO_TEST_CASE(TestRestoreTrackedPupRecomputesFollowLeader) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(GameTimeManager::Instance().init());

    WorldGenerationConfig config = makePopulatedWorldConfig(55555);
    config.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(config));

    const Vector2D adultPos(400.0f, 400.0f);
    const Vector2D pupPos(460.0f, 400.0f);
    const Vector2D villagerPos(520.0f, 400.0f);
    const EntityHandle adult = VoidLight::spawnAnimal(adultPos, "Wolf", "Adult");
    const EntityHandle pup = VoidLight::spawnAnimal(pupPos, "Wolf", "Pup");
    const EntityHandle villager = VoidLight::spawnNpc(villagerPos, "Human", "Villager");
    BOOST_REQUIRE(adult.isValid());
    BOOST_REQUIRE(pup.isValid());
    BOOST_REQUIRE(villager.isValid());

    const size_t adultIdx = edm.getIndex(adult);
    const size_t pupIdx = edm.getIndex(pup);
    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE_NE(adultIdx, SIZE_MAX);
    BOOST_REQUIRE_NE(pupIdx, SIZE_MAX);
    BOOST_REQUIRE_NE(villagerIdx, SIZE_MAX);
    BOOST_REQUIRE(edm.isTrackedActor(adultIdx));
    BOOST_REQUIRE(edm.isTrackedActor(pupIdx));
    BOOST_REQUIRE(edm.isTrackedActor(villagerIdx));

    const uint32_t savedAdultId = edm.getActorIdentity(adultIdx)->id;
    const uint32_t savedPupId = edm.getActorIdentity(pupIdx)->id;
    const uint32_t savedVillagerId = edm.getActorIdentity(villagerIdx)->id;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    fillStandingBlob(standing, player.getHandle());
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_REQUIRE_GE(actors.records.size(), 3u);
    bool sawPup = false;
    bool sawAdult = false;
    bool sawVillager = false;
    for (const TrackedActorSaveRecord& record : actors.records) {
        if (record.id == savedPupId) {
            sawPup = true;
        }
        if (record.id == savedAdultId) {
            sawAdult = true;
        }
        if (record.id == savedVillagerId) {
            sawVillager = true;
        }
    }
    BOOST_REQUIRE(sawPup);
    BOOST_REQUIRE(sawAdult);
    BOOST_REQUIRE(sawVillager);
    const TrackedActorSaveRecord* pupRecord = nullptr;
    const TrackedActorSaveRecord* adultRecord = nullptr;
    for (const TrackedActorSaveRecord& record : actors.records) {
        if (record.id == savedPupId) {
            pupRecord = &record;
        }
        if (record.id == savedAdultId) {
            adultRecord = &record;
        }
    }
    BOOST_REQUIRE(pupRecord != nullptr);
    BOOST_REQUIRE(adultRecord != nullptr);
    BOOST_CHECK_EQUAL(pupRecord->category, static_cast<uint8_t>(CreatureCategory::Animal));
    BOOST_CHECK_CLOSE(pupRecord->posX, pupPos.getX(), 0.1f);
    BOOST_CHECK_CLOSE(pupRecord->posY, pupPos.getY(), 0.1f);
    BOOST_CHECK_CLOSE(adultRecord->posX, adultPos.getX(), 0.1f);
    BOOST_CHECK_CLOSE(adultRecord->posY, adultPos.getY(), 0.1f);
    BOOST_REQUIRE(saves.save("slice24_kin.dat", player, discovery, standing, actors));

    edm.destroyEntity(adult);
    edm.destroyEntity(pup);
    edm.destroyEntity(villager);
    edm.processDestructionQueue();
    worldMgr.unloadWorld();
    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));

    Player loadedPlayer;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice24_kin.dat", loadedPlayer, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), actors.records.size());
    const TrackedActorSaveRecord* loadedPupRecord = nullptr;
    for (const TrackedActorSaveRecord& record : loadedActors.records) {
        if (record.id == savedPupId) {
            loadedPupRecord = &record;
        }
    }
    BOOST_REQUIRE(loadedPupRecord != nullptr);
    BOOST_CHECK_EQUAL(loadedPupRecord->category, pupRecord->category);
    BOOST_CHECK_EQUAL(loadedPupRecord->typeId, pupRecord->typeId);
    BOOST_CHECK_EQUAL(loadedPupRecord->subtypeId, pupRecord->subtypeId);
    BOOST_CHECK_CLOSE(loadedPupRecord->posX, pupRecord->posX, 0.1f);
    BOOST_CHECK_CLOSE(loadedPupRecord->posY, pupRecord->posY, 0.1f);

    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    BOOST_REQUIRE(!restoredHandles.empty());
    worldMgr.populateWorldEntities(restoredHandles);

    const size_t restoredAdultIdx = findLiveActorIndex(savedAdultId);
    const size_t restoredPupIdx = findLiveActorIndex(savedPupId);
    const size_t restoredVillagerIdx = findLiveActorIndex(savedVillagerId);
    BOOST_REQUIRE_NE(restoredAdultIdx, SIZE_MAX);
    BOOST_REQUIRE_NE(restoredPupIdx, SIZE_MAX);
    BOOST_REQUIRE_NE(restoredVillagerIdx, SIZE_MAX);

    const EntityHandle restoredAdult = edm.getHandle(restoredAdultIdx);
    for (int i = 0; i < 16 &&
        edm.getMemoryData(restoredPupIdx).lastTarget != restoredAdult;
        ++i) {
        AIManager::Instance().update(0.1f);
    }
    BOOST_CHECK(edm.getMemoryData(restoredPupIdx).lastTarget == restoredAdult);
    BOOST_CHECK_EQUAL(
        static_cast<int>(edm.getBehaviorConfigRef(restoredPupIdx).type),
        static_cast<int>(BehaviorType::Follow));
    BOOST_CHECK(!edm.getMemoryData(restoredVillagerIdx).lastTarget.isValid());
    BOOST_CHECK_NE(
        static_cast<int>(edm.getBehaviorConfigRef(restoredVillagerIdx).type),
        static_cast<int>(BehaviorType::Follow));

    std::filesystem::remove("tests/test_data/game_saves/slice24_kin.dat");
}

BOOST_AUTO_TEST_CASE(TestPopulatedVillagerDoesNotKinFollow) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle villager{};
    EntityHandle neighbor{};
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::NPC) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const std::string_view className =
            edm.getClassName(edm.getCharacterDataByIndex(idx).subtypeId);
        if (className != "Villager") {
            continue;
        }
        if (!villager.isValid()) {
            villager = npc.handle;
        } else if (!neighbor.isValid()) {
            neighbor = npc.handle;
            break;
        }
    }
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(neighbor.isValid());

    const size_t villagerIdx = edm.getIndex(villager);
    BOOST_REQUIRE_NE(villagerIdx, SIZE_MAX);
    BOOST_CHECK_NE(static_cast<int>(edm.getBehaviorConfigRef(villagerIdx).type),
        static_cast<int>(BehaviorType::Follow));
    BOOST_CHECK(!edm.getMemoryData(villagerIdx).lastTarget.isValid());
    BOOST_CHECK(edm.getMemoryData(villagerIdx).lastTarget != neighbor);

    BOOST_REQUIRE(GameTimeManager::Instance().init());
    const BehaviorType assigned =
        static_cast<BehaviorType>(edm.getBehaviorConfigRef(villagerIdx).type);
    for (int i = 0; i < 16; ++i) {
        AIManager::Instance().update(0.1f);
    }
    BOOST_CHECK_EQUAL(
        static_cast<int>(edm.getBehaviorConfigRef(villagerIdx).type),
        static_cast<int>(assigned));
    BOOST_CHECK_NE(
        static_cast<int>(edm.getBehaviorConfigRef(villagerIdx).type),
        static_cast<int>(BehaviorType::Follow));
    BOOST_CHECK(!edm.getMemoryData(villagerIdx).lastTarget.isValid());
    BOOST_CHECK(edm.getMemoryData(villagerIdx).lastTarget != neighbor);
}

BOOST_AUTO_TEST_CASE(TestDeadTrackedWolfDoesNotRestore) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle wolf{};
    EntityHandle villager{};
    EntityHandle deer{};
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        if (!wolf.isValid() && npc.category == CreatureCategory::Animal) {
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            if (species != nullptr && species->name == "Wolf" && edm.isTrackedActor(idx)) {
                wolf = npc.handle;
            }
        }
        if (!villager.isValid() && npc.category == CreatureCategory::NPC) {
            const std::string_view className =
                edm.getClassName(edm.getCharacterDataByIndex(idx).subtypeId);
            if (className == "Villager") {
                villager = npc.handle;
            }
        }
        if (!deer.isValid() && npc.category == CreatureCategory::Animal) {
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            if (species != nullptr && species->name == "Deer" && !edm.hasActorIdentity(idx)) {
                deer = npc.handle;
            }
        }
    }
    BOOST_REQUIRE(wolf.isValid());
    BOOST_REQUIRE(villager.isValid());
    BOOST_REQUIRE(deer.isValid());

    const size_t wolfIdx = edm.getIndex(wolf);
    const size_t villagerIdx = edm.getIndex(villager);
    const uint32_t savedWolfId = edm.getActorIdentity(wolfIdx)->id;
    const uint32_t savedVillagerId = edm.getActorIdentity(villagerIdx)->id;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());

    auto wolfHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, wolf, 10000.0f);
    eventMgr.dispatchEvent(wolfHit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(wolfHit->wasLethal());
    auto deerHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, deer, 10000.0f);
    eventMgr.dispatchEvent(deerHit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(deerHit->wasLethal());
    edm.processDestructionQueue();

    TrackedActorSaveBlob captured;
    captureTrackedActors(worldMgr.getCurrentWorldId(), captured);
    bool sawDeadWolf = false;
    bool sawAnonymousDeer = false;
    for (const TrackedActorSaveRecord& record : captured.records) {
        if (record.id == savedWolfId) {
            sawDeadWolf = true;
            BOOST_CHECK_EQUAL(record.dead, 1);
        }
        if (record.category == static_cast<uint8_t>(CreatureCategory::Animal) &&
            record.id != savedWolfId) {
            const SpeciesInfo* species = edm.getSpeciesInfoById(record.typeId);
            if (species != nullptr && species->name == "Deer") {
                sawAnonymousDeer = true;
            }
        }
    }
    BOOST_CHECK(sawDeadWolf);
    BOOST_CHECK(!sawAnonymousDeer);

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    fillStandingBlob(standing, playerHandle);
    BOOST_REQUIRE(saves.save("slice25_dead.dat", player, discovery, standing, captured));

    worldMgr.unloadWorld();
    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));

    Player loadedPlayer;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice25_dead.dat", loadedPlayer, loadedDiscovery, loadedStanding,
        loadedActors));
    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    worldMgr.populateWorldEntities(restoredHandles);

    BOOST_CHECK_EQUAL(findLiveActorIndex(savedWolfId), SIZE_MAX);
    BOOST_CHECK_NE(findLiveActorIndex(savedVillagerId), SIZE_MAX);
}

BOOST_AUTO_TEST_CASE(TestLivingSaveThenDeathDoesNotRestoreWolf) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle wolf{};
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        if (npc.category == CreatureCategory::Animal) {
            const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
            if (species != nullptr && species->name == "Wolf" && edm.isTrackedActor(idx)) {
                wolf = npc.handle;
                break;
            }
        }
    }
    BOOST_REQUIRE(wolf.isValid());
    const uint32_t savedWolfId = edm.getActorIdentity(edm.getIndex(wolf))->id;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    fillStandingBlob(standing, playerHandle);
    TrackedActorSaveBlob livingActors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), livingActors);
    bool livingWolfDeadBit = true;
    for (const TrackedActorSaveRecord& record : livingActors.records) {
        if (record.id == savedWolfId) {
            livingWolfDeadBit = record.dead != 0;
        }
    }
    BOOST_CHECK(!livingWolfDeadBit);
    BOOST_REQUIRE(saves.save("slice25_live.dat", player, discovery, standing, livingActors));

    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, wolf, 10000.0f);
    eventMgr.dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm.processDestructionQueue();
    BOOST_REQUIRE(edm.isTrackedActorDead(savedWolfId));

    worldMgr.unloadWorld();
    BOOST_CHECK(edm.deathRecords().empty());
    BOOST_CHECK(edm.isTrackedActorDead(savedWolfId));

    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));

    Player loadedPlayer;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice25_live.dat", loadedPlayer, loadedDiscovery, loadedStanding,
        loadedActors));
    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    worldMgr.populateWorldEntities(restoredHandles);

    BOOST_CHECK_EQUAL(findLiveActorIndex(savedWolfId), SIZE_MAX);
}

void fillWorldSaveBlob(WorldSaveBlob& blob) {
    captureWorldSave(WorldManager::Instance().getCurrentWorldId(), blob);
}

[[nodiscard]] EntityHandle findAnonymousDeer() {
    auto& edm = EntityDataManager::Instance();
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Deer" && !edm.hasActorIdentity(idx)) {
            return npc.handle;
        }
    }
    return {};
}

[[nodiscard]] size_t countLiveAnonymousAnimals() {
    auto& edm = EntityDataManager::Instance();
    size_t count = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        if (idx != SIZE_MAX && !edm.hasActorIdentity(idx)) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] size_t countLiveAnonymousDeerAt(const Vector2D& position) {
    auto& edm = EntityDataManager::Instance();
    size_t count = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species == nullptr || species->name != "Deer" || edm.hasActorIdentity(idx)) {
            continue;
        }
        const Vector2D& live = edm.getTransformByIndex(idx).position;
        if (std::abs(live.getX() - position.getX()) <= 0.001f &&
            std::abs(live.getY() - position.getY()) <= 0.001f) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] EntityHandle findObstacleHarvestable() {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& wrm = WorldResourceManager::Instance();
    std::vector<size_t> indices;
    wrm.copyHarvestableIndices(worldMgr.getCurrentWorldId(), indices);
    for (size_t staticIndex : indices) {
        const EntityHandle handle = edm.getStaticHandle(staticIndex);
        if (!handle.isValid()) {
            continue;
        }
        const Vector2D& position = edm.getStaticHotDataByIndex(staticIndex).transform.position;
        const int tileX = static_cast<int>(position.getX() / TILE_SIZE);
        const int tileY = static_cast<int>(position.getY() / TILE_SIZE);
        const auto obstacle = worldMgr.getTileObstacleTypeAt(tileX, tileY);
        if (obstacle.has_value() && *obstacle != ObstacleType::NONE) {
            return handle;
        }
    }
    return {};
}

void matchingWorldRestore(const WorldSaveBlob& world, const TrackedActorSaveBlob& actors,
    const InventorySaveBlob& inventories, const HealthSaveBlob& health,
    std::vector<EntityHandle>& handles) {
    auto& worldMgr = WorldManager::Instance();
    VoidLight::HarvestRespawn::restoreWorldHarvest(world, worldMgr.getCurrentWorldId());
    restoreTrackedActors(actors, worldMgr.getCurrentWorldId(), handles);
    restoreTrackedHealth(health, worldMgr.getCurrentWorldId());
    restoreTrackedInventories(inventories, worldMgr.getCurrentWorldId());
    restoreAnonymousHerds(world, worldMgr.getCurrentWorldId(), handles);
    worldMgr.populateWorldEntities(handles, true);
}

void matchingWorldRestore(const WorldSaveBlob& world, const TrackedActorSaveBlob& actors,
    const InventorySaveBlob& inventories, std::vector<EntityHandle>& handles) {
    matchingWorldRestore(world, actors, inventories, HealthSaveBlob{}, handles);
}

[[nodiscard]] EntityHandle findTrackedMerchant() {
    auto& edm = EntityDataManager::Instance();
    EntityHandle fallback{};
    for (const auto& npc : collectNpcs()) {
        if (!npc.merchant) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        if (idx == SIZE_MAX || !edm.isTrackedActor(idx)) {
            continue;
        }
        const std::string_view className =
            edm.getClassName(edm.getCharacterDataByIndex(idx).subtypeId);
        if (className == "GeneralMerchant") {
            return npc.handle;
        }
        if (!fallback.isValid()) {
            fallback = npc.handle;
        }
    }
    return fallback;
}

[[nodiscard]] int inventoryQuantityById(uint32_t inventoryIndex, const std::string& resourceId) {
    const auto handle = ResourceTemplateManager::Instance().getHandleById(resourceId);
    if (!handle.isValid()) {
        return 0;
    }
    return EntityDataManager::Instance().getInventoryQuantity(inventoryIndex, handle);
}

void writeVersion6WorldSlot(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    BOOST_REQUIRE(writer.writeString(discovery.worldId));
    BOOST_REQUIRE(writer.write(discovery.chunksX));
    BOOST_REQUIRE(writer.write(discovery.chunksY));
    const uint32_t byteCount = static_cast<uint32_t>(discovery.bytes.size());
    BOOST_REQUIRE(writer.write(byteCount));
    if (byteCount > 0) {
        file.write(reinterpret_cast<const char*>(discovery.bytes.data()),
            static_cast<std::streamsize>(byteCount));
        BOOST_REQUIRE(file.good());
    }
    BOOST_REQUIRE(writer.writeString(standing.worldId));
    const uint8_t scoreCount = static_cast<uint8_t>(standing.scores.size());
    BOOST_REQUIRE(writer.write(scoreCount));
    for (int8_t score : standing.scores) {
        BOOST_REQUIRE(writer.write(score));
    }
    BOOST_REQUIRE(writer.writeString(actors.worldId));
    const uint32_t recordCount = static_cast<uint32_t>(actors.records.size());
    BOOST_REQUIRE(writer.write(recordCount));
    for (const TrackedActorSaveRecord& record : actors.records) {
        BOOST_REQUIRE(writer.write(record.id));
        BOOST_REQUIRE(writer.write(record.nameLength));
        if (record.nameLength > 0) {
            file.write(record.name.data(), static_cast<std::streamsize>(record.nameLength));
            BOOST_REQUIRE(file.good());
        }
        BOOST_REQUIRE(writer.write(record.category));
        BOOST_REQUIRE(writer.write(record.typeId));
        BOOST_REQUIRE(writer.write(record.subtypeId));
        BOOST_REQUIRE(writer.write(record.faction));
        BOOST_REQUIRE(writer.write(record.posX));
        BOOST_REQUIRE(writer.write(record.posY));
        BOOST_REQUIRE(writer.write(record.relationScore));
        BOOST_REQUIRE(writer.write(record.hasNeed));
        if (record.hasNeed == 1) {
            BOOST_REQUIRE(writer.write(record.needPressure));
        }
        BOOST_REQUIRE(writer.write(record.dead));
    }
    BOOST_REQUIRE(writer.writeString(world.worldId));
    BOOST_REQUIRE(writer.write(world.blockVersion));
    const int32_t width = static_cast<int32_t>(world.config.width);
    const int32_t height = static_cast<int32_t>(world.config.height);
    const int32_t seed = static_cast<int32_t>(world.config.seed);
    BOOST_REQUIRE(writer.write(width));
    BOOST_REQUIRE(writer.write(height));
    BOOST_REQUIRE(writer.write(seed));
    BOOST_REQUIRE(writer.write(world.config.elevationFrequency));
    BOOST_REQUIRE(writer.write(world.config.humidityFrequency));
    BOOST_REQUIRE(writer.write(world.config.waterLevel));
    BOOST_REQUIRE(writer.write(world.config.mountainLevel));
    const uint8_t populate = world.config.populate ? 1 : 0;
    BOOST_REQUIRE(writer.write(populate));
    const uint32_t harvestableCount = static_cast<uint32_t>(world.harvestables.size());
    BOOST_REQUIRE(writer.write(harvestableCount));
    for (const HarvestableDepletionSaveRecord& record : world.harvestables) {
        BOOST_REQUIRE(writer.write(record.tileX));
        BOOST_REQUIRE(writer.write(record.tileY));
        BOOST_REQUIRE(writer.write(record.harvestType));
        BOOST_REQUIRE(writer.writeString(record.resourceId));
        BOOST_REQUIRE(writer.write(record.remainingRespawn));
    }
    const uint32_t scarceCount = static_cast<uint32_t>(world.scarceCells.size());
    BOOST_REQUIRE(writer.write(scarceCount));
    for (const ScarceCellSaveRecord& cell : world.scarceCells) {
        BOOST_REQUIRE(writer.write(cell.cellX));
        BOOST_REQUIRE(writer.write(cell.cellY));
        BOOST_REQUIRE(writer.write(cell.centerX));
        BOOST_REQUIRE(writer.write(cell.centerY));
    }
    BOOST_REQUIRE(writer.write(world.herdRecordVersion));
    const uint32_t herdCount = static_cast<uint32_t>(world.herds.size());
    BOOST_REQUIRE(writer.write(herdCount));
    for (const AnonymousHerdSaveRecord& record : world.herds) {
        BOOST_REQUIRE(writer.write(record.typeId));
        BOOST_REQUIRE(writer.write(record.subtypeId));
        BOOST_REQUIRE(writer.write(record.posX));
        BOOST_REQUIRE(writer.write(record.posY));
        BOOST_REQUIRE(writer.write(record.relationScore));
        for (uint8_t reserved : record.reserved) {
            BOOST_REQUIRE(writer.write(reserved));
        }
    }
    const std::streampos dataEnd = file.tellp();
    const uint32_t dataSize = static_cast<uint32_t>(dataEnd - dataStart);
    file.seekp(0);
    SaveGameHeader header{};
    const char signature[9] = {'F', 'O', 'R', 'G', 'E', 'S', 'A', 'V', 'E'};
    std::memcpy(header.signature, signature, 9);
    header.version = 6;
    header.timestamp = std::time(nullptr);
    header.dataSize = dataSize;
    file.write(reinterpret_cast<const char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
}

BOOST_AUTO_TEST_CASE(TestMatchingWorldRestoreReturnsAnonymousDeerWithoutDuplicate) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const EntityHandle deer = findAnonymousDeer();
    BOOST_REQUIRE(deer.isValid());
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE_NE(deerIdx, SIZE_MAX);
    const Vector2D savedPos = edm.getTransformByIndex(deerIdx).position;
    ai.restorePlayerCreatureScore(deerIdx, -12);
    BOOST_CHECK_EQUAL(ai.getPlayerCreatureScore(deerIdx), -12);

    const EntityHandle harvestable = findObstacleHarvestable();
    BOOST_REQUIRE(harvestable.isValid());
    BOOST_REQUIRE(VoidLight::HarvestCommit::commit(harvestable, EntityHandle{}, 0).has_value());
    const Vector2D harvestPos =
        edm.getStaticHotDataByIndex(edm.getIndex(harvestable)).transform.position;
    const int harvestTileX = static_cast<int>(harvestPos.getX() / TILE_SIZE);
    const int harvestTileY = static_cast<int>(harvestPos.getY() / TILE_SIZE);
    worldMgr.handleHarvestResource(static_cast<int>(harvestable.getId()), harvestTileX,
        harvestTileY);

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    const size_t savedHerdCount = world.herds.size();
    BOOST_REQUIRE_GT(savedHerdCount, 0u);
    BOOST_REQUIRE(saves.save("slice27_herd.dat", player, discovery, standing, actors, world));

    worldMgr.unloadWorld();
    BOOST_CHECK_EQUAL(edm.getIndex(deer), SIZE_MAX);

    WorldGenerationConfig savedConfig{};
    savedConfig = world.config;
    BOOST_REQUIRE(worldMgr.loadWorld(savedConfig));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_herd.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, InventorySaveBlob{}, handles);

    BOOST_CHECK_EQUAL(edm.getIndex(deer), SIZE_MAX);
    BOOST_CHECK_EQUAL(countLiveAnonymousDeerAt(savedPos), 1u);
    const EntityHandle restoredDeer = findAnonymousDeer();
    BOOST_REQUIRE(restoredDeer.isValid());
    const size_t restoredIdx = edm.getIndex(restoredDeer);
    BOOST_REQUIRE_NE(restoredIdx, SIZE_MAX);
    BOOST_CHECK(!edm.hasActorIdentity(restoredIdx));
    bool foundSavedDeer = false;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species == nullptr || species->name != "Deer" || edm.hasActorIdentity(idx)) {
            continue;
        }
        const Vector2D& live = edm.getTransformByIndex(idx).position;
        if (std::abs(live.getX() - savedPos.getX()) <= 0.001f &&
            std::abs(live.getY() - savedPos.getY()) <= 0.001f) {
            BOOST_CHECK_EQUAL(ai.getPlayerCreatureScore(idx), -12);
            BOOST_CHECK(!edm.hasActorIdentity(idx));
            foundSavedDeer = true;
        }
    }
    BOOST_CHECK(foundSavedDeer);
    BOOST_CHECK_EQUAL(countLiveAnonymousAnimals(), savedHerdCount);
}

BOOST_AUTO_TEST_CASE(TestDeadHerdAnimalStaysGone) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const EntityHandle deer = findAnonymousDeer();
    BOOST_REQUIRE(deer.isValid());
    const Vector2D deadPos = edm.getTransformByIndex(edm.getIndex(deer)).position;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, deer, 10000.0f);
    eventMgr.dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm.processDestructionQueue();

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    const size_t savedLiveCount = world.herds.size();
    BOOST_REQUIRE(saves.save("slice27_deadherd.dat", player, discovery, standing, actors, world));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_deadherd.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, InventorySaveBlob{}, handles);

    BOOST_CHECK_EQUAL(edm.getIndex(deer), SIZE_MAX);
    BOOST_CHECK_EQUAL(countLiveAnonymousAnimals(), savedLiveCount);
    bool otherDeerOccupied = false;
    for (const AnonymousHerdSaveRecord& record : loadedWorld.herds) {
        if (std::abs(record.posX - deadPos.getX()) <= 0.001f &&
            std::abs(record.posY - deadPos.getY()) <= 0.001f) {
            otherDeerOccupied = true;
        }
    }
    if (!otherDeerOccupied) {
        BOOST_CHECK_EQUAL(countLiveAnonymousDeerAt(deadPos), 0u);
    }
}

BOOST_AUTO_TEST_CASE(TestOlderSlotWithoutWorldBlockStillGeneratesAnonymousAnimals) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_REQUIRE(saves.save("slice27_older.dat", player, discovery, standing, actors));

    worldMgr.unloadWorld();
    WorldGenerationConfig reload = makePopulatedWorldConfig(55555);
    reload.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(reload));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_older.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    BOOST_CHECK(loadedWorld.worldId.empty());
    std::vector<EntityHandle> restoredHandles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), restoredHandles);
    worldMgr.populateWorldEntities(restoredHandles);

    bool sawAnonymousDeer = false;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Deer") {
            BOOST_CHECK(!edm.hasActorIdentity(idx));
            sawAnonymousDeer = true;
            break;
        }
    }
    BOOST_CHECK(sawAnonymousDeer);
}

BOOST_AUTO_TEST_CASE(TestWorldIdMismatchDropsWorldBlockAndGeneratesHerds) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    BOOST_REQUIRE(saves.save("slice27_mismatch.dat", player, discovery, standing, actors, world));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(makePopulatedWorldConfig(77777)));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_mismatch.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    VoidLight::HarvestRespawn::restoreWorldHarvest(loadedWorld, worldMgr.getCurrentWorldId());
    std::vector<EntityHandle> handles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), handles);
    restoreAnonymousHerds(loadedWorld, worldMgr.getCurrentWorldId(), handles);
    BOOST_CHECK(handles.empty());
    worldMgr.populateWorldEntities(handles);

    bool sawAnimal = false;
    for (const auto& npc : collectNpcs()) {
        if (npc.category == CreatureCategory::Animal && !edm.hasActorIdentity(edm.getIndex(npc.handle))) {
            sawAnimal = true;
            break;
        }
    }
    BOOST_CHECK(sawAnimal);
}

BOOST_AUTO_TEST_CASE(TestLoadWorldDoesNotClearSlice25DeadTrackedIds) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    EntityHandle wolf{};
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Wolf" && edm.isTrackedActor(idx)) {
            wolf = npc.handle;
            break;
        }
    }
    BOOST_REQUIRE(wolf.isValid());
    const uint32_t savedWolfId = edm.getActorIdentity(edm.getIndex(wolf))->id;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());
    auto hit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, playerHandle, wolf, 10000.0f);
    eventMgr.dispatchEvent(hit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(hit->wasLethal());
    edm.processDestructionQueue();
    BOOST_REQUIRE(edm.isTrackedActorDead(savedWolfId));

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    BOOST_REQUIRE(saves.save("slice27_deadwolf.dat", player, discovery, standing, actors, world));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));
    BOOST_CHECK(edm.isTrackedActorDead(savedWolfId));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_deadwolf.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, InventorySaveBlob{}, handles);
    BOOST_CHECK_EQUAL(findLiveActorIndex(savedWolfId), SIZE_MAX);
}

BOOST_AUTO_TEST_CASE(TestMatchingLoadWithAllTrackedDeadDoesNotRepopulateTracked) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    auto& eventMgr = EventManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    const EntityHandle playerHandle = player.getHandle();
    BOOST_REQUIRE(playerHandle.isValid());

    std::vector<EntityHandle> tracked;
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        if (idx != SIZE_MAX && edm.isTrackedActor(idx)) {
            tracked.push_back(npc.handle);
        }
    }
    BOOST_REQUIRE(!tracked.empty());
    for (const EntityHandle& handle : tracked) {
        auto hit = std::make_shared<DamageEvent>(
            EntityEventType::DamageIntent, playerHandle, handle, 10000.0f);
        eventMgr.dispatchEvent(hit, EventManager::DispatchMode::Immediate);
        BOOST_REQUIRE(hit->wasLethal());
    }
    edm.processDestructionQueue();

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    BOOST_REQUIRE(saves.save("slice27_alldead.dat", player, discovery, standing, actors, world));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_alldead.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, InventorySaveBlob{}, handles);

    size_t liveTracked = 0;
    size_t settlementRoles = 0;
    for (const auto& npc : collectNpcs()) {
        const size_t idx = edm.getIndex(npc.handle);
        if (idx == SIZE_MAX) {
            continue;
        }
        if (edm.isTrackedActor(idx)) {
            ++liveTracked;
        }
        if (npc.category == CreatureCategory::NPC) {
            const std::string_view className =
                edm.getClassName(edm.getCharacterDataByIndex(idx).subtypeId);
            if (className == "GeneralMerchant" || className == "Guard" ||
                className == "Villager" || className == "Warrior") {
                ++settlementRoles;
            }
        }
    }
    BOOST_CHECK_EQUAL(liveTracked, 0u);
    BOOST_CHECK_EQUAL(settlementRoles, 0u);
}

BOOST_AUTO_TEST_CASE(TestTradeAwayMerchantStackSaveLoadKeepsStackGone) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    auto player = std::make_shared<Player>();
    player->initializeInventory();
    BOOST_REQUIRE(player->getHandle().isValid());
    BOOST_CHECK_EQUAL(player->getGold(), 100);

    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIdx = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIdx, SIZE_MAX);
    const ActorIdentity* identity = edm.getActorIdentity(merchantIdx);
    BOOST_REQUIRE(identity != nullptr);
    const uint32_t merchantId = identity->id;
    const uint32_t merchantInv = edm.getNPCInventoryIndex(merchant);
    BOOST_REQUIRE_NE(merchantInv, INVALID_INVENTORY_INDEX);

    const auto potion = ResourceTemplateManager::Instance().getHandleById("health_potion");
    const auto bread = ResourceTemplateManager::Instance().getHandleById("bread");
    BOOST_REQUIRE(potion.isValid());
    BOOST_REQUIRE(bread.isValid());
    std::string tradedId = "health_potion";
    auto tradedHandle = potion;
    int startQuantity = edm.getInventoryQuantity(merchantInv, potion);
    if (startQuantity <= 0) {
        tradedId = "bread";
        tradedHandle = bread;
        startQuantity = edm.getInventoryQuantity(merchantInv, bread);
    }
    BOOST_REQUIRE_GT(startQuantity, 0);

    SocialController social(player);
    BOOST_CHECK(social.tryBuy(merchant, tradedHandle, 1) == TradeResult::Success);
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(merchantInv, tradedHandle), startQuantity - 1);

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    InventorySaveBlob inventories;
    captureInventories(worldMgr.getCurrentWorldId(), player->getInventoryIndex(), inventories);
    BOOST_REQUIRE(saves.save("slice28_trade.dat", *player, discovery, standing, actors, world,
        inventories));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_trade.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, handles);

    const size_t restoredIdx = findLiveActorIndex(merchantId);
    BOOST_REQUIRE_NE(restoredIdx, SIZE_MAX);
    const uint32_t restoredInv =
        edm.getCharacterDataByIndex(restoredIdx).inventoryIndex;
    BOOST_CHECK_EQUAL(inventoryQuantityById(restoredInv, tradedId), startQuantity - 1);
}

BOOST_AUTO_TEST_CASE(TestPlayerPackReturnsSavedSlots) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    Player player;
    player.initializeInventory();
    BOOST_REQUIRE(player.getHandle().isValid());
    const uint32_t inventory = player.getInventoryIndex();
    BOOST_REQUIRE_NE(inventory, INVALID_INVENTORY_INDEX);

    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    const auto potion = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(gold.isValid());
    BOOST_REQUIRE(potion.isValid());

    std::array<InventorySlotData, 20> savedSlots{};
    savedSlots[0].resourceHandle = gold;
    savedSlots[0].quantity = 40;
    savedSlots[2].resourceHandle = potion;
    savedSlots[2].quantity = 1;
    BOOST_REQUIRE(edm.replaceInventorySlots(inventory, savedSlots));

    std::array<InventorySlotData, 20> recorded{};
    BOOST_REQUIRE_EQUAL(edm.getInventorySlots(inventory, recorded), 20u);

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    InventorySaveBlob inventories;
    captureInventories(worldMgr.getCurrentWorldId(), inventory, inventories);
    BOOST_REQUIRE(saves.save("slice28_player.dat", player, discovery, standing, actors, world,
        inventories));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_player.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, handles);

    Player restored;
    restored.initializeInventory();
    BOOST_CHECK_EQUAL(restored.getGold(), 100);
    restorePlayerInventory(loadedInventories, worldMgr.getCurrentWorldId(),
        restored.getInventoryIndex());

    std::array<InventorySlotData, 20> restoredSlots{};
    BOOST_REQUIRE_EQUAL(
        edm.getInventorySlots(restored.getInventoryIndex(), restoredSlots), 20u);
    for (size_t i = 0; i < 20; ++i) {
        BOOST_CHECK(restoredSlots[i].resourceHandle == recorded[i].resourceHandle);
        BOOST_CHECK_EQUAL(restoredSlots[i].quantity, recorded[i].quantity);
    }
    BOOST_CHECK_EQUAL(restored.getGold(), 40);
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(restored.getInventoryIndex(), potion), 1);
}

BOOST_AUTO_TEST_CASE(TestOlderSlotWithoutInventoryTailSeedsStartingItems) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const uint32_t merchantId =
        edm.getActorIdentity(edm.getIndex(merchant))->id;

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    writeVersion6WorldSlot("slice28_older.dat", player, discovery, standing, actors, world);

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_older.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    BOOST_CHECK(loadedInventories.worldId.empty());
    BOOST_CHECK_EQUAL(loadedInventories.hasPlayer, 0);
    BOOST_CHECK(loadedInventories.records.empty());

    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, handles);
    const size_t restoredIdx = findLiveActorIndex(merchantId);
    BOOST_REQUIRE_NE(restoredIdx, SIZE_MAX);
    const std::string_view className =
        edm.getClassName(edm.getCharacterDataByIndex(restoredIdx).subtypeId);
    const uint32_t restoredInv =
        edm.getCharacterDataByIndex(restoredIdx).inventoryIndex;
    if (className == "GeneralMerchant") {
        BOOST_CHECK_EQUAL(inventoryQuantityById(restoredInv, "health_potion"), 5);
    } else {
        BOOST_CHECK_GT(inventoryQuantityById(restoredInv, "health_potion") +
                inventoryQuantityById(restoredInv, "bread"),
            0);
    }

    Player restoredPlayer;
    restoredPlayer.initializeInventory();
    BOOST_CHECK_EQUAL(restoredPlayer.getGold(), 100);
    const auto potion = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potion.isValid());
    BOOST_CHECK_EQUAL(
        edm.getInventoryQuantity(restoredPlayer.getInventoryIndex(), potion), 3);
    restorePlayerInventory(loadedInventories, worldMgr.getCurrentWorldId(),
        restoredPlayer.getInventoryIndex());
    BOOST_CHECK_EQUAL(restoredPlayer.getGold(), 100);
    BOOST_CHECK_EQUAL(
        edm.getInventoryQuantity(restoredPlayer.getInventoryIndex(), potion), 3);
}

BOOST_AUTO_TEST_CASE(TestWorldIdMismatchDropsInventoriesAndSeedsFresh) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    auto player = std::make_shared<Player>();
    player->initializeInventory();
    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const uint32_t merchantInv = edm.getNPCInventoryIndex(merchant);
    const auto potion = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potion.isValid());
    SocialController social(player);
    if (edm.getInventoryQuantity(merchantInv, potion) > 0) {
        BOOST_REQUIRE(social.tryBuy(merchant, potion, 1) == TradeResult::Success);
    }
    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    BOOST_REQUIRE(gold.isValid());
    std::array<InventorySlotData, 20> mutatedPack{};
    mutatedPack[0].resourceHandle = gold;
    mutatedPack[0].quantity = 40;
    mutatedPack[2].resourceHandle = potion;
    mutatedPack[2].quantity = 1;
    BOOST_REQUIRE(edm.replaceInventorySlots(player->getInventoryIndex(), mutatedPack));
    BOOST_CHECK_EQUAL(player->getGold(), 40);

    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    InventorySaveBlob inventories;
    captureInventories(worldMgr.getCurrentWorldId(), player->getInventoryIndex(), inventories);
    BOOST_REQUIRE(saves.save("slice28_mismatch.dat", *player, discovery, standing, actors,
        world, inventories));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(makePopulatedWorldConfig(77777)));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_mismatch.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    restoreTrackedInventories(loadedInventories, worldMgr.getCurrentWorldId());
    std::vector<EntityHandle> handles;
    restoreTrackedActors(loadedActors, worldMgr.getCurrentWorldId(), handles);
    BOOST_CHECK(handles.empty());
    worldMgr.populateWorldEntities(handles);

    const EntityHandle worldBMerchant = findTrackedMerchant();
    BOOST_REQUIRE(worldBMerchant.isValid());
    const size_t worldBIdx = edm.getIndex(worldBMerchant);
    const std::string_view className =
        edm.getClassName(edm.getCharacterDataByIndex(worldBIdx).subtypeId);
    const uint32_t worldBInv = edm.getNPCInventoryIndex(worldBMerchant);
    if (className == "GeneralMerchant") {
        BOOST_CHECK_EQUAL(inventoryQuantityById(worldBInv, "health_potion"), 5);
    } else {
        BOOST_CHECK_GT(inventoryQuantityById(worldBInv, "health_potion") +
                inventoryQuantityById(worldBInv, "bread"),
            0);
    }

    Player restoredPlayer;
    restoredPlayer.initializeInventory();
    restorePlayerInventory(loadedInventories, worldMgr.getCurrentWorldId(),
        restoredPlayer.getInventoryIndex());
    BOOST_CHECK_EQUAL(restoredPlayer.getGold(), 100);
    BOOST_CHECK_EQUAL(
        edm.getInventoryQuantity(restoredPlayer.getInventoryIndex(), potion), 3);
}

BOOST_AUTO_TEST_CASE(TestAnonymousHerdDoesNotSaveInventory) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    Player player;
    player.initializeInventory();
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    InventorySaveBlob inventories;
    captureInventories(worldMgr.getCurrentWorldId(), player.getInventoryIndex(), inventories);

    for (const InventoryActorSaveRecord& record : inventories.records) {
        const size_t idx = findLiveActorIndex(record.actorId);
        BOOST_REQUIRE_NE(idx, SIZE_MAX);
        BOOST_CHECK(edm.hasActorIdentity(idx));
    }
    BOOST_REQUIRE(saves.save("slice28_herd.dat", player, discovery, standing, actors, world,
        inventories));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_herd.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, handles);

    const EntityHandle deer = findAnonymousDeer();
    BOOST_REQUIRE(deer.isValid());
    const size_t deerIdx = edm.getIndex(deer);
    BOOST_REQUIRE_NE(deerIdx, SIZE_MAX);
    BOOST_CHECK(!edm.hasActorIdentity(deerIdx));
    const uint32_t deerInv = edm.getCharacterDataByIndex(deerIdx).inventoryIndex;
    BOOST_REQUIRE_NE(deerInv, INVALID_INVENTORY_INDEX);
    std::array<InventorySlotData, 20> deerSlots{};
    const size_t copied = edm.getInventorySlots(deerInv, deerSlots);
    BOOST_REQUIRE_EQUAL(copied, 20u);
    for (size_t i = 0; i < copied; ++i) {
        BOOST_CHECK(deerSlots[i].isEmpty());
    }
}

BOOST_AUTO_TEST_CASE(TestTrackedInventoryRestoreDoesNotDuplicateStartingStock) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const uint32_t merchantId =
        edm.getActorIdentity(edm.getIndex(merchant))->id;
    const uint32_t merchantInv = edm.getNPCInventoryIndex(merchant);
    const auto potion = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potion.isValid());
    const int savedQuantity = edm.getInventoryQuantity(merchantInv, potion);

    Player player;
    player.initializeInventory();
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    InventorySaveBlob inventories;
    captureInventories(worldMgr.getCurrentWorldId(), player.getInventoryIndex(), inventories);
    BOOST_REQUIRE(saves.save("slice28_stock.dat", player, discovery, standing, actors, world,
        inventories));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_stock.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, handles);

    const size_t restoredIdx = findLiveActorIndex(merchantId);
    BOOST_REQUIRE_NE(restoredIdx, SIZE_MAX);
    const uint32_t restoredInv =
        edm.getCharacterDataByIndex(restoredIdx).inventoryIndex;
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(restoredInv, potion), savedQuantity);
}

[[nodiscard]] EntityHandle findTrackedWolf() {
    auto& edm = EntityDataManager::Instance();
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        if (idx == SIZE_MAX || !edm.isTrackedActor(idx)) {
            continue;
        }
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Wolf") {
            return npc.handle;
        }
    }
    return {};
}

BOOST_AUTO_TEST_CASE(TestRestoreTrackedWolfHalfHealth) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const EntityHandle wolf = findTrackedWolf();
    BOOST_REQUIRE(wolf.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    BOOST_REQUIRE_NE(wolfIdx, SIZE_MAX);
    BOOST_CHECK_CLOSE(edm.getCharacterDataByIndex(wolfIdx).maxHealth, 60.0f, 0.001f);
    edm.setCharacterHealth(wolf, 30.0f);
    BOOST_CHECK_CLOSE(edm.getCharacterDataByIndex(wolfIdx).health, 30.0f, 0.001f);
    const uint32_t savedWolfId = edm.getActorIdentity(wolfIdx)->id;

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    InventorySaveBlob inventories;
    captureInventories(worldMgr.getCurrentWorldId(), player.getInventoryIndex(), inventories);
    HealthSaveBlob health;
    captureHealth(worldMgr.getCurrentWorldId(), health);
    BOOST_REQUIRE(saves.save("slice29_wolf.dat", player, discovery, standing, actors, world,
        inventories, SessionSaveBlob{}, health, StanceSaveBlob{}));

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_REQUIRE(saves.load("slice29_wolf.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, loadedHealth, handles);

    const size_t restoredIdx = findLiveActorIndex(savedWolfId);
    BOOST_REQUIRE_NE(restoredIdx, SIZE_MAX);
    BOOST_CHECK(edm.isTrackedActor(restoredIdx));
    BOOST_CHECK_CLOSE(edm.getCharacterDataByIndex(restoredIdx).health, 30.0f, 0.001f);

    size_t wolfCount = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == "Wolf" && edm.isTrackedActor(idx) &&
            edm.getActorIdentity(idx) != nullptr &&
            edm.getActorIdentity(idx)->id == savedWolfId) {
            ++wolfCount;
        }
    }
    BOOST_CHECK_EQUAL(wolfCount, 1u);
}

BOOST_AUTO_TEST_CASE(TestOlderSlotWithoutHealthTailLeavesFactoryWolfHealth) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(55555)));

    const EntityHandle wolf = findTrackedWolf();
    BOOST_REQUIRE(wolf.isValid());
    const size_t wolfIdx = edm.getIndex(wolf);
    BOOST_REQUIRE_NE(wolfIdx, SIZE_MAX);
    edm.setCharacterHealth(wolf, 30.0f);
    const uint32_t savedWolfId = edm.getActorIdentity(wolfIdx)->id;

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    standing.worldId = worldMgr.getCurrentWorldId();
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    writeVersion6WorldSlot("slice29_older.dat", player, discovery, standing, actors, world);

    worldMgr.unloadWorld();
    BOOST_REQUIRE(worldMgr.loadWorld(world.config));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_REQUIRE(saves.load("slice29_older.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance));
    BOOST_CHECK(loadedHealth.worldId.empty());
    BOOST_CHECK_EQUAL(loadedHealth.hasPlayer, 0);

    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, loadedInventories, loadedHealth, handles);
    const size_t restoredIdx = findLiveActorIndex(savedWolfId);
    BOOST_REQUIRE_NE(restoredIdx, SIZE_MAX);
    BOOST_CHECK_CLOSE(edm.getCharacterDataByIndex(restoredIdx).health, 60.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestCaptureTrackedActorsFillsCallerBlob) {
    auto& worldMgr = WorldManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(60606)));

    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    BOOST_CHECK_EQUAL(actors.worldId, worldMgr.getCurrentWorldId());
    BOOST_REQUIRE(!actors.records.empty());

    bool sawLive = false;
    for (const TrackedActorSaveRecord& record : actors.records) {
        if (record.dead == 0) {
            sawLive = true;
            break;
        }
    }
    BOOST_CHECK(sawLive);

    const EntityHandle wolf = findTrackedWolf();
    BOOST_REQUIRE(wolf.isValid());
    auto& edm = EntityDataManager::Instance();
    const size_t wolfIdx = edm.getIndex(wolf);
    BOOST_REQUIRE_NE(wolfIdx, SIZE_MAX);
    const uint32_t savedWolfId = edm.getActorIdentity(wolfIdx)->id;
    Player player;
    auto wolfHit = std::make_shared<DamageEvent>(
        EntityEventType::DamageIntent, player.getHandle(), wolf, 10000.0f);
    EventManager::Instance().dispatchEvent(wolfHit, EventManager::DispatchMode::Immediate);
    BOOST_REQUIRE(wolfHit->wasLethal());
    edm.processDestructionQueue();

    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    bool sawDead = false;
    for (const TrackedActorSaveRecord& record : actors.records) {
        if (record.id == savedWolfId) {
            sawDead = true;
            BOOST_CHECK_EQUAL(record.dead, 1);
        }
    }
    BOOST_CHECK(sawDead);
}

BOOST_AUTO_TEST_CASE(TestCaptureWorldSaveFillsLiveWorldTail) {
    auto& worldMgr = WorldManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(61616)));

    WorldSaveBlob world;
    captureWorldSave(worldMgr.getCurrentWorldId(), world);
    BOOST_CHECK_EQUAL(world.worldId, worldMgr.getCurrentWorldId());

    WorldGenerationConfig copied{};
    BOOST_REQUIRE(worldMgr.copyGenerationConfig(copied));
    BOOST_CHECK_EQUAL(world.config.width, copied.width);
    BOOST_CHECK_EQUAL(world.config.height, copied.height);
    BOOST_CHECK_EQUAL(world.config.seed, copied.seed);

    WorldSaveBlob herds;
    captureAnonymousHerds(worldMgr.getCurrentWorldId(), herds);
    BOOST_CHECK_EQUAL(world.herds.size(), herds.herds.size());

    std::vector<HarvestableDepletionSaveRecord> harvest;
    VoidLight::HarvestRespawn::copyDepletedSaveRecords(harvest);
    BOOST_CHECK_EQUAL(world.harvestables.size(), harvest.size());

    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> scarce;
    VoidLight::HarvestRespawn::copyScarceAreas(scarce);
    BOOST_CHECK_EQUAL(world.scarceCells.size(), scarce.size());
}

BOOST_AUTO_TEST_CASE(TestCaptureWorldSaveLeavesDefaultConfigWithoutWorld) {
    WorldSaveBlob world;
    world.config.seed = 99;
    world.config.width = 64;
    captureWorldSave("none", world);
    const WorldGenerationConfig defaults{};
    BOOST_CHECK_EQUAL(world.config.seed, defaults.seed);
    BOOST_CHECK_EQUAL(world.config.width, defaults.width);
}

BOOST_AUTO_TEST_CASE(TestRestorePlayerHealthWritesSavedValue) {
    auto& worldMgr = WorldManager::Instance();
    BOOST_REQUIRE(worldMgr.loadNewWorld(makePopulatedWorldConfig(62626)));

    Player player;
    HealthSaveBlob health;
    health.hasPlayer = 1;
    health.playerHealth = 50.0f;
    restorePlayerHealth(health, player.getHandle());
    BOOST_CHECK_CLOSE(player.getHealth(), 50.0f, 0.001f);
}

namespace {

void loadEmptyPopulatedWorld(int seed) {
    auto& worldMgr = WorldManager::Instance();
    if (worldMgr.hasActiveWorld()) {
        worldMgr.unloadWorld();
        EntityDataManager::Instance().processDestructionQueue();
    }
    WorldGenerationConfig config = makePopulatedWorldConfig(seed);
    config.populate = false;
    BOOST_REQUIRE(worldMgr.loadNewWorld(config));
}

void registerHandles(std::span<const EntityHandle> handles) {
    WorldManager::Instance().populateWorldEntities(handles, true);
}

[[nodiscard]] size_t countLiveSpecies(std::string_view speciesName) {
    auto& edm = EntityDataManager::Instance();
    size_t count = 0;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const SpeciesInfo* species = edm.getSpeciesInfoById(npc.typeId);
        if (species != nullptr && species->name == speciesName) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] EntityHandle findLivePup(std::string_view speciesName) {
    auto& edm = EntityDataManager::Instance();
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        if (idx == SIZE_MAX) {
            continue;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        const SpeciesInfo* species = edm.getSpeciesInfoById(character.typeId);
        if (species != nullptr && species->name == speciesName &&
            edm.getAnimalRoleName(character.subtypeId) == "Pup") {
            return npc.handle;
        }
    }
    return {};
}

} // namespace

BOOST_AUTO_TEST_CASE(TestFedAdultPairBirthsPupAndBinds) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34001);

    const EntityHandle adultA = edm.createAnimal(Vector2D(400.0f, 400.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(460.0f, 400.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    const size_t before = countLiveSpecies("Deer");
    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    BOOST_CHECK_EQUAL(countLiveSpecies("Deer"), before + 1);

    const EntityHandle pup = findLivePup("Deer");
    BOOST_REQUIRE(pup.isValid());
    const size_t pupIdx = edm.getIndex(pup);
    BOOST_REQUIRE_NE(pupIdx, SIZE_MAX);
    BOOST_CHECK_EQUAL(edm.getAnimalRoleName(edm.getCharacterDataByIndex(pupIdx).subtypeId), "Pup");
    BOOST_CHECK_EQUAL(edm.getCharacterDataByIndex(pupIdx).homeRole,
        static_cast<uint8_t>(BehaviorType::Follow));
    const EntityHandle leader = edm.getMemoryData(pupIdx).lastTarget;
    BOOST_CHECK(leader == adultA || leader == adultB);
    BOOST_CHECK_CLOSE(Behaviors::breedingCooldownRemaining(edm.getIndex(adultA)), 180.0f, 0.001f);
    BOOST_CHECK_CLOSE(Behaviors::breedingCooldownRemaining(edm.getIndex(adultB)), 180.0f, 0.001f);

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestSpeciesWithNoBreedingRowDoesNotBirth) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34002);

    const EntityHandle adultA = edm.createAnimal(Vector2D(400.0f, 400.0f), "Rabbit", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(460.0f, 400.0f), "Rabbit", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    const size_t before = countLiveSpecies("Rabbit");
    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    BOOST_CHECK_EQUAL(countLiveSpecies("Rabbit"), before);
    BOOST_CHECK(!findLivePup("Rabbit").isValid());

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCapRefusesBirth) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34003);

    std::vector<EntityHandle> handles;
    handles.reserve(WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD);
    for (uint32_t i = 0; i < WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD - 2; ++i) {
        const EntityHandle rabbit = edm.createAnimal(
            Vector2D(200.0f + static_cast<float>(i), 200.0f), "Rabbit", "Adult");
        BOOST_REQUIRE(rabbit.isValid());
        handles.push_back(rabbit);
    }
    const EntityHandle adultA = edm.createAnimal(Vector2D(400.0f, 400.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(460.0f, 400.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    handles.push_back(adultA);
    handles.push_back(adultB);
    registerHandles(handles);

    BOOST_REQUIRE_EQUAL(worldMgr.getPopulatedNpcCount(worldMgr.getCurrentWorldId()),
        WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD);
    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(worldMgr.getCurrentWorldId()),
        WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD);
    BOOST_CHECK(!findLivePup("Deer").isValid());

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestHungryPredatorDoesNotBirth) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34004);

    const EntityHandle adultA = VoidLight::spawnAnimal(Vector2D(400.0f, 400.0f), "Wolf", "Adult");
    const EntityHandle adultB = VoidLight::spawnAnimal(Vector2D(460.0f, 400.0f), "Wolf", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    const size_t idxA = edm.getIndex(adultA);
    const size_t idxB = edm.getIndex(adultB);
    BOOST_REQUIRE(edm.hasNpcNeed(idxA));
    BOOST_REQUIRE(edm.hasNpcNeed(idxB));
    edm.setNpcNeedPressure(idxA, 0.7f);
    edm.setNpcNeedPressure(idxB, 0.7f);
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    BOOST_CHECK(!findLivePup("Wolf").isValid());

    edm.setNpcNeedPressure(idxA, 0.69f);
    edm.setNpcNeedPressure(idxB, 0.69f);
    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    const EntityHandle pup = findLivePup("Wolf");
    BOOST_REQUIRE(pup.isValid());
    BOOST_CHECK(edm.isTrackedActor(edm.getIndex(pup)));

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestAnonymousDeerPupStaysAnonymousAndCapturesOnHerd) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    auto& saves = SaveGameManager::Instance();
    loadEmptyPopulatedWorld(34005);

    const EntityHandle adultA = edm.createAnimal(Vector2D(400.0f, 400.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(460.0f, 400.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    const EntityHandle pup = findLivePup("Deer");
    BOOST_REQUIRE(pup.isValid());
    BOOST_CHECK(!edm.hasActorIdentity(edm.getIndex(pup)));

    WorldSaveBlob captured;
    captureAnonymousHerds(worldMgr.getCurrentWorldId(), captured);
    bool sawPupRow = false;
    uint8_t pupSubtype = 0;
    for (uint32_t id = 0; id < 256; ++id) {
        if (edm.getAnimalRoleName(id) == "Pup") {
            pupSubtype = static_cast<uint8_t>(id);
            break;
        }
    }
    for (const AnonymousHerdSaveRecord& record : captured.herds) {
        if (record.subtypeId == pupSubtype) {
            sawPupRow = true;
        }
    }
    BOOST_REQUIRE(sawPupRow);

    Player player;
    DiscoverySaveBlob discovery;
    fillDiscoveryBlob(discovery);
    PlayerStandingSaveBlob standing;
    fillStandingBlob(standing, player.getHandle());
    TrackedActorSaveBlob actors;
    captureTrackedActors(worldMgr.getCurrentWorldId(), actors);
    WorldSaveBlob world;
    fillWorldSaveBlob(world);
    BOOST_REQUIRE(saves.save("slice34_anon.dat", player, discovery, standing, actors, world));

    worldMgr.unloadWorld();
    edm.processDestructionQueue();

    WorldGenerationConfig savedConfig = world.config;
    BOOST_REQUIRE(worldMgr.loadWorld(savedConfig));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice34_anon.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    std::vector<EntityHandle> handles;
    matchingWorldRestore(loadedWorld, loadedActors, InventorySaveBlob{}, handles);

    const EntityHandle restoredPup = findLivePup("Deer");
    BOOST_REQUIRE(restoredPup.isValid());
    BOOST_CHECK(!edm.hasActorIdentity(edm.getIndex(restoredPup)));
    BOOST_CHECK_EQUAL(countLiveSpecies("Deer"), 3u);

    bool coolingParent = false;
    for (const auto& npc : collectNpcs()) {
        if (npc.category != CreatureCategory::Animal) {
            continue;
        }
        const size_t idx = edm.getIndex(npc.handle);
        if (edm.getAnimalRoleName(edm.getCharacterDataByIndex(idx).subtypeId) != "Adult") {
            continue;
        }
        if (Behaviors::breedingCooldownRemaining(idx) > 0.0f) {
            coolingParent = true;
            BOOST_CHECK_CLOSE(Behaviors::breedingCooldownRemaining(idx), 180.0f, 0.001f);
        }
    }
    BOOST_CHECK(coolingParent);

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestTrackedWolfBirthWritesTrackedPup) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34006);

    const EntityHandle adultA = VoidLight::spawnAnimal(Vector2D(400.0f, 400.0f), "Wolf", "Adult");
    const EntityHandle adultB = VoidLight::spawnAnimal(Vector2D(460.0f, 400.0f), "Wolf", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    BOOST_REQUIRE(edm.isTrackedActor(edm.getIndex(adultA)));
    BOOST_REQUIRE(edm.isTrackedActor(edm.getIndex(adultB)));
    const uint32_t idA = edm.getActorIdentity(edm.getIndex(adultA))->id;
    const uint32_t idB = edm.getActorIdentity(edm.getIndex(adultB))->id;
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    const EntityHandle pup = findLivePup("Wolf");
    BOOST_REQUIRE(pup.isValid());
    const size_t pupIdx = edm.getIndex(pup);
    BOOST_REQUIRE(edm.hasActorIdentity(pupIdx));
    const ActorIdentity* identity = edm.getActorIdentity(pupIdx);
    BOOST_REQUIRE(identity != nullptr);
    BOOST_CHECK_EQUAL(identity->significance, ActorIdentity::SIGNIFICANCE_TRACKED);
    BOOST_CHECK_NE(identity->id, 0u);
    BOOST_CHECK_NE(identity->id, idA);
    BOOST_CHECK_NE(identity->id, idB);

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
    BOOST_CHECK_EQUAL(edm.getIndex(pup), SIZE_MAX);
}

BOOST_AUTO_TEST_CASE(TestBirthAppendsPopulateRegistry) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34007);

    const EntityHandle adultA = edm.createAnimal(Vector2D(400.0f, 400.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(460.0f, 400.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    const std::string worldId = worldMgr.getCurrentWorldId();
    const size_t before = worldMgr.getPopulatedNpcCount(worldId);
    tickBreeding(worldId, 1.0f);
    BOOST_CHECK_EQUAL(worldMgr.getPopulatedNpcCount(worldId), before + 1);
    const EntityHandle pup = findLivePup("Deer");
    BOOST_REQUIRE(pup.isValid());

    worldMgr.clearPopulatedNpcs(worldId);
    edm.processDestructionQueue();
    BOOST_CHECK_EQUAL(edm.getIndex(pup), SIZE_MAX);

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestCoolingParentDoesNotPair) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34008);

    const EntityHandle adultA = edm.createAnimal(Vector2D(400.0f, 400.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(460.0f, 400.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    BOOST_REQUIRE(findLivePup("Deer").isValid());
    const size_t afterFirst = countLiveSpecies("Deer");
    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    BOOST_CHECK_EQUAL(countLiveSpecies("Deer"), afterFirst);

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_CASE(TestZeroHzAnonymousHerdBirthDoesNotWake) {
    auto& worldMgr = WorldManager::Instance();
    auto& edm = EntityDataManager::Instance();
    loadEmptyPopulatedWorld(34009);

    const EntityHandle adultA = edm.createAnimal(Vector2D(2400.0f, 2400.0f), "Deer", "Adult");
    const EntityHandle adultB = edm.createAnimal(Vector2D(2460.0f, 2400.0f), "Deer", "Adult");
    BOOST_REQUIRE(adultA.isValid());
    BOOST_REQUIRE(adultB.isValid());
    BOOST_REQUIRE(!edm.hasActorIdentity(edm.getIndex(adultA)));
    BOOST_REQUIRE(!edm.hasActorIdentity(edm.getIndex(adultB)));
    edm.setSimulationTier(adultA, SimulationTier::Hibernated);
    edm.setSimulationTier(adultB, SimulationTier::Hibernated);
    const EntityHandle seed[] = {adultA, adultB};
    registerHandles(seed);

    tickBreeding(worldMgr.getCurrentWorldId(), 1.0f);
    const EntityHandle pup = findLivePup("Deer");
    BOOST_REQUIRE(pup.isValid());
    BOOST_CHECK(!edm.hasActorIdentity(edm.getIndex(pup)));
    BOOST_CHECK(edm.getHotDataByIndex(edm.getIndex(adultA)).tier == SimulationTier::Hibernated);
    BOOST_CHECK(edm.getHotDataByIndex(edm.getIndex(adultB)).tier == SimulationTier::Hibernated);

    worldMgr.unloadWorld();
    edm.processDestructionQueue();
}

BOOST_AUTO_TEST_SUITE_END()
