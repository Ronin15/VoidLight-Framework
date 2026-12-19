/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "world/WorldData.hpp"
#include <algorithm>
#include <cstdint>
#include <span>

namespace VoidLight {

namespace {

constexpr int kDiscoveryChunkTiles = 8;

bool setDiscoveryBit(std::vector<uint8_t>& bytes, int chunkIndex) {
    const size_t byteIndex = static_cast<size_t>(chunkIndex / 8);
    if (byteIndex >= bytes.size()) {
        return false;
    }
    const uint8_t mask = static_cast<uint8_t>(1u << (chunkIndex % 8));
    if ((bytes[byteIndex] & mask) != 0) {
        return false;
    }
    bytes[byteIndex] = static_cast<uint8_t>(bytes[byteIndex] | mask);
    return true;
}

} // namespace

void WorldData::allocateDiscovery(int tileWidth, int tileHeight) {
    if (tileWidth <= 0 || tileHeight <= 0) {
        discoveryChunksX = 0;
        discoveryChunksY = 0;
        discovery.clear();
        return;
    }

    discoveryChunksX = (tileWidth + kDiscoveryChunkTiles - 1) / kDiscoveryChunkTiles;
    discoveryChunksY = (tileHeight + kDiscoveryChunkTiles - 1) / kDiscoveryChunkTiles;
    const int bitCount = discoveryChunksX * discoveryChunksY;
    const size_t byteCount = static_cast<size_t>((bitCount + 7) / 8);
    discovery.assign(byteCount, static_cast<uint8_t>(0));
}

void WorldData::clearDiscovery() {
    std::fill(discovery.begin(), discovery.end(), static_cast<uint8_t>(0));
}

bool WorldData::markExploredNeighborhood(int tileX, int tileY) {
    if (tileX < 0 || tileY < 0 || discoveryChunksX <= 0 || discoveryChunksY <= 0) {
        return false;
    }

    const int chunkX = tileX / kDiscoveryChunkTiles;
    const int chunkY = tileY / kDiscoveryChunkTiles;
    if (chunkX >= discoveryChunksX || chunkY >= discoveryChunksY) {
        return false;
    }

    bool flipped = false;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int neighborX = chunkX + dx;
            const int neighborY = chunkY + dy;
            if (neighborX < 0 || neighborY < 0 || neighborX >= discoveryChunksX ||
                neighborY >= discoveryChunksY) {
                continue;
            }
            const int chunkIndex = neighborY * discoveryChunksX + neighborX;
            if (setDiscoveryBit(discovery, chunkIndex)) {
                flipped = true;
            }
        }
    }
    return flipped;
}

bool WorldData::restoreDiscovery(const std::string& savedWorldId, int chunksX, int chunksY,
    std::span<const uint8_t> bytes) {
    if (savedWorldId.empty()) {
        return false;
    }

    if (savedWorldId != worldId || chunksX != discoveryChunksX || chunksY != discoveryChunksY ||
        bytes.size() != discovery.size()) {
        clearDiscovery();
        return false;
    }

    if (!bytes.empty()) {
        std::copy(bytes.begin(), bytes.end(), discovery.begin());
    }
    return true;
}

} // namespace VoidLight
