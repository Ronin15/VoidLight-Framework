/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE GamePlayStateTests
#include <boost/test/unit_test.hpp>

#include "core/GameEngine.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "entities/Entity.hpp"
#include "gameStates/GamePlayState.hpp"
#include "gameStates/PauseState.hpp"
#include "managers/AIManager.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameStateManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/ParticleManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ProjectileManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/UIManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/WorldData.hpp"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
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
