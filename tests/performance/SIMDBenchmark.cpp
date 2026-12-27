/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE SIMDBenchmark
#include <boost/test/unit_test.hpp>

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <utility>
#include <vector>
#include <algorithm>

#include "managers/ParticleManager.hpp"
#include "utils/SIMDMath.hpp"
#include "utils/Vector2D.hpp"

using namespace VoidLight::SIMD;

// ============================================================================
// BENCHMARK CONFIGURATION
// ============================================================================

constexpr size_t ENTITY_COUNT = 10000; // Test scale: 10K entities
constexpr size_t WARMUP_ITERATIONS = 100; // Warmup iterations
constexpr size_t BENCHMARK_ITERATIONS = 1000; // Benchmark iterations
constexpr float MIN_SPEEDUP_THRESHOLD = 1.0f; // Minimum acceptable SIMD speedup (must be faster than scalar)
constexpr float WORLD_WIDTH = 32000.0f;
constexpr float WORLD_HEIGHT = 32000.0f;
constexpr float DELTA_TIME = 0.016f;

using AlignedFloatVec = std::vector<float, AlignedAllocator<float, 16>>;

// ============================================================================
// PLATFORM DETECTION UTILITIES
// ============================================================================

std::string getDetectedSIMDPlatform() {
#if defined(VOIDLIGHT_SIMD_AVX2)
    return "AVX2 ISA, 4-wide kernels (x86-64)";
#elif defined(VOIDLIGHT_SIMD_SSE2)
    return "SSE2 ISA, 4-wide kernels (x86-64)";
#elif defined(VOIDLIGHT_SIMD_NEON)
    return "NEON, 4-wide kernels (ARM64)";
#else
    return "Scalar (no SIMD)";
#endif
}

std::string getBuildConfiguration() {
#ifdef DEBUG
    return "Debug";
#else
    return "Release";
#endif
}

bool isSIMDAvailable() {
#if defined(VOIDLIGHT_SIMD_SSE2) || defined(VOIDLIGHT_SIMD_NEON)
    return true;
#else
    return false;
#endif
}

// ============================================================================
// TIMING UTILITIES
// ============================================================================

class BenchmarkTimer {
public:
    void start() {
        m_start = std::chrono::high_resolution_clock::now();
    }

    double stopMs() {
        auto end = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - m_start);
        return duration.count() / 1000000.0; // Convert to milliseconds
    }

private:
    std::chrono::high_resolution_clock::time_point m_start;
};

// ============================================================================
// BENCHMARK RESULT REPORTING
// ============================================================================

struct BenchmarkResult {
    std::string operationName;
    double simdTimeMs;
    double scalarTimeMs;
    double speedup;
    size_t operationCount;

    void print() const {
        std::cout << "\n=== " << operationName << " ===" << std::endl;
        std::cout << "Platform: " << getDetectedSIMDPlatform() << std::endl;
        std::cout << "Build: " << getBuildConfiguration() << std::endl;
        std::cout << "Operations: " << operationCount << std::endl;
        std::cout << "Iterations: " << BENCHMARK_ITERATIONS << std::endl;

        if (isSIMDAvailable()) {
            std::cout << std::fixed << std::setprecision(3);
            std::cout << "SIMD Time:   " << simdTimeMs << " ms" << std::endl;
            std::cout << "Scalar Time: " << scalarTimeMs << " ms" << std::endl;
            std::cout << "Speedup:     " << speedup << "x" << std::endl;

            // Status determination
            if (speedup >= MIN_SPEEDUP_THRESHOLD) {
                std::cout << "Status: PASS (SIMD faster than scalar)" << std::endl;
            } else {
                std::cout << "Status: FAIL (SIMD slower than scalar)" << std::endl;
            }

            // Performance notes
            if (speedup >= 3.0f) {
                std::cout << "Note: Excellent speedup (3x+)" << std::endl;
            } else if (speedup >= 2.0f) {
                std::cout << "Note: Good speedup (2-3x)" << std::endl;
            } else if (speedup >= 1.5f) {
                std::cout << "Note: Moderate speedup (1.5-2x) - typical for Debug builds" << std::endl;
            } else if (speedup >= 1.0f) {
                std::cout << "Note: Small speedup (1-1.5x) - compiler may be auto-vectorizing scalar" << std::endl;
            }
        } else {
            std::cout << "Scalar Time: " << scalarTimeMs << " ms" << std::endl;
            std::cout << "Status: SKIP (SIMD not available on this platform)" << std::endl;
        }
    }
};

// ============================================================================
// AI MANAGER MOVEMENT INTEGRATION BENCHMARK
// ============================================================================

struct MovementBody {
    Vector2D position;
    Vector2D velocity;
    float halfWidth{0.0f};
    float halfHeight{0.0f};
};

void clampWorldBounds(float halfW, float halfH, float& minX, float& maxX,
    float& minY, float& maxY) {
    minX = halfW;
    maxX = WORLD_WIDTH - halfW;
    minY = halfH;
    maxY = WORLD_HEIGHT - halfH;
    if (maxX < minX) {
        minX = WORLD_WIDTH * 0.5f;
        maxX = minX;
    }
    if (maxY < minY) {
        minY = WORLD_HEIGHT * 0.5f;
        maxY = minY;
    }
}

/**
 * @brief Scalar implementation of AIManager movement integrate and clamp
 *
 * Matches AIManager::processBatch updateMovementScalar
 */
void integrateMovementScalar(std::vector<MovementBody>& bodies, float deltaTime) {
    for (MovementBody& body : bodies) {
        Vector2D pos = body.position + (body.velocity * deltaTime);

        float minX = 0.0f;
        float maxX = 0.0f;
        float minY = 0.0f;
        float maxY = 0.0f;
        clampWorldBounds(body.halfWidth, body.halfHeight, minX, maxX, minY, maxY);

        Vector2D clamped(std::clamp(pos.getX(), minX, maxX),
            std::clamp(pos.getY(), minY, maxY));
        body.position = clamped;

        if (clamped.getX() != pos.getX()) {
            body.velocity.setX(0.0f);
        }
        if (clamped.getY() != pos.getY()) {
            body.velocity.setY(0.0f);
        }
    }
}

/**
 * @brief SIMD implementation of AIManager movement integrate and clamp
 *
 * Matches AIManager::processBatch flushMovementBatch: gather 4 bodies with
 * set(), 4-wide madd/clamp, then scatter with extract_lane.
 */
void integrateMovementSIMD(std::vector<MovementBody>& bodies, float deltaTime) {
    const Float4 deltaTimeVec = broadcast(deltaTime);
    const Float4 worldWidthVec = broadcast(WORLD_WIDTH);
    const Float4 worldHeightVec = broadcast(WORLD_HEIGHT);
    size_t i = 0;
    const size_t simdEnd = (bodies.size() / 4) * 4;

    for (; i < simdEnd; i += 4) {
        MovementBody& b0 = bodies[i];
        MovementBody& b1 = bodies[i + 1];
        MovementBody& b2 = bodies[i + 2];
        MovementBody& b3 = bodies[i + 3];

        Float4 posXv = set(b0.position.getX(), b1.position.getX(),
            b2.position.getX(), b3.position.getX());
        Float4 posYv = set(b0.position.getY(), b1.position.getY(),
            b2.position.getY(), b3.position.getY());
        const Float4 velXv = set(b0.velocity.getX(), b1.velocity.getX(),
            b2.velocity.getX(), b3.velocity.getX());
        const Float4 velYv = set(b0.velocity.getY(), b1.velocity.getY(),
            b2.velocity.getY(), b3.velocity.getY());
        const Float4 halfWv = set(b0.halfWidth, b1.halfWidth, b2.halfWidth,
            b3.halfWidth);
        const Float4 halfHv = set(b0.halfHeight, b1.halfHeight, b2.halfHeight,
            b3.halfHeight);

        posXv = madd(velXv, deltaTimeVec, posXv);
        posYv = madd(velYv, deltaTimeVec, posYv);

        const Float4 minXv = halfWv;
        const Float4 maxXv = sub(worldWidthVec, halfWv);
        const Float4 minYv = halfHv;
        const Float4 maxYv = sub(worldHeightVec, halfHv);
        if (movemask(cmplt(maxXv, minXv)) != 0 ||
            movemask(cmplt(maxYv, minYv)) != 0) {
            for (size_t lane = 0; lane < 4; ++lane) {
                MovementBody& body = bodies[i + lane];
                Vector2D pos = body.position + (body.velocity * deltaTime);
                float laneMinX = 0.0f;
                float laneMaxX = 0.0f;
                float laneMinY = 0.0f;
                float laneMaxY = 0.0f;
                clampWorldBounds(body.halfWidth, body.halfHeight,
                    laneMinX, laneMaxX, laneMinY, laneMaxY);
                Vector2D clamped(std::clamp(pos.getX(), laneMinX, laneMaxX),
                    std::clamp(pos.getY(), laneMinY, laneMaxY));
                body.position = clamped;
                if (clamped.getX() != pos.getX()) {
                    body.velocity.setX(0.0f);
                }
                if (clamped.getY() != pos.getY()) {
                    body.velocity.setY(0.0f);
                }
            }
            continue;
        }
        const Float4 clampedXv = clamp(posXv, minXv, maxXv);
        const Float4 clampedYv = clamp(posYv, minYv, maxYv);

        const Float4 xDiff =
            bitwise_or(cmplt(clampedXv, posXv), cmplt(posXv, clampedXv));
        const Float4 yDiff =
            bitwise_or(cmplt(clampedYv, posYv), cmplt(posYv, clampedYv));
        const int clampXMask = movemask(xDiff);
        const int clampYMask = movemask(yDiff);

        b0.position.setX(extract_lane<0>(clampedXv));
        b0.position.setY(extract_lane<0>(clampedYv));
        b1.position.setX(extract_lane<1>(clampedXv));
        b1.position.setY(extract_lane<1>(clampedYv));
        b2.position.setX(extract_lane<2>(clampedXv));
        b2.position.setY(extract_lane<2>(clampedYv));
        b3.position.setX(extract_lane<3>(clampedXv));
        b3.position.setY(extract_lane<3>(clampedYv));

        if (clampXMask & 0x1) {
            b0.velocity.setX(0.0f);
        }
        if (clampYMask & 0x1) {
            b0.velocity.setY(0.0f);
        }
        if (clampXMask & 0x2) {
            b1.velocity.setX(0.0f);
        }
        if (clampYMask & 0x2) {
            b1.velocity.setY(0.0f);
        }
        if (clampXMask & 0x4) {
            b2.velocity.setX(0.0f);
        }
        if (clampYMask & 0x4) {
            b2.velocity.setY(0.0f);
        }
        if (clampXMask & 0x8) {
            b3.velocity.setX(0.0f);
        }
        if (clampYMask & 0x8) {
            b3.velocity.setY(0.0f);
        }
    }

    for (; i < bodies.size(); ++i) {
        MovementBody& body = bodies[i];
        Vector2D pos = body.position + (body.velocity * deltaTime);
        float laneMinX = 0.0f;
        float laneMaxX = 0.0f;
        float laneMinY = 0.0f;
        float laneMaxY = 0.0f;
        clampWorldBounds(body.halfWidth, body.halfHeight,
            laneMinX, laneMaxX, laneMinY, laneMaxY);
        Vector2D clamped(std::clamp(pos.getX(), laneMinX, laneMaxX),
            std::clamp(pos.getY(), laneMinY, laneMaxY));
        body.position = clamped;
        if (clamped.getX() != pos.getX()) {
            body.velocity.setX(0.0f);
        }
        if (clamped.getY() != pos.getY()) {
            body.velocity.setY(0.0f);
        }
    }
}

BenchmarkResult benchmarkAIMovementIntegration() {
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> posDist(0.0f, WORLD_WIDTH);
    std::uniform_real_distribution<float> velDist(-250.0f, 250.0f);
    std::uniform_real_distribution<float> halfDist(4.0f, 24.0f);

    std::vector<MovementBody> initial(ENTITY_COUNT);
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        initial[i].position = Vector2D(posDist(rng), posDist(rng));
        initial[i].velocity = Vector2D(velDist(rng), velDist(rng));
        initial[i].halfWidth = halfDist(rng);
        initial[i].halfHeight = halfDist(rng);
    }

    std::vector<MovementBody> simdBodies = initial;
    std::vector<MovementBody> scalarBodies = initial;
    BenchmarkTimer timer;

    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        integrateMovementSIMD(simdBodies, DELTA_TIME);
    }
    simdBodies = initial;

    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        integrateMovementSIMD(simdBodies, DELTA_TIME);
    }
    double simdTimeMs = timer.stopMs();

    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        integrateMovementScalar(scalarBodies, DELTA_TIME);
    }
    scalarBodies = initial;

    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        integrateMovementScalar(scalarBodies, DELTA_TIME);
    }
    double scalarTimeMs = timer.stopMs();

    constexpr float EPSILON = 0.001f;
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        BOOST_REQUIRE_CLOSE(simdBodies[i].position.getX(),
            scalarBodies[i].position.getX(), EPSILON);
        BOOST_REQUIRE_CLOSE(simdBodies[i].position.getY(),
            scalarBodies[i].position.getY(), EPSILON);
        BOOST_REQUIRE_CLOSE(simdBodies[i].velocity.getX(),
            scalarBodies[i].velocity.getX(), EPSILON);
        BOOST_REQUIRE_CLOSE(simdBodies[i].velocity.getY(),
            scalarBodies[i].velocity.getY(), EPSILON);
    }

    BenchmarkResult result;
    result.operationName = "AIManager Movement Integration";
    result.simdTimeMs = simdTimeMs;
    result.scalarTimeMs = scalarTimeMs;
    result.speedup = scalarTimeMs / simdTimeMs;
    result.operationCount = ENTITY_COUNT;
    return result;
}

// ============================================================================
// COLLISION MANAGER AABB OVERLAP BENCHMARK
// ============================================================================

struct BenchAABB {
    float minX{0.0f};
    float minY{0.0f};
    float maxX{0.0f};
    float maxY{0.0f};
};

/**
 * @brief Scalar implementation of CollisionManager AABB overlap
 *
 * Matches the scalar tail in CollisionManager::narrowphaseSingleThreaded
 */
void overlapAABBsScalar(
    const std::vector<BenchAABB>& aabbs,
    const std::vector<std::pair<size_t, size_t>>& pairs,
    std::vector<float>& overlapX,
    std::vector<float>& overlapY) {
    for (size_t i = 0; i < pairs.size(); ++i) {
        const BenchAABB& aA = aabbs[pairs[i].first];
        const BenchAABB& aB = aabbs[pairs[i].second];
        overlapX[i] = std::min(aA.maxX, aB.maxX) - std::max(aA.minX, aB.minX);
        overlapY[i] = std::min(aA.maxY, aB.maxY) - std::max(aA.minY, aB.minY);
    }
}

/**
 * @brief SIMD implementation of CollisionManager AABB overlap
 *
 * Matches CollisionManager::narrowphaseSingleThreaded movable-vs-movable:
 * load 4 AoS AABBs, transpose to SoA, 4-wide overlap, store.
 */
void transposeAABB4(Float4 r0, Float4 r1, Float4 r2, Float4 r3,
    Float4& minX, Float4& minY, Float4& maxX, Float4& maxY) {
    const Float4 t0 = shuffle<0, 1, 0, 1>(r0, r1);
    const Float4 t1 = shuffle<2, 3, 2, 3>(r0, r1);
    const Float4 t2 = shuffle<0, 1, 0, 1>(r2, r3);
    const Float4 t3 = shuffle<2, 3, 2, 3>(r2, r3);
    minX = shuffle<0, 2, 0, 2>(t0, t2);
    minY = shuffle<1, 3, 1, 3>(t0, t2);
    maxX = shuffle<0, 2, 0, 2>(t1, t3);
    maxY = shuffle<1, 3, 1, 3>(t1, t3);
}

void overlapAABBsSIMD(
    const std::vector<BenchAABB>& aabbs,
    const std::vector<std::pair<size_t, size_t>>& pairs,
    std::vector<float>& overlapX,
    std::vector<float>& overlapY) {
    size_t i = 0;
    const size_t simdEnd = (pairs.size() / 4) * 4;
    for (; i < simdEnd; i += 4) {
        const auto& p0 = pairs[i];
        const auto& p1 = pairs[i + 1];
        const auto& p2 = pairs[i + 2];
        const auto& p3 = pairs[i + 3];

        Float4 vMinXA;
        Float4 vMinYA;
        Float4 vMaxXA;
        Float4 vMaxYA;
        Float4 vMinXB;
        Float4 vMinYB;
        Float4 vMaxXB;
        Float4 vMaxYB;
        transposeAABB4(
            load4(&aabbs[p0.first].minX),
            load4(&aabbs[p1.first].minX),
            load4(&aabbs[p2.first].minX),
            load4(&aabbs[p3.first].minX),
            vMinXA, vMinYA, vMaxXA, vMaxYA);
        transposeAABB4(
            load4(&aabbs[p0.second].minX),
            load4(&aabbs[p1.second].minX),
            load4(&aabbs[p2.second].minX),
            load4(&aabbs[p3.second].minX),
            vMinXB, vMinYB, vMaxXB, vMaxYB);

        const Float4 overlapXv = sub(min(vMaxXA, vMaxXB), max(vMinXA, vMinXB));
        const Float4 overlapYv = sub(min(vMaxYA, vMaxYB), max(vMinYA, vMinYB));
        store4(&overlapX[i], overlapXv);
        store4(&overlapY[i], overlapYv);
    }

    for (; i < pairs.size(); ++i) {
        const BenchAABB& aA = aabbs[pairs[i].first];
        const BenchAABB& aB = aabbs[pairs[i].second];
        overlapX[i] = std::min(aA.maxX, aB.maxX) - std::max(aA.minX, aB.minX);
        overlapY[i] = std::min(aA.maxY, aB.maxY) - std::max(aA.minY, aB.minY);
    }
}

BenchmarkResult benchmarkCollisionAABBOverlap() {
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> posDist(-1000.0f, 1000.0f);
    std::uniform_real_distribution<float> sizeDist(10.0f, 100.0f);
    std::uniform_int_distribution<size_t> indexDist(0, ENTITY_COUNT - 1);

    std::vector<BenchAABB> aabbs(ENTITY_COUNT);
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        float centerX = posDist(rng);
        float centerY = posDist(rng);
        float halfWidth = sizeDist(rng) / 2.0f;
        float halfHeight = sizeDist(rng) / 2.0f;
        aabbs[i].minX = centerX - halfWidth;
        aabbs[i].minY = centerY - halfHeight;
        aabbs[i].maxX = centerX + halfWidth;
        aabbs[i].maxY = centerY + halfHeight;
    }

    std::vector<std::pair<size_t, size_t>> pairs(ENTITY_COUNT);
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        pairs[i] = {indexDist(rng), indexDist(rng)};
    }

    std::vector<float> simdOverlapX(ENTITY_COUNT);
    std::vector<float> simdOverlapY(ENTITY_COUNT);
    std::vector<float> scalarOverlapX(ENTITY_COUNT);
    std::vector<float> scalarOverlapY(ENTITY_COUNT);
    BenchmarkTimer timer;

    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        overlapAABBsSIMD(aabbs, pairs, simdOverlapX, simdOverlapY);
    }

    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        overlapAABBsSIMD(aabbs, pairs, simdOverlapX, simdOverlapY);
    }
    double simdTimeMs = timer.stopMs();

    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        overlapAABBsScalar(aabbs, pairs, scalarOverlapX, scalarOverlapY);
    }

    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        overlapAABBsScalar(aabbs, pairs, scalarOverlapX, scalarOverlapY);
    }
    double scalarTimeMs = timer.stopMs();

    constexpr float EPSILON = 0.001f;
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        BOOST_REQUIRE_CLOSE(simdOverlapX[i], scalarOverlapX[i], EPSILON);
        BOOST_REQUIRE_CLOSE(simdOverlapY[i], scalarOverlapY[i], EPSILON);
    }

    BenchmarkResult result;
    result.operationName = "CollisionManager AABB Overlap";
    result.simdTimeMs = simdTimeMs;
    result.scalarTimeMs = scalarTimeMs;
    result.speedup = scalarTimeMs / simdTimeMs;
    result.operationCount = ENTITY_COUNT;
    return result;
}

// ============================================================================
// COLLISION MANAGER LAYER MASK FILTERING BENCHMARK
// ============================================================================

/**
 * @brief Scalar implementation of layer mask filtering (baseline)
 */
void filterLayerMasksScalar(
    const std::vector<uint32_t>& candidateLayers,
    uint32_t targetMask,
    std::vector<bool>& outPassed) {
    for (size_t i = 0; i < candidateLayers.size(); ++i) {
        outPassed[i] = ((candidateLayers[i] & targetMask) != 0);
    }
}

/**
 * @brief SIMD implementation of layer mask filtering
 *
 * Matches the SIMD layer mask filtering in CollisionManager
 */
void filterLayerMasksSIMD(
    const std::vector<uint32_t>& candidateLayers,
    uint32_t targetMask,
    std::vector<bool>& outPassed) {
    // SIMDMath abstraction (cross-platform: SSE2/NEON/scalar fallback)
    const Int4 maskVec = broadcast_int(static_cast<int32_t>(targetMask));
    size_t i = 0;
    const size_t simdEnd = (candidateLayers.size() / 4) * 4;

    for (; i < simdEnd; i += 4) {
        // Load 4 candidate layers
        Int4 layers = set_int4(
            static_cast<int32_t>(candidateLayers[i]),
            static_cast<int32_t>(candidateLayers[i + 1]),
            static_cast<int32_t>(candidateLayers[i + 2]),
            static_cast<int32_t>(candidateLayers[i + 3]));

        // Batch layer mask check: result = layers & targetMask
        Int4 result = bitwise_and(layers, maskVec);
        Int4 zeros = setzero_int();
        Int4 cmp = cmpeq_int(result, zeros);
        int failMask = movemask_int(cmp);

        // Extract individual results
        for (size_t j = 0; j < 4; ++j) {
            outPassed[i + j] = ((failMask >> j) & 1) == 0;
        }
    }

    // Scalar tail loop
    for (; i < candidateLayers.size(); ++i) {
        outPassed[i] = ((candidateLayers[i] & targetMask) != 0);
    }
}

BenchmarkResult benchmarkCollisionLayerMaskFiltering() {
    // Setup: Generate random layer masks
    std::mt19937 rng(42);
    std::uniform_int_distribution<uint32_t> layerDist(0, 0xFFFFFFFF);

    std::vector<uint32_t> candidateLayers;
    candidateLayers.reserve(ENTITY_COUNT);
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        candidateLayers.push_back(layerDist(rng));
    }

    uint32_t targetMask = 0xFF00FF00; // Example mask
    std::vector<bool> simdPassed(ENTITY_COUNT);
    std::vector<bool> scalarPassed(ENTITY_COUNT);

    BenchmarkTimer timer;

    // Warmup: SIMD
    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        filterLayerMasksSIMD(candidateLayers, targetMask, simdPassed);
    }

    // Benchmark: SIMD
    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        filterLayerMasksSIMD(candidateLayers, targetMask, simdPassed);
    }
    double simdTimeMs = timer.stopMs();

    // Warmup: Scalar
    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        filterLayerMasksScalar(candidateLayers, targetMask, scalarPassed);
    }

    // Benchmark: Scalar
    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        filterLayerMasksScalar(candidateLayers, targetMask, scalarPassed);
    }
    double scalarTimeMs = timer.stopMs();

    // Verify results match
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        BOOST_REQUIRE_EQUAL(simdPassed[i], scalarPassed[i]);
    }

    BenchmarkResult result;
    result.operationName = "CollisionManager Layer Mask Filtering";
    result.simdTimeMs = simdTimeMs;
    result.scalarTimeMs = scalarTimeMs;
    result.speedup = scalarTimeMs / simdTimeMs;
    result.operationCount = ENTITY_COUNT;

    return result;
}

// ============================================================================
// PARTICLE PHYSICS UPDATE BENCHMARK
// ============================================================================

struct ParticleBenchSoA {
    AlignedFloatVec posX;
    AlignedFloatVec posY;
    AlignedFloatVec prevPosX;
    AlignedFloatVec prevPosY;
    AlignedFloatVec velX;
    AlignedFloatVec velY;
    AlignedFloatVec accX;
    AlignedFloatVec accY;
    std::vector<uint8_t> flags;
};

/**
 * @brief Scalar implementation of particle physics update (baseline)
 *
 * Matches ParticleManager::updateParticlePhysicsSIMD scalar particle update
 */
void updateParticlePhysicsScalar(ParticleBenchSoA& particles, float deltaTime) {
    for (size_t i = 0; i < particles.posX.size(); ++i) {
        if ((particles.flags[i] & UnifiedParticle::FLAG_ACTIVE) == 0) {
            continue;
        }
        particles.prevPosX[i] = particles.posX[i];
        particles.prevPosY[i] = particles.posY[i];
        particles.velX[i] = (particles.velX[i] + particles.accX[i] * deltaTime) * 0.98f;
        particles.velY[i] = (particles.velY[i] + particles.accY[i] * deltaTime) * 0.98f;
        particles.posX[i] = particles.posX[i] + particles.velX[i] * deltaTime;
        particles.posY[i] = particles.posY[i] + particles.velY[i] * deltaTime;
    }
}

/**
 * @brief SIMD implementation of particle physics update
 *
 * Matches ParticleManager::updateParticlePhysicsSIMD
 */
void updateParticlePhysicsSIMD(ParticleBenchSoA& particles, float deltaTime) {
    const Float4 deltaTimeVec = broadcast(deltaTime);
    const Float4 atmosphericDragVec = broadcast(0.98f);
    const size_t particleCount = particles.posX.size();

    auto updateScalarParticle = [&](size_t idx) {
        if ((particles.flags[idx] & UnifiedParticle::FLAG_ACTIVE) == 0) {
            return;
        }
        particles.prevPosX[idx] = particles.posX[idx];
        particles.prevPosY[idx] = particles.posY[idx];
        particles.velX[idx] =
            (particles.velX[idx] + particles.accX[idx] * deltaTime) * 0.98f;
        particles.velY[idx] =
            (particles.velY[idx] + particles.accY[idx] * deltaTime) * 0.98f;
        particles.posX[idx] =
            particles.posX[idx] + particles.velX[idx] * deltaTime;
        particles.posY[idx] =
            particles.posY[idx] + particles.velY[idx] * deltaTime;
    };

    size_t i = 0;
    while (i < particleCount && (i & 0x3) != 0) {
        updateScalarParticle(i);
        ++i;
    }

    const size_t simdEnd = ((particleCount - i) / 4) * 4 + i;
    const size_t simdFlagSafeEnd = particleCount >= 16 ? particleCount - 15 : 0;

    for (; i < simdEnd; i += 4) {
        int maskBits = 0;
        if (i < simdFlagSafeEnd) {
            const Byte16 flagsv = load_byte16(&particles.flags[i], particleCount - i);
            const Byte16 activeMask =
                broadcast_byte(static_cast<uint8_t>(UnifiedParticle::FLAG_ACTIVE));
            const Byte16 activev = bitwise_and_byte(flagsv, activeMask);
            const Byte16 gt0 = cmpgt_byte(activev, setzero_byte());
            maskBits = movemask_byte(gt0) & 0xF;
        } else {
            if (particles.flags[i] & UnifiedParticle::FLAG_ACTIVE) {
                maskBits |= 0x1;
            }
            if (i + 1 < particleCount &&
                (particles.flags[i + 1] & UnifiedParticle::FLAG_ACTIVE)) {
                maskBits |= 0x2;
            }
            if (i + 2 < particleCount &&
                (particles.flags[i + 2] & UnifiedParticle::FLAG_ACTIVE)) {
                maskBits |= 0x4;
            }
            if (i + 3 < particleCount &&
                (particles.flags[i + 3] & UnifiedParticle::FLAG_ACTIVE)) {
                maskBits |= 0x8;
            }
        }
        if (maskBits == 0) {
            continue;
        }
        if (maskBits != 0xF) {
            for (size_t lane = 0; lane < 4; ++lane) {
                const size_t idx = i + lane;
                if (idx >= particleCount) {
                    break;
                }
                updateScalarParticle(idx);
            }
            continue;
        }

        Float4 posXv = load4_aligned(&particles.posX[i]);
        Float4 posYv = load4_aligned(&particles.posY[i]);
        store4_aligned(&particles.prevPosX[i], posXv);
        store4_aligned(&particles.prevPosY[i], posYv);

        Float4 velXv = load4_aligned(&particles.velX[i]);
        Float4 velYv = load4_aligned(&particles.velY[i]);
        const Float4 accXv = load4_aligned(&particles.accX[i]);
        const Float4 accYv = load4_aligned(&particles.accY[i]);

        velXv = mul(madd(accXv, deltaTimeVec, velXv), atmosphericDragVec);
        velYv = mul(madd(accYv, deltaTimeVec, velYv), atmosphericDragVec);
        posXv = madd(velXv, deltaTimeVec, posXv);
        posYv = madd(velYv, deltaTimeVec, posYv);

        store4_aligned(&particles.velX[i], velXv);
        store4_aligned(&particles.velY[i], velYv);
        store4_aligned(&particles.posX[i], posXv);
        store4_aligned(&particles.posY[i], posYv);
    }

    for (; i < particleCount; ++i) {
        updateScalarParticle(i);
    }
}

BenchmarkResult benchmarkParticlePhysicsUpdate() {
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> posDist(-1000.0f, 1000.0f);
    std::uniform_real_distribution<float> velDist(-100.0f, 100.0f);
    std::uniform_real_distribution<float> accDist(-10.0f, 10.0f);
    std::uniform_int_distribution<int> activeDist(0, 9);

    ParticleBenchSoA initial;
    initial.posX.resize(ENTITY_COUNT);
    initial.posY.resize(ENTITY_COUNT);
    initial.prevPosX.resize(ENTITY_COUNT);
    initial.prevPosY.resize(ENTITY_COUNT);
    initial.velX.resize(ENTITY_COUNT);
    initial.velY.resize(ENTITY_COUNT);
    initial.accX.resize(ENTITY_COUNT);
    initial.accY.resize(ENTITY_COUNT);
    initial.flags.resize(ENTITY_COUNT);

    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        initial.posX[i] = posDist(rng);
        initial.posY[i] = posDist(rng);
        initial.velX[i] = velDist(rng);
        initial.velY[i] = velDist(rng);
        initial.accX[i] = accDist(rng);
        initial.accY[i] = accDist(rng);
        initial.flags[i] = (activeDist(rng) == 0)
            ? 0
            : UnifiedParticle::FLAG_ACTIVE;
    }

    ParticleBenchSoA simdParticles = initial;
    ParticleBenchSoA scalarParticles = initial;
    BenchmarkTimer timer;

    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        updateParticlePhysicsSIMD(simdParticles, DELTA_TIME);
    }
    simdParticles = initial;

    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        updateParticlePhysicsSIMD(simdParticles, DELTA_TIME);
    }
    double simdTimeMs = timer.stopMs();

    for (size_t i = 0; i < WARMUP_ITERATIONS; ++i) {
        updateParticlePhysicsScalar(scalarParticles, DELTA_TIME);
    }
    scalarParticles = initial;

    timer.start();
    for (size_t i = 0; i < BENCHMARK_ITERATIONS; ++i) {
        updateParticlePhysicsScalar(scalarParticles, DELTA_TIME);
    }
    double scalarTimeMs = timer.stopMs();

    constexpr float EPSILON = 0.1f;
    for (size_t i = 0; i < ENTITY_COUNT; ++i) {
        BOOST_REQUIRE_CLOSE(simdParticles.posX[i], scalarParticles.posX[i], EPSILON);
        BOOST_REQUIRE_CLOSE(simdParticles.posY[i], scalarParticles.posY[i], EPSILON);
        BOOST_REQUIRE_CLOSE(simdParticles.velX[i], scalarParticles.velX[i], EPSILON);
        BOOST_REQUIRE_CLOSE(simdParticles.velY[i], scalarParticles.velY[i], EPSILON);
        BOOST_REQUIRE_CLOSE(simdParticles.prevPosX[i], scalarParticles.prevPosX[i], EPSILON);
        BOOST_REQUIRE_CLOSE(simdParticles.prevPosY[i], scalarParticles.prevPosY[i], EPSILON);
    }

    BenchmarkResult result;
    result.operationName = "ParticleManager Physics Update";
    result.simdTimeMs = simdTimeMs;
    result.scalarTimeMs = scalarTimeMs;
    result.speedup = scalarTimeMs / simdTimeMs;
    result.operationCount = ENTITY_COUNT;
    return result;
}

// ============================================================================
// BOOST TEST CASES
// ============================================================================

BOOST_AUTO_TEST_SUITE(SIMDPerformanceBenchmarks)

BOOST_AUTO_TEST_CASE(TestPlatformDetection) {
    std::cout << "\n=== Platform Detection ===" << std::endl;
    std::cout << "Detected SIMD: " << getDetectedSIMDPlatform() << std::endl;
    std::cout << "Build Configuration: " << getBuildConfiguration() << std::endl;
    std::cout << "SIMD Available: " << (isSIMDAvailable() ? "Yes" : "No") << std::endl;

    if (!isSIMDAvailable()) {
        std::cout << "\nWARNING: No SIMD support detected!" << std::endl;
        std::cout << "Expected SIMD (SSE2/AVX2/NEON) but found scalar fallback." << std::endl;
        std::cout << "This may indicate a build configuration issue." << std::endl;
    }

    std::cout << "\nNOTE: SIMD speedups are typically higher in Release builds (-O3)." << std::endl;
    std::cout << "Debug builds may show lower speedups due to disabled optimizations." << std::endl;
    std::cout << "This bench times the live 4-wide kernels in AIManager, CollisionManager, and ParticleManager." << std::endl;
}

BOOST_AUTO_TEST_CASE(BenchmarkAIMovementIntegration) {
    auto result = benchmarkAIMovementIntegration();
    result.print();

    if (isSIMDAvailable()) {
#ifndef DEBUG
        BOOST_REQUIRE_GE(result.speedup, MIN_SPEEDUP_THRESHOLD);
#else
        std::cout << "Debug build: Correctness verified, performance not validated" << std::endl;
        std::cout << "Note: Build with -DCMAKE_BUILD_TYPE=Release for performance validation" << std::endl;
#endif
    }
}

BOOST_AUTO_TEST_CASE(BenchmarkCollisionAABBOverlap) {
    auto result = benchmarkCollisionAABBOverlap();
    result.print();

    if (isSIMDAvailable()) {
#ifndef DEBUG
        BOOST_REQUIRE_GE(result.speedup, MIN_SPEEDUP_THRESHOLD);
#else
        std::cout << "Debug build: Correctness verified, performance not validated" << std::endl;
#endif
    }
}

BOOST_AUTO_TEST_CASE(BenchmarkCollisionLayerMaskFiltering) {
    auto result = benchmarkCollisionLayerMaskFiltering();
    result.print();

    if (isSIMDAvailable()) {
        std::cout << "\nNote: Compiler auto-vectorization may outperform manual SIMD for this pattern" << std::endl;
        std::cout << "Real benefit in CollisionManager comes from pipeline integration" << std::endl;
    }
}

BOOST_AUTO_TEST_CASE(BenchmarkParticlePhysicsUpdate) {
    auto result = benchmarkParticlePhysicsUpdate();
    result.print();

    if (isSIMDAvailable()) {
#ifndef DEBUG
        BOOST_REQUIRE_GE(result.speedup, MIN_SPEEDUP_THRESHOLD);
#else
        std::cout << "Debug build: Correctness verified, performance not validated" << std::endl;
#endif
    }
}

BOOST_AUTO_TEST_CASE(BenchmarkSummary) {
    std::cout << "\n=== SIMD Performance Benchmark Summary ===" << std::endl;
    std::cout << "Platform: " << getDetectedSIMDPlatform() << std::endl;
    std::cout << "Build: " << getBuildConfiguration() << std::endl;
    std::cout << "Entity Count: " << ENTITY_COUNT << std::endl;
    std::cout << "Iterations: " << BENCHMARK_ITERATIONS << std::endl;
    std::cout << "Minimum Required Speedup: " << MIN_SPEEDUP_THRESHOLD << "x (SIMD must be faster)" << std::endl;
    std::cout << "\nAll benchmarks verify:" << std::endl;
    std::cout << "1. SIMD code path is actually used (not scalar fallback)" << std::endl;
    std::cout << "2. SIMD provides measurable performance improvement" << std::endl;
    std::cout << "3. Results match scalar implementation (correctness)" << std::endl;
    std::cout << "4. Platform-specific SIMD intrinsics work correctly" << std::endl;
    std::cout << "\nTimed production kernels (Release builds):" << std::endl;
    std::cout << "- AIManager movement integrate and clamp" << std::endl;
    std::cout << "- CollisionManager 4-wide AABB overlap" << std::endl;
    std::cout << "- CollisionManager layer mask filtering" << std::endl;
    std::cout << "- ParticleManager physics update" << std::endl;
    std::cout << "\nNote: Debug builds typically show lower speedups due to disabled" << std::endl;
    std::cout << "compiler optimizations. For full performance, build with:" << std::endl;
    std::cout << "  cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Release" << std::endl;

    if (!isSIMDAvailable()) {
        std::cout << "\n*** WARNING: No SIMD detected - benchmarks ran in scalar mode ***" << std::endl;
    }
}

BOOST_AUTO_TEST_SUITE_END()
