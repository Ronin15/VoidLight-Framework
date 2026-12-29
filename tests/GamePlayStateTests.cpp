/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE GamePlayStateTests
#include <boost/test/unit_test.hpp>

#include "ai/BehaviorConfig.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/SeasonHerd.hpp"
#include "controllers/social/SocialController.hpp"
#include "core/GameEngine.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "entities/Entity.hpp"
#include "entities/Player.hpp"
#include "events/WeatherEvent.hpp"
#include "gameStates/GamePlayState.hpp"
#include "gameStates/LoadingState.hpp"
#include "gameStates/MainMenuState.hpp"
#include "gameStates/PauseState.hpp"
#include "managers/AIManager.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EntityDataTypes.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameStateManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/ParticleManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ProjectileManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/SaveGameManager.hpp"
#include "managers/UIManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/WorldData.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr float kPlayDeltaTime = 0.016f;
constexpr int kWindowWidth = 1920;
constexpr int kWindowHeight = 1080;

bool discoveryBytesClear(const std::vector<uint8_t>& bytes) {
    for (uint8_t byte : bytes) {
        if (byte != 0) {
            return false;
        }
    }
    return true;
}

bool discoveryBitOn(const std::vector<uint8_t>& bytes, int chunksX, int chunkX,
    int chunkY) {
    const int index = chunkY * chunksX + chunkX;
    const size_t byteIndex = static_cast<size_t>(index / 8);
    const uint8_t mask = static_cast<uint8_t>(1u << (index % 8));
    return byteIndex < bytes.size() && (bytes[byteIndex] & mask) != 0;
}

void copyDiscoveryOrFail(std::string& worldId, int& chunksX, int& chunksY,
    std::vector<uint8_t>& bytes) {
    BOOST_REQUIRE(WorldManager::Instance().copyDiscovery(worldId, chunksX, chunksY, bytes));
}

Vector2D playerPositionOrFail() {
    auto& edm = EntityDataManager::Instance();
    const auto playerIndices = edm.getIndicesByKind(EntityKind::Player);
    BOOST_REQUIRE_EQUAL(playerIndices.size(), 1u);
    return edm.getTransformByIndex(playerIndices.front()).position;
}

void checkPlayerNeighborhoodMarked() {
    const Vector2D position = playerPositionOrFail();
    const int tileX = static_cast<int>(std::floor(position.getX() / VoidLight::TILE_SIZE));
    const int tileY = static_cast<int>(std::floor(position.getY() / VoidLight::TILE_SIZE));

    std::string worldId;
    int chunksX = 0;
    int chunksY = 0;
    std::vector<uint8_t> bytes;
    copyDiscoveryOrFail(worldId, chunksX, chunksY, bytes);
    BOOST_REQUIRE_GT(chunksX, 0);
    BOOST_REQUIRE_GT(chunksY, 0);

    const int chunkX = tileX / VoidLight::DISCOVERY_CHUNK_TILES;
    const int chunkY = tileY / VoidLight::DISCOVERY_CHUNK_TILES;
    BOOST_REQUIRE_GE(chunkX, 0);
    BOOST_REQUIRE_GE(chunkY, 0);
    BOOST_REQUIRE_LT(chunkX, chunksX);
    BOOST_REQUIRE_LT(chunkY, chunksY);

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int neighborX = chunkX + dx;
            const int neighborY = chunkY + dy;
            if (neighborX < 0 || neighborY < 0 || neighborX >= chunksX ||
                neighborY >= chunksY) {
                continue;
            }
            BOOST_CHECK(discoveryBitOn(bytes, chunksX, neighborX, neighborY));
        }
    }
}

class GamePlayStateFixture {
public:
    GamePlayStateFixture() {
        GameEngine::Instance().setSizeInPixels(kWindowWidth, kWindowHeight);
        GameEngine::Instance().setGlobalPause(false);

        // ThreadSystem cannot re-init after clean(); keep it for the process.
        static bool threadSystemStarted = false;
        if (!threadSystemStarted) {
            BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init());
            threadSystemStarted = true;
        }
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(GameTimeManager::Instance().init());
        BOOST_REQUIRE(UIManager::Instance().init());
        UIManager::Instance().onWindowResize(kWindowWidth, kWindowHeight);
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(WorldResourceManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());
        BOOST_REQUIRE(AIManager::Instance().init());
        BOOST_REQUIRE(ParticleManager::Instance().init());
        BOOST_REQUIRE(BackgroundSimulationManager::Instance().init());
        BOOST_REQUIRE(ProjectileManager::Instance().init());
        BOOST_REQUIRE(WorldManager::Instance().init());

        VoidLight::WorldGenerationConfig config;
        config.width = 64;
        config.height = 64;
        config.seed = 7;
        config.elevationFrequency = 0.1f;
        config.humidityFrequency = 0.1f;
        config.waterLevel = 0.3f;
        config.mountainLevel = 0.7f;
        config.populate = false;
        BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

        auto playState = std::make_unique<GamePlayState>();
        mp_playState = playState.get();
        m_stateManager.addState(std::move(playState));
        m_stateManager.addState(std::make_unique<PauseState>());
    }

    ~GamePlayStateFixture() {
        m_stateManager.clearAllStates();
        mp_playState = nullptr;

        WorldManager::Instance().clean();
        ProjectileManager::Instance().clean();
        BackgroundSimulationManager::Instance().clean();
        ParticleManager::Instance().clean();
        AIManager::Instance().clean();
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        WorldResourceManager::Instance().clean();
        EntityDataManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        UIManager::Instance().prepareForStateTransition();
        EventManager::Instance().clean();
        GameEngine::Instance().setGlobalPause(false);
        VoidLight::WorkerBudgetManager::Instance().prepareForStateTransition();
    }

protected:
    // First enter records loading intent. The following update clears that
    // intent. The world is already loaded, so the second enter is the
    // production world-ready path that creates the player.
    void enterWorldReadyPlay() {
        BOOST_REQUIRE(mp_playState != nullptr);
        m_stateManager.changeState(GameStateId::GAME_PLAY);
        m_stateManager.update(kPlayDeltaTime);
        BOOST_REQUIRE(mp_playState->enter());
        BOOST_REQUIRE_EQUAL(
            EntityDataManager::Instance().getEntityCount(EntityKind::Player), 1u);
    }

    GameStateManager m_stateManager;
    GamePlayState* mp_playState{nullptr};
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(GamePlayStateDiscoveryTests, GamePlayStateFixture)

BOOST_AUTO_TEST_CASE(TestGamePlayStateUpdateMarksPlayerDiscovery) {
    enterWorldReadyPlay();

    std::string worldId;
    int chunksX = 0;
    int chunksY = 0;
    std::vector<uint8_t> bytes;
    copyDiscoveryOrFail(worldId, chunksX, chunksY, bytes);
    BOOST_CHECK(discoveryBytesClear(bytes));

    m_stateManager.update(kPlayDeltaTime);
    checkPlayerNeighborhoodMarked();
}

BOOST_AUTO_TEST_CASE(TestPauseSkipsGamePlayStateDiscoveryMark) {
    enterWorldReadyPlay();

    std::string worldId;
    int chunksX = 0;
    int chunksY = 0;
    std::vector<uint8_t> bytes;
    copyDiscoveryOrFail(worldId, chunksX, chunksY, bytes);
    BOOST_CHECK(discoveryBytesClear(bytes));

    m_stateManager.pushState(GameStateId::PAUSE);
    m_stateManager.update(kPlayDeltaTime);
    copyDiscoveryOrFail(worldId, chunksX, chunksY, bytes);
    BOOST_CHECK(discoveryBytesClear(bytes));

    m_stateManager.popState();
    m_stateManager.update(kPlayDeltaTime);
    checkPlayerNeighborhoodMarked();
}

BOOST_AUTO_TEST_SUITE_END()

namespace {

EntityHandle livePlayerHandle() {
    auto& edm = EntityDataManager::Instance();
    const auto playerIndices = edm.getIndicesByKind(EntityKind::Player);
    BOOST_REQUIRE_EQUAL(playerIndices.size(), 1u);
    return edm.getHandle(playerIndices.front());
}

Vector2D settlementSpawnOrCenter() {
    const auto settlements = WorldManager::Instance().getSettlements();
    if (!settlements.empty()) {
        const auto& home = settlements.front();
        return Vector2D(
            (static_cast<float>(home.centerTileX) + 1.5f) * VoidLight::TILE_SIZE,
            (static_cast<float>(home.centerTileY) + 0.5f) * VoidLight::TILE_SIZE);
    }
    return Vector2D(kWindowWidth / 2.0f, kWindowHeight / 2.0f);
}

EntityHandle findTrackedMerchant() {
    auto& edm = EntityDataManager::Instance();
    for (const size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const EntityHandle handle = edm.getHandle(idx);
        if (edm.isTrackedActor(idx) && edm.isNPCMerchant(handle)) {
            return handle;
        }
    }
    return {};
}

EntityHandle findTrackedActorById(uint32_t id) {
    auto& edm = EntityDataManager::Instance();
    for (const size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const ActorIdentity* identity = edm.getActorIdentity(idx);
        if (identity && identity->id == id) {
            return edm.getHandle(idx);
        }
    }
    return {};
}

void rewriteCurrentSlotWorldWidth(int width) {
    Player loaded;
    DiscoverySaveBlob discovery;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    WorldSaveBlob world;
    InventorySaveBlob inventories;
    SessionSaveBlob session;
    HealthSaveBlob health;
    StanceSaveBlob stance;
    TrackedMemorySaveBlob memories;
    BOOST_REQUIRE(SaveGameManager::Instance().loadFromSlot(SaveGameManager::kCurrentPlaySlot,
        loaded, discovery, standing, actors, world, inventories, session, health, stance,
        memories));
    // Save and load reject non-positive dimensions. A huge positive width
    // still loads, then saved generate fails and Loading hands off with no world.
    world.config.width = width;
    BOOST_REQUIRE(SaveGameManager::Instance().saveToSlot(SaveGameManager::kCurrentPlaySlot,
        loaded, discovery, standing, actors, world, inventories, session, health, stance,
        memories));
    loaded.clean();
}

void corruptCurrentSlotFile() {
    std::ofstream file("tests/test_data/game_saves/save_slot_1.dat",
        std::ios::binary | std::ios::trunc);
    BOOST_REQUIRE(file.is_open());
    file << "not-a-save";
    BOOST_REQUIRE(file.good());
}

void patchCurrentSlotVersion(uint32_t version) {
    std::fstream file("tests/test_data/game_saves/save_slot_1.dat",
        std::ios::binary | std::ios::in | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    SaveGameHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
    header.version = version;
    file.seekp(0);
    file.write(reinterpret_cast<const char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
}

void advanceClockToSummer() {
    auto& time = GameTimeManager::Instance();
    for (int day = 1; day <= 120 && time.getSeason() != Season::Summer; ++day) {
        time.setGameDay(day);
    }
    BOOST_REQUIRE(time.getSeason() == Season::Summer);
}

EntityHandle findAdultWanderAnimal() {
    auto& edm = EntityDataManager::Instance();
    EntityHandle fallback{};
    for (const size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        if (character.category != CreatureCategory::Animal) {
            continue;
        }
        const auto ref = edm.getBehaviorConfigRef(idx);
        if (ref.type != BehaviorType::Wander) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(idx);
        if (edm.getSpeciesName(character.typeId) == "Deer" &&
            edm.getAnimalRoleName(character.subtypeId) == "Adult") {
            return handle;
        }
        if (!fallback.isValid()) {
            const AnimalRoleInfo* role =
                edm.getAnimalRoleInfo(std::string(edm.getAnimalRoleName(character.subtypeId)));
            if (role && role->hasSeasonRow) {
                fallback = handle;
            }
        }
    }
    return fallback;
}

EntityHandle findAnimalAt(const Vector2D& pose) {
    auto& edm = EntityDataManager::Instance();
    for (const size_t idx : edm.getIndicesByKind(EntityKind::NPC)) {
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        if (character.category != CreatureCategory::Animal) {
            continue;
        }
        const Vector2D& position = edm.getTransformByIndex(idx).position;
        if (std::fabs(position.getX() - pose.getX()) <= 0.001f &&
            std::fabs(position.getY() - pose.getY()) <= 0.001f) {
            return edm.getHandle(idx);
        }
    }
    return {};
}

Vector2D wanderHomeAnchor(EntityHandle handle) {
    auto& edm = EntityDataManager::Instance();
    const size_t index = edm.getIndex(handle);
    BOOST_REQUIRE_NE(index, SIZE_MAX);
    const auto ref = edm.getBehaviorConfigRef(index);
    BOOST_REQUIRE(ref.type == BehaviorType::Wander);
    return edm.getWanderState(ref.index).homeAnchor;
}

class GamePlaySaveLoadFixture {
public:
    GamePlaySaveLoadFixture() {
        GameEngine::Instance().setSizeInPixels(kWindowWidth, kWindowHeight);
        GameEngine::Instance().setGlobalPause(false);

        static bool threadSystemStarted = false;
        if (!threadSystemStarted) {
            BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init());
            threadSystemStarted = true;
        }
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(GameTimeManager::Instance().init());
        BOOST_REQUIRE(UIManager::Instance().init());
        UIManager::Instance().onWindowResize(kWindowWidth, kWindowHeight);
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(WorldResourceManager::Instance().init());
        BOOST_REQUIRE(CollisionManager::Instance().init());
        BOOST_REQUIRE(PathfinderManager::Instance().init());
        BOOST_REQUIRE(AIManager::Instance().init());
        BOOST_REQUIRE(ParticleManager::Instance().init());
        BOOST_REQUIRE(BackgroundSimulationManager::Instance().init());
        BOOST_REQUIRE(ProjectileManager::Instance().init());
        BOOST_REQUIRE(WorldManager::Instance().init());

        std::error_code ec;
        std::filesystem::create_directories("tests/test_data", ec);
        BOOST_REQUIRE(!ec);
        SaveGameManager::Instance().setSaveDirectory("tests/test_data");
        BOOST_REQUIRE(SaveGameManager::Instance().init());
        std::filesystem::remove("tests/test_data/game_saves/save_slot_1.dat", ec);

        auto playState = std::make_unique<GamePlayState>();
        mp_playState = playState.get();
        m_stateManager.addState(std::move(playState));
        m_stateManager.addState(std::make_unique<PauseState>());
        m_stateManager.addState(std::make_unique<LoadingState>());
        m_stateManager.addState(std::make_unique<MainMenuState>());
    }

    ~GamePlaySaveLoadFixture() {
        m_stateManager.clearAllStates();
        mp_playState = nullptr;

        std::error_code ec;
        SaveGameManager::Instance().setSaveDirectory("tests/test_data");
        std::filesystem::remove("tests/test_data/game_saves/save_slot_1.dat", ec);
        std::filesystem::remove("tests/test_data/blocked_save_root", ec);

        WorldManager::Instance().clean();
        ProjectileManager::Instance().clean();
        BackgroundSimulationManager::Instance().clean();
        ParticleManager::Instance().clean();
        AIManager::Instance().clean();
        PathfinderManager::Instance().clean();
        CollisionManager::Instance().clean();
        WorldResourceManager::Instance().clean();
        EntityDataManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        UIManager::Instance().prepareForStateTransition();
        EventManager::Instance().clean();
        GameEngine::Instance().setGlobalPause(false);
        VoidLight::WorkerBudgetManager::Instance().prepareForStateTransition();
    }

protected:
    void pumpUntilPlayReady() {
        for (int i = 0; i < 800; ++i) {
            m_stateManager.update(kPlayDeltaTime);
            EventManager::Instance().update();
            if (WorldManager::Instance().hasActiveWorld() &&
                EntityDataManager::Instance().getEntityCount(EntityKind::Player) == 1u &&
                PathfinderManager::Instance().isGridReady()) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        BOOST_FAIL("Timed out waiting for GamePlayState to become world-ready");
    }

    void startNewGame() {
        BOOST_REQUIRE(mp_playState != nullptr);
        mp_playState->requestNewGame();
        m_stateManager.changeState(GameStateId::GAME_PLAY);
        pumpUntilPlayReady();
    }

    void pumpUntilMainMenu() {
        for (int i = 0; i < 800; ++i) {
            m_stateManager.update(kPlayDeltaTime);
            EventManager::Instance().update();
            if (UIManager::Instance().hasComponent("mainmenu_start_game_btn") &&
                EntityDataManager::Instance().getEntityCount(EntityKind::Player) == 0u &&
                !WorldManager::Instance().hasActiveWorld()) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        BOOST_FAIL("Timed out waiting for Main Menu after a failed saved load");
    }

    void leaveToMainMenu() {
        m_stateManager.changeStateClearingStack(GameStateId::MAIN_MENU);
        BOOST_REQUIRE(UIManager::Instance().hasComponent("mainmenu_start_game_btn"));
    }

    void loadFromMainMenu() {
        BOOST_REQUIRE(mp_playState != nullptr);
        mp_playState->requestSavedLoad();
        m_stateManager.changeState(GameStateId::GAME_PLAY);
    }

    GameStateManager m_stateManager;
    GamePlayState* mp_playState{nullptr};
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(GamePlayStateSaveLoadTests, GamePlaySaveLoadFixture)

BOOST_AUTO_TEST_CASE(TestSaveCurrentSlotWritesVersion8Tails) {
    startNewGame();

    auto& edm = EntityDataManager::Instance();
    const EntityHandle player = livePlayerHandle();
    const Vector2D savedPlace(180.0f, 220.0f);
    edm.getTransform(player).position = savedPlace;
    edm.getTransform(player).previousPosition = savedPlace;
    edm.setCharacterHealth(player, 42.0f);

    BOOST_REQUIRE(mp_playState->saveCurrentSlot());

    Player loaded;
    DiscoverySaveBlob discovery;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    WorldSaveBlob world;
    InventorySaveBlob inventories;
    SessionSaveBlob session;
    HealthSaveBlob health;
    StanceSaveBlob stance;
    TrackedMemorySaveBlob memories;
    BOOST_REQUIRE(SaveGameManager::Instance().loadFromSlot(SaveGameManager::kCurrentPlaySlot,
        loaded, discovery, standing, actors, world, inventories, session, health, stance,
        memories));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), savedPlace.getX(), 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), savedPlace.getY(), 0.001f);
    BOOST_CHECK(!world.worldId.empty());
    BOOST_CHECK_EQUAL(session.worldId, world.worldId);
    BOOST_CHECK_EQUAL(health.hasPlayer, 1);
    BOOST_CHECK_EQUAL(stance.worldId, world.worldId);
    BOOST_CHECK_EQUAL(memories.worldId, world.worldId);
    for (const TrackedMemorySaveRecord& memory : memories.records) {
        bool foundNpc = false;
        for (const TrackedActorSaveRecord& actor : actors.records) {
            if (actor.id != memory.actorId) {
                continue;
            }
            BOOST_CHECK_EQUAL(actor.category, static_cast<uint8_t>(CreatureCategory::NPC));
            foundNpc = true;
            break;
        }
        BOOST_CHECK(foundNpc);
    }
    loaded.clean();
}

BOOST_AUTO_TEST_CASE(TestSavedLoadRestoresPlaySession) {
    startNewGame();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    auto& time = GameTimeManager::Instance();
    const EntityHandle player = livePlayerHandle();
    const Vector2D savedPlace(196.0f, 244.0f);
    edm.getTransform(player).position = savedPlace;
    edm.getTransform(player).previousPosition = savedPlace;
    edm.setCharacterHealth(player, 42.0f);

    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    BOOST_REQUIRE(gold.isValid());
    const uint32_t inventory = edm.getCharacterData(player).inventoryIndex;
    std::array<InventorySlotData, 1> slots{};
    slots[0].resourceHandle = gold;
    slots[0].quantity = 17;
    BOOST_REQUIRE(edm.replaceInventorySlots(inventory, slots));

    ai.adjustPlayerStanding(player, 1, 8);
    const int8_t savedStanding = ai.getPlayerStanding(player, 1);
    BOOST_REQUIRE_EQUAL(savedStanding, 8);

    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIndex = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIndex, SIZE_MAX);
    const ActorIdentity* merchantIdentity = edm.getActorIdentity(merchantIndex);
    BOOST_REQUIRE(merchantIdentity != nullptr);
    const uint32_t savedMerchantId = merchantIdentity->id;
    const Vector2D savedMerchantPlace(212.0f, 188.0f);
    edm.getTransform(merchant).position = savedMerchantPlace;
    edm.getTransform(merchant).previousPosition = savedMerchantPlace;
    const uint32_t merchantInventory = edm.getNPCInventoryIndex(merchant);
    BOOST_REQUIRE_NE(merchantInventory, INVALID_INVENTORY_INDEX);
    std::array<InventorySlotData, 1> merchantSlots{};
    merchantSlots[0].resourceHandle = gold;
    merchantSlots[0].quantity = 23;
    BOOST_REQUIRE(edm.replaceInventorySlots(merchantInventory, merchantSlots));

    ai.setCurrentWeather(WeatherType::Rainy);
    time.setGameDay(5);
    time.setGameHour(17.25f);
    const float savedHour = time.getGameHour();
    const int savedDay = time.getGameDay();
    const std::string savedWorldId = WorldManager::Instance().getCurrentWorldId();
    std::string savedDiscoveryWorldId;
    int savedChunksX = 0;
    int savedChunksY = 0;
    std::vector<uint8_t> savedDiscoveryBytes;
    copyDiscoveryOrFail(savedDiscoveryWorldId, savedChunksX, savedChunksY,
        savedDiscoveryBytes);

    m_stateManager.pushState(GameStateId::PAUSE);
    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    mp_playState->requestSavedLoad();
    m_stateManager.changeStateClearingStack(GameStateId::GAME_PLAY);
    pumpUntilPlayReady();

    const EntityHandle restored = livePlayerHandle();
    const Vector2D restoredPlace = edm.getTransform(restored).position;
    BOOST_CHECK_CLOSE(restoredPlace.getX(), savedPlace.getX(), 0.001f);
    BOOST_CHECK_CLOSE(restoredPlace.getY(), savedPlace.getY(), 0.001f);
    BOOST_CHECK_CLOSE(edm.getCharacterData(restored).health, 42.0f, 0.001f);
    BOOST_CHECK_EQUAL(
        edm.getInventoryQuantity(edm.getCharacterData(restored).inventoryIndex, gold), 17);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(restored, 1), savedStanding);
    BOOST_CHECK(ai.getCurrentWeather() == WeatherType::Rainy);
    BOOST_CHECK_CLOSE(time.getGameHour(), savedHour, 0.001f);
    BOOST_CHECK_EQUAL(time.getGameDay(), savedDay);
    BOOST_CHECK_EQUAL(WorldManager::Instance().getCurrentWorldId(), savedWorldId);

    std::string restoredDiscoveryWorldId;
    int restoredChunksX = 0;
    int restoredChunksY = 0;
    std::vector<uint8_t> restoredDiscoveryBytes;
    copyDiscoveryOrFail(restoredDiscoveryWorldId, restoredChunksX, restoredChunksY,
        restoredDiscoveryBytes);
    BOOST_CHECK_EQUAL(restoredDiscoveryWorldId, savedDiscoveryWorldId);
    BOOST_CHECK_EQUAL(restoredChunksX, savedChunksX);
    BOOST_CHECK_EQUAL(restoredChunksY, savedChunksY);
    BOOST_CHECK(restoredDiscoveryBytes == savedDiscoveryBytes);

    const EntityHandle restoredMerchant = findTrackedActorById(savedMerchantId);
    BOOST_REQUIRE(restoredMerchant.isValid());
    const Vector2D restoredMerchantPlace = edm.getTransform(restoredMerchant).position;
    BOOST_CHECK_CLOSE(restoredMerchantPlace.getX(), savedMerchantPlace.getX(), 0.001f);
    BOOST_CHECK_CLOSE(restoredMerchantPlace.getY(), savedMerchantPlace.getY(), 0.001f);
    BOOST_CHECK_EQUAL(
        edm.getInventoryQuantity(edm.getNPCInventoryIndex(restoredMerchant), gold), 23);

    m_stateManager.update(kPlayDeltaTime);
    EventManager::Instance().update();
    const std::string status = UIManager::Instance().getText("time_label");
    BOOST_CHECK(status.find("Rainy") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(TestSaveLeaveMainMenuLoadRestoresPlaySession) {
    startNewGame();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const EntityHandle player = livePlayerHandle();
    const Vector2D savedPlace(204.0f, 236.0f);
    edm.getTransform(player).position = savedPlace;
    edm.getTransform(player).previousPosition = savedPlace;
    edm.setCharacterHealth(player, 37.0f);

    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    BOOST_REQUIRE(gold.isValid());
    const uint32_t inventory = edm.getCharacterData(player).inventoryIndex;
    std::array<InventorySlotData, 1> slots{};
    slots[0].resourceHandle = gold;
    slots[0].quantity = 19;
    BOOST_REQUIRE(edm.replaceInventorySlots(inventory, slots));

    ai.adjustPlayerStanding(player, 1, 6);
    const int8_t savedStanding = ai.getPlayerStanding(player, 1);
    BOOST_REQUIRE_EQUAL(savedStanding, 6);
    ai.setCurrentWeather(WeatherType::Rainy);

    m_stateManager.pushState(GameStateId::PAUSE);
    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    leaveToMainMenu();
    loadFromMainMenu();
    pumpUntilPlayReady();

    const EntityHandle restored = livePlayerHandle();
    const Vector2D restoredPlace = edm.getTransform(restored).position;
    BOOST_CHECK_CLOSE(restoredPlace.getX(), savedPlace.getX(), 0.001f);
    BOOST_CHECK_CLOSE(restoredPlace.getY(), savedPlace.getY(), 0.001f);
    BOOST_CHECK_CLOSE(edm.getCharacterData(restored).health, 37.0f, 0.001f);
    BOOST_CHECK_EQUAL(
        edm.getInventoryQuantity(edm.getCharacterData(restored).inventoryIndex, gold), 19);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(restored, 1), savedStanding);
    BOOST_CHECK(ai.getCurrentWeather() == WeatherType::Rainy);

    m_stateManager.update(kPlayDeltaTime);
    EventManager::Instance().update();
    const std::string status = UIManager::Instance().getText("time_label");
    BOOST_CHECK(status.find("Rainy") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(TestFailedSlotReadReturnsToMenuAndNewGameGenerates) {
    startNewGame();
    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    leaveToMainMenu();
    corruptCurrentSlotFile();

    loadFromMainMenu();
    pumpUntilMainMenu();
    BOOST_CHECK(!UIManager::Instance().hasComponent("time_label"));
    BOOST_CHECK_EQUAL(EntityDataManager::Instance().getEntityCount(EntityKind::Player), 0u);
    BOOST_CHECK(!WorldManager::Instance().hasActiveWorld());

    startNewGame();
    BOOST_REQUIRE(WorldManager::Instance().hasActiveWorld());
    const EntityHandle player = livePlayerHandle();
    const Vector2D spawn = settlementSpawnOrCenter();
    const Vector2D place = EntityDataManager::Instance().getTransform(player).position;
    BOOST_CHECK_CLOSE(place.getX(), spawn.getX(), 0.001f);
    BOOST_CHECK_CLOSE(place.getY(), spawn.getY(), 0.001f);
}

BOOST_AUTO_TEST_CASE(TestMissingWorldAfterSavedGenerateReturnsToMenuAndNewGameGenerates) {
    startNewGame();
    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    rewriteCurrentSlotWorldWidth(1'000'000'000);
    leaveToMainMenu();

    loadFromMainMenu();
    pumpUntilMainMenu();
    BOOST_CHECK(!UIManager::Instance().hasComponent("time_label"));
    BOOST_CHECK_EQUAL(EntityDataManager::Instance().getEntityCount(EntityKind::Player), 0u);
    BOOST_CHECK(!WorldManager::Instance().hasActiveWorld());

    startNewGame();
    BOOST_REQUIRE(WorldManager::Instance().hasActiveWorld());
    const EntityHandle player = livePlayerHandle();
    const Vector2D spawn = settlementSpawnOrCenter();
    const Vector2D place = EntityDataManager::Instance().getTransform(player).position;
    BOOST_CHECK_CLOSE(place.getX(), spawn.getX(), 0.001f);
    BOOST_CHECK_CLOSE(place.getY(), spawn.getY(), 0.001f);
}

BOOST_AUTO_TEST_CASE(TestRequestNewGameGeneratesSettlementSpawn) {
    startNewGame();

    const EntityHandle player = livePlayerHandle();
    const Vector2D spawn = settlementSpawnOrCenter();
    const Vector2D place = EntityDataManager::Instance().getTransform(player).position;
    BOOST_CHECK_CLOSE(place.getX(), spawn.getX(), 0.001f);
    BOOST_CHECK_CLOSE(place.getY(), spawn.getY(), 0.001f);

    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    BOOST_REQUIRE(gold.isValid());
    const uint32_t inventory =
        EntityDataManager::Instance().getCharacterData(player).inventoryIndex;
    BOOST_CHECK_EQUAL(
        EntityDataManager::Instance().getInventoryQuantity(inventory, gold), 100);
}

BOOST_AUTO_TEST_CASE(TestSavedLoadRestoresSeasonHerdHome) {
    startNewGame();
    advanceClockToSummer();

    const EntityHandle animal = findAdultWanderAnimal();
    BOOST_REQUIRE(animal.isValid());
    auto& edm = EntityDataManager::Instance();
    const Vector2D savedPose = edm.getTransform(animal).position;

    auto& time = GameTimeManager::Instance();
    const float savedHour = time.getGameHour();
    const int savedDay = time.getGameDay();

    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    mp_playState->requestSavedLoad();
    m_stateManager.changeStateClearingStack(GameStateId::GAME_PLAY);
    pumpUntilPlayReady();

    const EntityHandle restored = findAnimalAt(savedPose);
    BOOST_REQUIRE(restored.isValid());
    const Vector2D restoredHome = wanderHomeAnchor(restored);
    BOOST_CHECK_CLOSE(restoredHome.getX(), savedPose.getX() - 256.0f, 0.001f);
    BOOST_CHECK_CLOSE(restoredHome.getY(), savedPose.getY(), 0.001f);

    Vector2D liveHome{};
    const size_t restoredIndex = edm.getIndex(restored);
    BOOST_REQUIRE_NE(restoredIndex, SIZE_MAX);
    BOOST_REQUIRE(Behaviors::trySeasonHerdHome(restoredIndex, Season::Summer, liveHome));
    BOOST_CHECK_CLOSE(liveHome.getX(), savedPose.getX(), 0.001f);
    BOOST_CHECK_CLOSE(liveHome.getY(), savedPose.getY(), 0.001f);
    BOOST_CHECK_CLOSE(time.getGameHour(), savedHour, 0.001f);
    BOOST_CHECK_EQUAL(time.getGameDay(), savedDay);
}

BOOST_AUTO_TEST_CASE(TestOlderSlotLoadUnOffsetsSeasonHerdHome) {
    startNewGame();
    advanceClockToSummer();

    const EntityHandle animal = findAdultWanderAnimal();
    BOOST_REQUIRE(animal.isValid());
    auto& edm = EntityDataManager::Instance();
    const Vector2D savedPose = edm.getTransform(animal).position;

    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    // Version 9 is the previous writer. Versions below 9 omit breedingCooldown,
    // so a header-only stamp of those versions cannot parse a current actor tail.
    patchCurrentSlotVersion(9);
    BOOST_REQUIRE(GameTimeManager::Instance().getSeason() == Season::Summer);

    mp_playState->requestSavedLoad();
    m_stateManager.changeStateClearingStack(GameStateId::GAME_PLAY);
    pumpUntilPlayReady();

    BOOST_CHECK(GameTimeManager::Instance().getSeason() == Season::Summer);
    const EntityHandle restored = findAnimalAt(savedPose);
    BOOST_REQUIRE(restored.isValid());
    const Vector2D restoredHome = wanderHomeAnchor(restored);
    BOOST_CHECK_CLOSE(restoredHome.getX(), savedPose.getX() - 256.0f, 0.001f);
    BOOST_CHECK_CLOSE(restoredHome.getY(), savedPose.getY(), 0.001f);
}

BOOST_AUTO_TEST_CASE(TestPauseSaveFailureShowsDialog) {
    startNewGame();
    m_stateManager.pushState(GameStateId::PAUSE);
    m_stateManager.update(kPlayDeltaTime);

    const std::string blockedRoot = "tests/test_data/blocked_save_root";
    {
        std::ofstream blocker(blockedRoot, std::ios::trunc);
        BOOST_REQUIRE(blocker.is_open());
        blocker << "not-a-directory";
    }
    SaveGameManager::Instance().setSaveDirectory(blockedRoot);

    auto& ui = UIManager::Instance();
    ui.simulateClick("pause_save_btn");
    m_stateManager.update(kPlayDeltaTime);

    BOOST_CHECK(ui.isComponentVisible("pause_save_failed_panel"));
    BOOST_CHECK(!ui.isComponentVisible("pause_resume_btn"));
    BOOST_CHECK(!ui.isComponentVisible("pause_save_btn"));
    BOOST_CHECK(!ui.isComponentVisible("pause_load_btn"));
    BOOST_CHECK(!ui.isComponentVisible("pause_settings_btn"));
    BOOST_CHECK(!ui.isComponentVisible("pause_mainmenu_btn"));
    BOOST_CHECK(!SaveGameManager::Instance().slotExists(SaveGameManager::kCurrentPlaySlot));
    BOOST_CHECK(!ui.isComponentVisible("pause_load_confirm_panel"));

    ui.simulateClick("pause_save_failed_ok_btn");
    m_stateManager.update(kPlayDeltaTime);

    BOOST_CHECK(!ui.isComponentVisible("pause_save_failed_panel"));
    BOOST_CHECK(ui.isComponentVisible("pause_resume_btn"));
    BOOST_CHECK(ui.isComponentVisible("pause_save_btn"));
    BOOST_CHECK(ui.isComponentVisible("pause_load_btn"));
    BOOST_CHECK(ui.isComponentVisible("pause_settings_btn"));
    BOOST_CHECK(ui.isComponentVisible("pause_mainmenu_btn"));
    BOOST_CHECK(ui.hasComponent("pause_title"));

    SaveGameManager::Instance().setSaveDirectory("tests/test_data");
    std::error_code ec;
    std::filesystem::remove(blockedRoot, ec);
}

BOOST_AUTO_TEST_CASE(TestOlderSlotAppliesPrefixPlaceAndKeepsStarterPack) {
    startNewGame();

    auto& edm = EntityDataManager::Instance();
    const EntityHandle player = livePlayerHandle();
    const Vector2D savedPlace(150.0f, 175.0f);
    edm.getTransform(player).position = savedPlace;
    edm.getTransform(player).previousPosition = savedPlace;

    m_stateManager.changeState(GameStateId::MAIN_MENU);

    Player writer;
    writer.setPosition(savedPlace);
    BOOST_REQUIRE(SaveGameManager::Instance().saveToSlot(
        SaveGameManager::kCurrentPlaySlot, writer));
    writer.clean();

    mp_playState->requestSavedLoad();
    m_stateManager.changeState(GameStateId::GAME_PLAY);
    pumpUntilPlayReady();

    const EntityHandle restored = livePlayerHandle();
    const Vector2D restoredPlace = edm.getTransform(restored).position;
    BOOST_CHECK_CLOSE(restoredPlace.getX(), savedPlace.getX(), 0.001f);
    BOOST_CHECK_CLOSE(restoredPlace.getY(), savedPlace.getY(), 0.001f);

    const auto gold = ResourceTemplateManager::Instance().getHandleById("gold_coins");
    BOOST_REQUIRE(gold.isValid());
    BOOST_CHECK_EQUAL(edm.getInventoryQuantity(
                          edm.getCharacterData(restored).inventoryIndex, gold),
        100);

    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIndex = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIndex, SIZE_MAX);
    BOOST_REQUIRE(edm.hasMemoryData(merchantIndex));
    const NPCMemoryData& memory = edm.getMemoryData(merchantIndex);
    BOOST_CHECK(memory.isValid());
    BOOST_CHECK_CLOSE(memory.emotions.aggression, 0.0f, 0.001f);
    BOOST_CHECK_CLOSE(memory.emotions.fear, 0.0f, 0.001f);
    BOOST_CHECK_CLOSE(memory.emotions.curiosity, 0.0f, 0.001f);
    BOOST_CHECK_CLOSE(memory.emotions.suspicion, 0.0f, 0.001f);
    size_t playerInteractions = 0;
    for (const MemoryEntry& entry : memory.memories) {
        if (entry.isValid() && entry.type == MemoryType::Interaction &&
            entry.subject == restored) {
            ++playerInteractions;
        }
    }
    BOOST_CHECK_EQUAL(playerInteractions, 0u);
}

BOOST_AUTO_TEST_CASE(TestGiftSurvivesSaveAndLoad) {
    startNewGame();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const EntityHandle player = livePlayerHandle();
    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIndex = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIndex, SIZE_MAX);
    const ActorIdentity* merchantIdentity = edm.getActorIdentity(merchantIndex);
    BOOST_REQUIRE(merchantIdentity != nullptr);
    const uint32_t savedMerchantId = merchantIdentity->id;

    const auto potion = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potion.isValid());
    const uint32_t playerInventory = edm.getCharacterData(player).inventoryIndex;
    BOOST_REQUIRE(edm.hasInInventory(playerInventory, potion, 1));
    const uint32_t merchantInventory = edm.getNPCInventoryIndex(merchant);
    BOOST_REQUIRE_NE(merchantInventory, INVALID_INVENTORY_INDEX);
    BOOST_REQUIRE(edm.addToInventory(merchantInventory, potion, 1));
    BOOST_REQUIRE(edm.removeFromInventory(playerInventory, potion, 1));

    const float giftValue = SocialController::GIFT_RELATIONSHIP_BASE +
        50.0f * SocialController::GIFT_VALUE_SCALE;
    BOOST_CHECK_CLOSE(giftValue, 0.10f, 0.001f);
    ai.applySocialInteraction(merchant, player, AIManager::SocialInteractionType::Gift,
        giftValue);
    ai.recordPlayerIncident(AIManager::PlayerIncident::Gift, player, merchant);

    BOOST_REQUIRE(edm.hasMemoryData(merchantIndex));
    const NPCMemoryData& savedMemory = edm.getMemoryData(merchantIndex);
    const EmotionalState savedEmotions = savedMemory.emotions;
    const PersonalityTraits savedPersonality = savedMemory.personality;
    float savedInteractionValue = 0.0f;
    bool foundGift = false;
    for (const MemoryEntry& entry : savedMemory.memories) {
        if (entry.isValid() && entry.type == MemoryType::Interaction &&
            entry.subject == player) {
            savedInteractionValue = entry.value;
            foundGift = true;
            break;
        }
    }
    BOOST_REQUIRE(foundGift);
    BOOST_CHECK_CLOSE(savedInteractionValue, 0.10f, 0.001f);
    const float savedRelationship = Behaviors::getRelationshipLevel(merchant, player);
    const uint8_t merchantFaction = edm.getCharacterData(merchant).faction;
    const int8_t savedStanding = ai.getPlayerStanding(player, merchantFaction);
    BOOST_CHECK_EQUAL(savedStanding, AIManager::PLAYER_STANDING_GIFT_DELTA);

    m_stateManager.pushState(GameStateId::PAUSE);
    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    mp_playState->requestSavedLoad();
    m_stateManager.changeStateClearingStack(GameStateId::GAME_PLAY);
    pumpUntilPlayReady();

    const EntityHandle livePlayer = livePlayerHandle();
    BOOST_CHECK(livePlayer != player);
    const EntityHandle restoredMerchant = findTrackedActorById(savedMerchantId);
    BOOST_REQUIRE(restoredMerchant.isValid());
    const size_t restoredIndex = edm.getIndex(restoredMerchant);
    BOOST_REQUIRE_NE(restoredIndex, SIZE_MAX);
    BOOST_REQUIRE(edm.hasMemoryData(restoredIndex));
    const NPCMemoryData& restoredMemory = edm.getMemoryData(restoredIndex);
    bool foundRestoredGift = false;
    for (const MemoryEntry& entry : restoredMemory.memories) {
        if (entry.isValid() && entry.type == MemoryType::Interaction &&
            entry.subject == livePlayer) {
            BOOST_CHECK_CLOSE(entry.value, 0.10f, 0.001f);
            foundRestoredGift = true;
            break;
        }
    }
    BOOST_CHECK(foundRestoredGift);
    BOOST_CHECK_SMALL(restoredMemory.emotions.aggression - savedEmotions.aggression, 0.02f);
    BOOST_CHECK_SMALL(restoredMemory.emotions.fear - savedEmotions.fear, 0.02f);
    BOOST_CHECK_SMALL(restoredMemory.emotions.curiosity - savedEmotions.curiosity, 0.02f);
    BOOST_CHECK_SMALL(restoredMemory.emotions.suspicion - savedEmotions.suspicion, 0.02f);
    BOOST_CHECK_CLOSE(restoredMemory.personality.bravery, savedPersonality.bravery, 0.001f);
    BOOST_CHECK_CLOSE(restoredMemory.personality.aggression, savedPersonality.aggression,
        0.001f);
    BOOST_CHECK_CLOSE(restoredMemory.personality.composure, savedPersonality.composure,
        0.001f);
    BOOST_CHECK_CLOSE(restoredMemory.personality.loyalty, savedPersonality.loyalty, 0.001f);
    BOOST_CHECK_SMALL(
        Behaviors::getRelationshipLevel(restoredMerchant, livePlayer) - savedRelationship,
        0.02f);
    BOOST_CHECK_EQUAL(ai.getPlayerStanding(livePlayer, merchantFaction), savedStanding);
}

BOOST_AUTO_TEST_CASE(TestTheftAndFearSurviveSaveAndLoad) {
    startNewGame();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const EntityHandle player = livePlayerHandle();
    const EntityHandle merchant = findTrackedMerchant();
    BOOST_REQUIRE(merchant.isValid());
    const size_t merchantIndex = edm.getIndex(merchant);
    BOOST_REQUIRE_NE(merchantIndex, SIZE_MAX);
    const ActorIdentity* merchantIdentity = edm.getActorIdentity(merchantIndex);
    BOOST_REQUIRE(merchantIdentity != nullptr);
    const uint32_t savedMerchantId = merchantIdentity->id;

    ai.applySocialInteraction(merchant, player, AIManager::SocialInteractionType::Theft,
        SocialController::THEFT_RELATIONSHIP_LOSS);
    BOOST_REQUIRE(edm.hasMemoryData(merchantIndex));
    edm.getMemoryData(merchantIndex).emotions.fear = 0.45f;
    const float savedRelationship = Behaviors::getRelationshipLevel(merchant, player);

    m_stateManager.pushState(GameStateId::PAUSE);
    BOOST_REQUIRE(mp_playState->saveCurrentSlot());
    mp_playState->requestSavedLoad();
    m_stateManager.changeStateClearingStack(GameStateId::GAME_PLAY);
    pumpUntilPlayReady();

    const EntityHandle livePlayer = livePlayerHandle();
    const EntityHandle restoredMerchant = findTrackedActorById(savedMerchantId);
    BOOST_REQUIRE(restoredMerchant.isValid());
    const size_t restoredIndex = edm.getIndex(restoredMerchant);
    BOOST_REQUIRE_NE(restoredIndex, SIZE_MAX);
    BOOST_REQUIRE(edm.hasMemoryData(restoredIndex));
    const NPCMemoryData& restoredMemory = edm.getMemoryData(restoredIndex);
    bool foundTheft = false;
    for (const MemoryEntry& entry : restoredMemory.memories) {
        if (entry.isValid() && entry.type == MemoryType::Interaction &&
            entry.subject == livePlayer) {
            BOOST_CHECK_CLOSE(entry.value, -0.3f, 0.001f);
            foundTheft = true;
            break;
        }
    }
    BOOST_CHECK(foundTheft);
    BOOST_CHECK_SMALL(restoredMemory.emotions.fear - 0.45f, 0.02f);
    BOOST_CHECK_SMALL(
        Behaviors::getRelationshipLevel(restoredMerchant, livePlayer) - savedRelationship,
        0.02f);
}

BOOST_AUTO_TEST_SUITE_END()
