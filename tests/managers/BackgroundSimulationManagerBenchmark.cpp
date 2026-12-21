/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

/**
 * BackgroundSimulationManager Benchmark
 *
 * Times the live coarse step across mixed middle-band, far tracked, and far
 * anonymous populations. Production frame dt and one forced coarse step are
 * reported separately. Threading and adaptive cases read SystemType::BackgroundSim.
 */

#define BOOST_TEST_MODULE BackgroundSimulationManagerBenchmark
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "ai/BehaviorExecutors.hpp"
#include "core/Logger.hpp"
#include "core/ThreadSystem.hpp"
#include "core/WorkerBudget.hpp"
#include "entities/EntityHandle.hpp"
#include "managers/AIManager.hpp"
#include "managers/BackgroundSimulationManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "utils/Vector2D.hpp"
#include "world/NpcSpawn.hpp"

namespace {

constexpr float FRAME_DT = 1.0f / 60.0f;
constexpr float COARSE_DT = 0.1f;
constexpr float MIDDLE_DISTANCE = 1925.0f;
constexpr float FAR_DISTANCE = 2800.0f;
constexpr float TWO_PI = 6.28318530717958647692f;
constexpr float POSITION_EPSILON = 0.001f;
const Vector2D kReference = Vector2D(3200.0f, 3200.0f);

struct TrackedPlacement {
    size_t index{0};
    bool villager{false};
    Vector2D spawn{};
};

struct AnonymousPlacement {
    size_t index{0};
};

struct PlacedPopulation {
    size_t total{0};
    size_t middle{0};
    size_t farTracked{0};
    size_t farAnonymous{0};
    std::vector<TrackedPlacement> middleNpcs;
    std::vector<TrackedPlacement> farTrackedNpcs;
    std::vector<AnonymousPlacement> farAnonymousNpcs;
};

Vector2D ringPosition(float distance, size_t i, size_t count, float angleOffset) {
    const float angle = TWO_PI * static_cast<float>(i) / static_cast<float>(count) + angleOffset;
    return kReference + Vector2D(std::cos(angle) * distance, std::sin(angle) * distance);
}

bool approxEqual(float a, float b, float epsilon) {
    return std::abs(a - b) < epsilon;
}

// Test fixture for BackgroundSimulationManager benchmarks
class BGSimBenchmarkFixture {
public:
    static bool& initializedFlag() { return s_initialized; }

    BGSimBenchmarkFixture() {
        // Initialize systems once per fixture
        if (!s_initialized) {
            VOIDLIGHT_ENABLE_BENCHMARK_MODE();
            BOOST_REQUIRE(VoidLight::ThreadSystem::Instance().init());
            BOOST_REQUIRE(EntityDataManager::Instance().init());
            BOOST_REQUIRE(PathfinderManager::Instance().init());
            PathfinderManager::Instance().rebuildGrid();
            BOOST_REQUIRE(CollisionManager::Instance().init());
            BOOST_REQUIRE(AIManager::Instance().init());
            BOOST_REQUIRE(BackgroundSimulationManager::Instance().init());

            s_initialized = true;
        }
    }

    ~BGSimBenchmarkFixture() = default;

    // Prepare fresh state for each test
    void prepareForTest() {
        BackgroundSimulationManager::Instance().prepareForStateTransition();
        AIManager::Instance().prepareForStateTransition();
        EntityDataManager::Instance().prepareForStateTransition();
        CollisionManager::Instance().prepareForStateTransition();
        VoidLight::WorkerBudgetManager::Instance().prepareForStateTransition();
        BackgroundSimulationManager::Instance().setUpdateRate(10.0f);
        m_placed = PlacedPopulation{};
    }

    void placeMixed(size_t total) {
        m_placed = PlacedPopulation{};
        m_placed.total = total;
        m_placed.middle = total / 2;
        m_placed.farTracked = total / 4;
        m_placed.farAnonymous = total - m_placed.middle - m_placed.farTracked;

        placeTrackedRing(m_placed.middleNpcs, m_placed.middle, MIDDLE_DISTANCE, 0.0f);
        placeTrackedRing(m_placed.farTrackedNpcs, m_placed.farTracked, FAR_DISTANCE, 0.0f);
        placeAnonymousRing(m_placed.farAnonymousNpcs, m_placed.farAnonymous, FAR_DISTANCE,
            m_placed.farAnonymous == 0
                ? 0.0f
                : (3.14159265358979323846f / static_cast<float>(m_placed.farAnonymous)));
        classifyAndRequire();
    }

    void placeMiddleOnly(size_t total) {
        m_placed = PlacedPopulation{};
        m_placed.total = total;
        m_placed.middle = total;
        placeTrackedRing(m_placed.middleNpcs, m_placed.middle, MIDDLE_DISTANCE, 0.0f);
        classifyAndRequire();
    }

    const PlacedPopulation& placed() const { return m_placed; }

    // Run benchmark iterations
    struct BenchmarkResult {
        double avgTimeMs{0.0};
        double minTimeMs{0.0};
        double maxTimeMs{0.0};
        size_t entitiesProcessed{0};
        bool wasThreaded{false};
        size_t batchCount{0};
    };

    BenchmarkResult runBenchmark(int iterations, float deltaTime) {
        auto& bgsim = BackgroundSimulationManager::Instance();
        BenchmarkResult result;
        std::vector<double> times;
        times.reserve(static_cast<size_t>(iterations));

        for (int i = 0; i < iterations; ++i) {
            auto start = std::chrono::high_resolution_clock::now();
            bgsim.update(kReference, deltaTime);
            auto end = std::chrono::high_resolution_clock::now();

            double ms = std::chrono::duration<double, std::milli>(end - start).count();
            times.push_back(ms);
        }

        // Calculate statistics
        double total = 0.0;
        result.minTimeMs = times[0];
        result.maxTimeMs = times[0];

        for (double t : times) {
            total += t;
            result.minTimeMs = std::min(result.minTimeMs, t);
            result.maxTimeMs = std::max(result.maxTimeMs, t);
        }

        result.avgTimeMs = total / static_cast<double>(iterations);

        const auto& perf = bgsim.getPerfStats();
        result.entitiesProcessed = perf.lastEntitiesProcessed;
        result.wasThreaded = perf.lastWasThreaded;
        result.batchCount = perf.lastBatchCount;

        return result;
    }

protected:
    void placeTrackedRing(std::vector<TrackedPlacement>& out, size_t count, float distance,
        float angleOffset) {
        auto& edm = EntityDataManager::Instance();
        out.clear();
        out.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const bool villager = (i % 2) == 1;
            const Vector2D pos = ringPosition(distance, i, count, angleOffset);
            const EntityHandle handle = VoidLight::spawnNpc(
                pos, "Human", villager ? "Villager" : "Guard");
            BOOST_REQUIRE(handle.isValid());
            const size_t index = edm.getIndex(handle);
            BOOST_REQUIRE(index != SIZE_MAX);
            out.push_back(TrackedPlacement{index, villager, pos});
        }
    }

    void placeAnonymousRing(std::vector<AnonymousPlacement>& out, size_t count, float distance,
        float angleOffset) {
        auto& edm = EntityDataManager::Instance();
        out.clear();
        out.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const Vector2D pos = ringPosition(distance, i, count, angleOffset);
            const EntityHandle handle = edm.createAnimal(pos, "Wolf", "Adult");
            BOOST_REQUIRE(handle.isValid());
            const size_t index = edm.getIndex(handle);
            BOOST_REQUIRE(index != SIZE_MAX);
            out.push_back(AnonymousPlacement{index});
        }
    }

    void classifyAndRequire() {
        auto& bgsim = BackgroundSimulationManager::Instance();
        auto& edm = EntityDataManager::Instance();
        bgsim.setReferencePoint(kReference);
        bgsim.invalidateTiers();
        bgsim.update(kReference, 0.0f);

        BOOST_REQUIRE_EQUAL(m_placed.middle, edm.getBackgroundIndices().size());
        BOOST_REQUIRE_EQUAL(m_placed.farTracked + m_placed.farAnonymous,
            edm.getHibernatedIndices().size());

        for (const TrackedPlacement& npc : m_placed.middleNpcs) {
            BOOST_REQUIRE(edm.isTrackedActor(npc.index));
            BOOST_REQUIRE_EQUAL(static_cast<int>(edm.getHotDataByIndex(npc.index).tier),
                static_cast<int>(SimulationTier::Background));
            if (npc.villager) {
                BOOST_REQUIRE(edm.hasNpcNeed(npc.index));
            } else {
                BOOST_REQUIRE(!edm.hasNpcNeed(npc.index));
            }
        }
        for (const TrackedPlacement& npc : m_placed.farTrackedNpcs) {
            BOOST_REQUIRE(edm.isTrackedActor(npc.index));
            BOOST_REQUIRE_EQUAL(static_cast<int>(edm.getHotDataByIndex(npc.index).tier),
                static_cast<int>(SimulationTier::Hibernated));
            if (npc.villager) {
                BOOST_REQUIRE(edm.hasNpcNeed(npc.index));
            } else {
                BOOST_REQUIRE(!edm.hasNpcNeed(npc.index));
            }
        }
        for (const AnonymousPlacement& creature : m_placed.farAnonymousNpcs) {
            BOOST_REQUIRE(!edm.hasActorIdentity(creature.index));
            BOOST_REQUIRE_EQUAL(static_cast<int>(edm.getHotDataByIndex(creature.index).tier),
                static_cast<int>(SimulationTier::Hibernated));
            BOOST_REQUIRE(edm.hasNpcNeed(creature.index));
        }
    }

    PlacedPopulation m_placed;
    static bool s_initialized;
};

bool BGSimBenchmarkFixture::s_initialized = false;

struct BGSimBenchmarkModuleCleanup {
    ~BGSimBenchmarkModuleCleanup() {
        if (!BGSimBenchmarkFixture::initializedFlag()) {
            return;
        }

        BackgroundSimulationManager::Instance().clean();
        AIManager::Instance().clean();
        CollisionManager::Instance().clean();
        PathfinderManager::Instance().clean();
        EntityDataManager::Instance().clean();
        VoidLight::ThreadSystem::Instance().clean();

        BGSimBenchmarkFixture::initializedFlag() = false;
    }
};

BOOST_GLOBAL_FIXTURE(BGSimBenchmarkModuleCleanup);

void printMixedCounts(const PlacedPopulation& placed, size_t lastProcessed) {
    std::cout << "  middle=" << placed.middle
              << " farTracked=" << placed.farTracked
              << " farAnonymous=" << placed.farAnonymous
              << " lastProcessed=" << lastProcessed << std::endl;
}

void printScalingHeader() {
    std::cout << std::setw(10) << "Total"
              << std::setw(10) << "Middle"
              << std::setw(12) << "FarTracked"
              << std::setw(14) << "FarAnonymous"
              << std::setw(12) << "Avg (ms)"
              << std::setw(12) << "Min (ms)"
              << std::setw(12) << "Max (ms)"
              << std::setw(15) << "LastProcessed"
              << std::setw(10) << "Threaded"
              << std::setw(10) << "Batches" << std::endl;
    std::cout << std::string(117, '-') << std::endl;
}

void printScalingRow(const PlacedPopulation& placed, const BGSimBenchmarkFixture::BenchmarkResult& result) {
    std::cout << std::setw(10) << placed.total
              << std::setw(10) << placed.middle
              << std::setw(12) << placed.farTracked
              << std::setw(14) << placed.farAnonymous
              << std::setw(12) << std::fixed << std::setprecision(3) << result.avgTimeMs
              << std::setw(12) << std::fixed << std::setprecision(3) << result.minTimeMs
              << std::setw(12) << std::fixed << std::setprecision(3) << result.maxTimeMs
              << std::setw(15) << result.entitiesProcessed
              << std::setw(10) << (result.wasThreaded ? "yes" : "no")
              << std::setw(10) << result.batchCount << std::endl;
}

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(BackgroundSimulationTests, BGSimBenchmarkFixture)

// Forced coarse-step scaling with mixed middle / far tracked / far anonymous populations
BOOST_AUTO_TEST_CASE(BackgroundEntityScaling) {
    std::cout << "\n===== BACKGROUND SIMULATION SCALING TEST =====" << std::endl;
    std::cout << "Rows are one forced coarse step (dt=0.1), not a frame.\n"
              << std::endl;

    const std::vector<size_t> entityCounts = {100, 256, 500, 1000, 2500, 5000, 7500, 10000};
    const int WARMUP_ITERATIONS = 10;
    const int BENCHMARK_ITERATIONS = 20;

    printScalingHeader();

    for (size_t targetCount : entityCounts) {
        prepareForTest();
        placeMixed(targetCount);

        for (int i = 0; i < WARMUP_ITERATIONS; ++i) {
            BackgroundSimulationManager::Instance().update(kReference, COARSE_DT);
        }

        auto result = runBenchmark(BENCHMARK_ITERATIONS, COARSE_DT);
        printScalingRow(placed(), result);
        printMixedCounts(placed(), result.entitiesProcessed);
        BOOST_CHECK_LE(result.maxTimeMs, 20.0);
    }

    std::cout << "=========================================\n"
              << std::endl;
}

// Production frame dt scaling with the same mixed populations
BOOST_AUTO_TEST_CASE(BackgroundFrameScaling) {
    std::cout << "\n===== BACKGROUND SIMULATION FRAME SCALING =====" << std::endl;
    std::cout << "Rows time production frame dt (1/60). A frame visits about one sixth of the middle list.\n"
              << std::endl;

    const std::vector<size_t> entityCounts = {100, 256, 500, 1000, 2500, 5000, 7500, 10000};
    const int BENCHMARK_FRAMES = 60;

    printScalingHeader();

    for (size_t targetCount : entityCounts) {
        prepareForTest();
        placeMixed(targetCount);

        float warmupElapsed = 0.0f;
        while (warmupElapsed < COARSE_DT) {
            BackgroundSimulationManager::Instance().update(kReference, FRAME_DT);
            warmupElapsed += FRAME_DT;
        }

        auto result = runBenchmark(BENCHMARK_FRAMES, FRAME_DT);
        printScalingRow(placed(), result);
        printMixedCounts(placed(), result.entitiesProcessed);
        BOOST_CHECK_LE(result.avgTimeMs, 10.0);
        BOOST_CHECK_LE(result.maxTimeMs, 20.0);
    }

    std::cout << "=========================================\n"
              << std::endl;
}

BOOST_AUTO_TEST_CASE(BackgroundMiddleBandProcessed) {
    std::cout << "\n===== BACKGROUND MIDDLE BAND PROCESSED =====" << std::endl;
    std::cout << "Middle-only placement. One forced coarse step after warmup.\n"
              << std::endl;

    const std::vector<size_t> entityCounts = {1000, 5000};
    auto& edm = EntityDataManager::Instance();
    auto& bgsim = BackgroundSimulationManager::Instance();

    for (size_t targetCount : entityCounts) {
        prepareForTest();
        placeMiddleOnly(targetCount);

        const TrackedPlacement* villager = nullptr;
        for (const TrackedPlacement& npc : placed().middleNpcs) {
            if (npc.villager) {
                villager = &npc;
                break;
            }
        }
        BOOST_REQUIRE(villager != nullptr);

        for (int i = 0; i < 10; ++i) {
            bgsim.update(kReference, COARSE_DT);
        }

        const float pressureBefore = edm.getNpcNeedPressure(villager->index);
        bgsim.update(kReference, COARSE_DT);

        const size_t processed = bgsim.getPerfStats().lastEntitiesProcessed;
        BOOST_CHECK_EQUAL(processed, placed().middle);

        const float expectedPressure = std::min(
            1.0f, pressureBefore + Behaviors::NEED_PRESSURE_PER_SECOND * COARSE_DT);
        BOOST_CHECK(approxEqual(edm.getNpcNeedPressure(villager->index), expectedPressure, 1.0e-5f));

        std::cout << "Middle " << placed().middle
                  << " processed=" << processed
                  << " villagerPressure " << pressureBefore << " -> "
                  << edm.getNpcNeedPressure(villager->index) << std::endl;
    }

    std::cout << "=========================================\n"
              << std::endl;
}

BOOST_AUTO_TEST_CASE(BackgroundMiddleCadence) {
    std::cout << "\n===== BACKGROUND MIDDLE CADENCE =====" << std::endl;
    std::cout << "Middle-only T=1000. Six production frames (0.1 s).\n"
              << std::endl;

    prepareForTest();
    placeMiddleOnly(1000);

    auto& edm = EntityDataManager::Instance();
    auto& bgsim = BackgroundSimulationManager::Instance();

    std::vector<float> pressureBefore;
    pressureBefore.reserve(placed().middleNpcs.size());
    std::vector<Vector2D> positionAfterOffset;
    positionAfterOffset.reserve(placed().middleNpcs.size());
    std::vector<Vector2D> homeOrPost;
    homeOrPost.reserve(placed().middleNpcs.size());

    for (const TrackedPlacement& npc : placed().middleNpcs) {
        auto& transform = edm.getTransformByIndex(npc.index);
        transform.position += Vector2D(40.0f, 0.0f);
        positionAfterOffset.push_back(transform.position);

        Vector2D anchor = npc.spawn;
        if (npc.villager) {
            const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(npc.index));
            BOOST_REQUIRE(need != nullptr);
            anchor = need->home;
            pressureBefore.push_back(edm.getNpcNeedPressure(npc.index));
        } else {
            const BehaviorConfigRef ref = edm.getBehaviorConfigRef(npc.index);
            BOOST_REQUIRE(ref.type == BehaviorType::Guard);
            anchor = edm.getGuardState(ref.index).assignedPosition;
            pressureBefore.push_back(0.0f);
        }
        homeOrPost.push_back(anchor);
    }

    bgsim.update(kReference, FRAME_DT);
    BOOST_CHECK_LT(bgsim.getPerfStats().lastEntitiesProcessed, placed().middle);
    BOOST_CHECK_GT(placed().middle, 6u);

    // Six production frames is 0.1 s. Summing FRAME_DT can land just under 0.1
    // and take a seventh frame, which starts the next middle wave.
    for (int frame = 1; frame < 6; ++frame) {
        bgsim.update(kReference, FRAME_DT);
    }

    for (size_t i = 0; i < placed().middleNpcs.size(); ++i) {
        const TrackedPlacement& npc = placed().middleNpcs[i];
        const Vector2D position = edm.getTransformByIndex(npc.index).position;
        const Vector2D moved = position - positionAfterOffset[i];
        const Vector2D towardHome = homeOrPost[i] - positionAfterOffset[i];
        BOOST_CHECK_GT(moved.length(), POSITION_EPSILON);
        BOOST_CHECK_GT(moved.dot(towardHome), 0.0f);
        if (npc.villager) {
            const float expectedPressure = std::min(
                1.0f, pressureBefore[i] + Behaviors::NEED_PRESSURE_PER_SECOND * COARSE_DT);
            BOOST_CHECK(approxEqual(edm.getNpcNeedPressure(npc.index), expectedPressure, 1.0e-5f));
        }
    }

    printMixedCounts(placed(), bgsim.getPerfStats().lastEntitiesProcessed);
    std::cout << "Every middle creature took one 0.1 s step; a production frame visits a slice.\n";
    std::cout << "=========================================\n"
              << std::endl;
}

BOOST_AUTO_TEST_CASE(BackgroundFarCadence) {
    std::cout << "\n===== BACKGROUND FAR CADENCE =====" << std::endl;
    std::cout << "Mixed T=1000. Production frame dt until summed dt >= 1.0 s.\n"
              << std::endl;

    prepareForTest();
    placeMixed(1000);

    auto& edm = EntityDataManager::Instance();
    auto& bgsim = BackgroundSimulationManager::Instance();

    std::vector<float> pressureAfterClassify;
    pressureAfterClassify.reserve(placed().farTrackedNpcs.size());
    for (const TrackedPlacement& npc : placed().farTrackedNpcs) {
        if (npc.villager) {
            pressureAfterClassify.push_back(edm.getNpcNeedPressure(npc.index));
        } else {
            pressureAfterClassify.push_back(0.0f);
        }
    }

    std::vector<Vector2D> positionAfterOffset;
    positionAfterOffset.reserve(placed().farTrackedNpcs.size());
    std::vector<Vector2D> homeOrPost;
    homeOrPost.reserve(placed().farTrackedNpcs.size());

    for (const TrackedPlacement& npc : placed().farTrackedNpcs) {
        auto& transform = edm.getTransformByIndex(npc.index);
        transform.position += Vector2D(40.0f, 0.0f);

        Vector2D anchor = npc.spawn;
        if (npc.villager) {
            const NpcNeedData* need = edm.npcNeedSidecar().get(static_cast<uint32_t>(npc.index));
            BOOST_REQUIRE(need != nullptr);
            BOOST_REQUIRE(approxEqual(need->home.getX(), npc.spawn.getX(), POSITION_EPSILON));
            BOOST_REQUIRE(approxEqual(need->home.getY(), npc.spawn.getY(), POSITION_EPSILON));
            anchor = need->home;
        } else {
            const BehaviorConfigRef ref = edm.getBehaviorConfigRef(npc.index);
            BOOST_REQUIRE(ref.type == BehaviorType::Guard);
            const Vector2D post = edm.getGuardState(ref.index).assignedPosition;
            BOOST_REQUIRE(approxEqual(post.getX(), npc.spawn.getX(), POSITION_EPSILON));
            BOOST_REQUIRE(approxEqual(post.getY(), npc.spawn.getY(), POSITION_EPSILON));
            anchor = post;
        }
        homeOrPost.push_back(anchor);
        positionAfterOffset.push_back(transform.position);
    }

    std::vector<Vector2D> anonymousAfterVelocity;
    anonymousAfterVelocity.reserve(placed().farAnonymousNpcs.size());
    for (const AnonymousPlacement& creature : placed().farAnonymousNpcs) {
        auto& transform = edm.getTransformByIndex(creature.index);
        transform.velocity = Vector2D(40.0f, 0.0f);
        anonymousAfterVelocity.push_back(transform.position);
    }

    // 60 production frames is one second. Summing FRAME_DT in float can land
    // just under 1.0 and take a 61st frame, which revisits the far cursor.
    double elapsed = 0.0;
    while (elapsed < 1.0) {
        bgsim.update(kReference, FRAME_DT);
        elapsed += 1.0 / 60.0;
    }

    for (size_t i = 0; i < placed().farTrackedNpcs.size(); ++i) {
        const TrackedPlacement& npc = placed().farTrackedNpcs[i];
        const Vector2D position = edm.getTransformByIndex(npc.index).position;
        const Vector2D moved = position - positionAfterOffset[i];
        const Vector2D towardHome = homeOrPost[i] - positionAfterOffset[i];
        // Far visits use dt=1.0. Guard speed 80 and Villager speed 100 overshoot
        // the 40 px offset, so advance is a move toward post/home, not a shorter
        // remaining distance.
        BOOST_CHECK_GT(moved.length(), POSITION_EPSILON);
        BOOST_CHECK_GT(moved.dot(towardHome), 0.0f);
        if (npc.villager) {
            BOOST_CHECK_GT(edm.getNpcNeedPressure(npc.index), pressureAfterClassify[i]);
        }
    }

    for (size_t i = 0; i < placed().farAnonymousNpcs.size(); ++i) {
        const Vector2D position = edm.getTransformByIndex(placed().farAnonymousNpcs[i].index).position;
        BOOST_CHECK(approxEqual(position.getX(), anonymousAfterVelocity[i].getX(), POSITION_EPSILON));
        BOOST_CHECK(approxEqual(position.getY(), anonymousAfterVelocity[i].getY(), POSITION_EPSILON));
    }

    printMixedCounts(placed(), bgsim.getPerfStats().lastEntitiesProcessed);
    std::cout << "Far tracked advanced toward post/home; anonymous far positions unchanged.\n";
    std::cout << "=========================================\n"
              << std::endl;
}

// Test threading threshold detection
BOOST_AUTO_TEST_CASE(ThreadingThresholdDetection) {
    std::cout << "\n===== BACKGROUND SIM THREADING THRESHOLD DETECTION =====" << std::endl;
    std::cout << "Middle-only placement. Forced coarse step. WorkerBudget SystemType::BackgroundSim.\n"
              << std::endl;

    std::vector<size_t> testCounts = {100, 250, 500, 750, 1000, 2000, 5000};
    const int ITERATIONS = 15;

    size_t optimalThreshold = 0;
    size_t marginalThreshold = 0;

    auto& budgetMgr = VoidLight::WorkerBudgetManager::Instance();

    std::cout << std::setw(12) << "Entities"
              << std::setw(15) << "Avg (ms)"
              << std::setw(12) << "Threaded"
              << std::setw(15) << "Throughput"
              << std::setw(12) << "Verdict" << std::endl;
    std::cout << std::string(66, '-') << std::endl;

    for (size_t targetCount : testCounts) {
        prepareForTest();
        placeMiddleOnly(targetCount);

        size_t actualCount = placed().middle;

        for (int i = 0; i < 5; ++i) {
            BackgroundSimulationManager::Instance().update(kReference, COARSE_DT);
        }

        auto result = runBenchmark(ITERATIONS, COARSE_DT);

        double throughput = (result.avgTimeMs > 0)
            ? static_cast<double>(actualCount) / result.avgTimeMs
            : 0.0;

        std::string verdict;
        if (result.wasThreaded && throughput > 1000.0) {
            verdict = "THREAD";
            if (optimalThreshold == 0) optimalThreshold = actualCount;
        } else if (result.wasThreaded) {
            verdict = "marginal";
            if (marginalThreshold == 0) marginalThreshold = actualCount;
        } else {
            verdict = "single";
        }

        std::cout << std::setw(12) << actualCount
                  << std::setw(15) << std::fixed << std::setprecision(3) << result.avgTimeMs
                  << std::setw(12) << (result.wasThreaded ? "yes" : "no")
                  << std::setw(15) << std::fixed << std::setprecision(1) << throughput
                  << std::setw(12) << verdict << std::endl;

        BOOST_CHECK_EQUAL(result.entitiesProcessed, actualCount);
    }

    std::cout << "\n=== THREADING RECOMMENDATION ===" << std::endl;
    double multiTP = budgetMgr.getExpectedThroughput(VoidLight::SystemType::BackgroundSim, true);
    float batchMult = budgetMgr.getBatchMultiplier(VoidLight::SystemType::BackgroundSim);
    std::cout << "Multi throughput:  " << std::fixed << std::setprecision(2) << multiTP << " items/ms" << std::endl;
    std::cout << "Batch multiplier:  " << std::fixed << std::setprecision(2) << batchMult << std::endl;

    if (optimalThreshold > 0) {
        std::cout << "Optimal crossover detected: " << optimalThreshold << " entities" << std::endl;
    } else if (marginalThreshold > 0) {
        std::cout << "Marginal benefit at: " << marginalThreshold << " entities" << std::endl;
    } else {
        std::cout << "Single-threaded is efficient at all tested counts" << std::endl;
    }

    std::cout << "================================\n"
              << std::endl;
}

// WorkerBudget Adaptive Tuning test - verifies both batch sizing and threading
// threshold adapt correctly over time
BOOST_AUTO_TEST_CASE(WorkerBudgetAdaptiveTuning) {
    std::cout << "\n===== WORKERBUDGET ADAPTIVE TUNING TEST =====" << std::endl;
    std::cout << "Middle-only 5000. Forced coarse step. WorkerBudget SystemType::BackgroundSim.\n"
              << std::endl;

    auto& budgetMgr = VoidLight::WorkerBudgetManager::Instance();
    auto& bgsim = BackgroundSimulationManager::Instance();

    // Fresh state
    prepareForTest();

    // Create enough entities for threading to be considered
    placeMiddleOnly(5000);

    // Part 1: Batch Sizing Hill-Climb Convergence
    std::cout << "--- Part 1: Batch Sizing Hill-Climb ---" << std::endl;
    size_t initialBatch = budgetMgr.getBatchStrategy(VoidLight::SystemType::BackgroundSim, 5000, 4).first;
    std::cout << "Initial batch count for 5000 entities: " << initialBatch << std::endl;

    // Run updates to let hill-climb converge
    const int CONVERGENCE_STEPS = 200;
    std::vector<size_t> batchHistory;

    for (int step = 0; step < CONVERGENCE_STEPS; ++step) {
        bgsim.update(kReference, COARSE_DT);

        // Sample every 20 coarse steps
        if (step % 20 == 0) {
            size_t currentBatch = budgetMgr.getBatchStrategy(VoidLight::SystemType::BackgroundSim, 5000, 4).first;
            batchHistory.push_back(currentBatch);
        }
    }

    size_t finalBatch = budgetMgr.getBatchStrategy(VoidLight::SystemType::BackgroundSim, 5000, 4).first;
    std::cout << "Final batch count after " << CONVERGENCE_STEPS << " coarse steps: " << finalBatch << std::endl;

    // Check convergence: batch count should stabilize (low variance in last few samples)
    bool batchConverged = false;
    if (batchHistory.size() >= 4) {
        size_t lastVariance = 0;
        size_t baseVal = batchHistory[batchHistory.size() - 4];
        for (size_t i = batchHistory.size() - 3; i < batchHistory.size(); ++i) {
            size_t diff = (batchHistory[i] > baseVal) ? batchHistory[i] - baseVal : baseVal - batchHistory[i];
            lastVariance = std::max(lastVariance, diff);
        }
        batchConverged = (lastVariance <= 2); // Within 2 batches of stable
        std::cout << "Batch variance in last 4 samples: " << lastVariance << std::endl;
    }

    std::cout << "Batch sizing status: " << (batchConverged ? "CONVERGED" : "ADAPTING") << std::endl;

    // Part 2: Throughput Tracking (replaces threshold adaptation)
    std::cout << "\n--- Part 2: Throughput Tracking ---" << std::endl;
    double initialMultiTP = budgetMgr.getExpectedThroughput(VoidLight::SystemType::BackgroundSim, true);
    std::cout << "Initial multi throughput:  " << std::fixed << std::setprecision(2) << initialMultiTP << " items/ms" << std::endl;

    // Run additional coarse steps to allow throughput tracking
    const int TRACKING_STEPS = 600;

    for (int step = 0; step < TRACKING_STEPS; ++step) {
        bgsim.update(kReference, COARSE_DT);

        // Sample throughput every 100 coarse steps
        if (step % 100 == 0) {
            double multiTP = budgetMgr.getExpectedThroughput(VoidLight::SystemType::BackgroundSim, true);
            float batchMultNow = budgetMgr.getBatchMultiplier(VoidLight::SystemType::BackgroundSim);
            std::cout << "Step " << step << ": multiTP=" << std::fixed << std::setprecision(2)
                      << multiTP << " batchMult=" << batchMultNow << std::endl;
        }
    }

    double finalMultiTP = budgetMgr.getExpectedThroughput(VoidLight::SystemType::BackgroundSim, true);
    float finalBatchMultTP = budgetMgr.getBatchMultiplier(VoidLight::SystemType::BackgroundSim);
    std::cout << "Final multi throughput:  " << std::fixed << std::setprecision(2) << finalMultiTP << " items/ms" << std::endl;
    std::cout << "Final batch multiplier:  " << std::fixed << std::setprecision(2) << finalBatchMultTP << std::endl;

    // Check if throughput has been collected
    bool throughputCollected = (finalMultiTP > 0);

    // Summary
    std::cout << "\n=== ADAPTIVE TUNING SUMMARY ===" << std::endl;
    std::cout << "Batch sizing:       " << (batchConverged ? "PASS" : "IN_PROGRESS") << std::endl;
    std::cout << "Throughput tracking: " << (throughputCollected ? "PASS" : "NO_DATA") << std::endl;
    std::cout << "Final batch count:  " << finalBatch << std::endl;
    std::cout << "================================\n"
              << std::endl;

    // Test passes if batch sizing converged OR throughput was collected
    // (both systems are working, just may be at different stages)
    BOOST_CHECK_MESSAGE(batchConverged || throughputCollected,
        "At least one adaptive system should show activity");
}

BOOST_AUTO_TEST_SUITE_END()
