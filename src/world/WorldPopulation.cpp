/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "world/WorldPopulation.hpp"
#include "core/Logger.hpp"
#include "managers/EntityDataManager.hpp"
#include "world/NpcSpawn.hpp"
#include "world/WorldData.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <vector>

namespace VoidLight {
namespace {

[[nodiscard]] bool inBounds(int x, int y, int width, int height) noexcept {
    return x >= 0 && y >= 0 && x < width && y < height;
}

[[nodiscard]] size_t tileIndex(int x, int y, int width) noexcept {
    return static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
}

[[nodiscard]] bool isUsed(const std::vector<uint8_t>& used, int x, int y, int width) noexcept {
    return used[tileIndex(x, y, width)] != 0;
}

void markUsed(std::vector<uint8_t>& used, int x, int y, int width) {
    used[tileIndex(x, y, width)] = 1;
}

[[nodiscard]] bool isWalkable(const Tile& tile) noexcept {
    return !tile.isWater && tile.obstacleType == ObstacleType::NONE && tile.buildingId == 0;
}

[[nodiscard]] bool isInsideAnySettlement(const WorldData& world, int tileX, int tileY) noexcept {
    return std::ranges::any_of(world.settlements, [tileX, tileY](const auto& settlement) {
        return settlement.containsTile(tileX, tileY);
    });
}

template <typename Pred>
[[nodiscard]] bool findInRings(const WorldData& world,
    int cx,
    int cy,
    int maxRing,
    int width,
    int height,
    const std::vector<uint8_t>& used,
    Pred pred,
    int& outX,
    int& outY) {
    for (int ring = 0; ring <= maxRing; ++ring) {
        const int minY = cy - ring;
        const int maxY = cy + ring;
        const int minX = cx - ring;
        const int maxX = cx + ring;
        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX; ++x) {
                if (ring > 0 && x > minX && x < maxX && y > minY && y < maxY) {
                    continue;
                }
                if (!inBounds(x, y, width, height) || isUsed(used, x, y, width)) {
                    continue;
                }
                if (pred(world.grid[static_cast<size_t>(y)][static_cast<size_t>(x)], x, y)) {
                    outX = x;
                    outY = y;
                    return true;
                }
            }
        }
    }
    return false;
}

[[nodiscard]] Vector2D tileCenterPixels(int tileX, int tileY) noexcept {
    return Vector2D(static_cast<float>(tileX) * TILE_SIZE + TILE_SIZE * 0.5f,
        static_cast<float>(tileY) * TILE_SIZE + TILE_SIZE * 0.5f);
}

bool trySpawnNpc(std::vector<EntityHandle>& outHandles,
    std::vector<uint8_t>& used,
    int width,
    int tileX,
    int tileY,
    const std::string& race,
    const std::string& charClass,
    uint8_t factionOverride,
    const std::string& behaviorOverride = {}) {
    if (outHandles.size() >= WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD) {
        return false;
    }

    EntityHandle handle = spawnNpc(tileCenterPixels(tileX, tileY), race, charClass,
        Sex::Unknown, factionOverride, behaviorOverride);
    if (!handle.isValid()) {
        return false;
    }

    markUsed(used, tileX, tileY, width);
    outHandles.push_back(handle);
    return true;
}

bool trySpawnMonster(std::vector<EntityHandle>& outHandles,
    std::vector<uint8_t>& used,
    int width,
    int tileX,
    int tileY,
    const std::string& monsterType,
    const std::string& variant) {
    if (outHandles.size() >= WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD) {
        return false;
    }

    EntityHandle handle = spawnMonster(tileCenterPixels(tileX, tileY), monsterType, variant);
    if (!handle.isValid()) {
        return false;
    }

    markUsed(used, tileX, tileY, width);
    outHandles.push_back(handle);
    return true;
}

bool trySpawnAnimal(std::vector<EntityHandle>& outHandles,
    std::vector<uint8_t>& used,
    int width,
    int tileX,
    int tileY,
    const std::string& species,
    const std::string& role) {
    if (outHandles.size() >= WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD) {
        return false;
    }

    EntityHandle handle = spawnAnimal(tileCenterPixels(tileX, tileY), species, role);
    if (!handle.isValid()) {
        return false;
    }

    markUsed(used, tileX, tileY, width);
    outHandles.push_back(handle);
    return true;
}

[[nodiscard]] bool isAnimalBiome(Biome biome) noexcept {
    return biome == Biome::PLAINS || biome == Biome::FOREST || biome == Biome::SWAMP;
}

[[nodiscard]] bool isMonsterBiome(Biome biome) noexcept {
    return biome == Biome::FOREST || biome == Biome::HAUNTED;
}

// Design spawn set: loaded types except Boss/Dragon. Scout already excludes the
// Boss variant. Registries have no wilderness-spawn field.
[[nodiscard]] bool isWildernessMonsterType(const std::string& monsterType) noexcept {
    return monsterType != "Dragon" && monsterType != "Boss";
}

} // namespace

void WorldPopulation::populate(const WorldData& world, std::vector<EntityHandle>& outHandles) {
    const int height = static_cast<int>(world.grid.size());
    const int width = height > 0 ? static_cast<int>(world.grid[0].size()) : 0;
    if (width <= 0 || height <= 0) {
        return;
    }

    std::vector<uint8_t> used(static_cast<size_t>(width) * static_cast<size_t>(height), 0);

    for (const auto& settlement : world.settlements) {
        if (outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
            return;
        }

        const int cx = settlement.centerTileX;
        const int cy = settlement.centerTileY;
        const int radius = settlement.radiusTiles;

        int tileX = 0;
        int tileY = 0;
        const auto walkablePred = [](const Tile& tile, int, int) {
            return isWalkable(tile);
        };
        if (findInRings(world, cx, cy, radius, width, height, used, walkablePred, tileX, tileY)) {
            trySpawnNpc(outHandles, used, width, tileX, tileY, "Human", "GeneralMerchant",
                settlement.faction);
        }

        for (int guardIndex = 0; guardIndex < 2; ++guardIndex) {
            if (outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                return;
            }

            const auto buildingPred = [&settlement](const Tile& tile, int x, int y) {
                return tile.isTopLeftOfBuilding && settlement.containsTile(x, y);
            };
            const auto walkableInRadiusPred = [&settlement](const Tile& tile, int x, int y) {
                return isWalkable(tile) && settlement.containsTile(x, y);
            };

            if (findInRings(world, cx, cy, radius, width, height, used, buildingPred, tileX, tileY) ||
                findInRings(world, cx, cy, radius, width, height, used, walkableInRadiusPred,
                    tileX, tileY)) {
                trySpawnNpc(outHandles, used, width, tileX, tileY, "Human", "Guard",
                    settlement.faction);
            }
        }

        for (int villagerIndex = 0; villagerIndex < 4; ++villagerIndex) {
            if (outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                return;
            }

            const auto villagerPred = [&settlement](const Tile& tile, int x, int y) {
                return isWalkable(tile) && settlement.containsTile(x, y);
            };
            if (findInRings(world, cx, cy, radius, width, height, used, villagerPred, tileX, tileY)) {
                trySpawnNpc(outHandles, used, width, tileX, tileY, "Human", "Villager",
                    settlement.faction);
            }
        }
    }

    uint32_t wildernessSpawned = 0;
    for (int blockY = 0; blockY < height; blockY += WILDERNESS_BLOCK_TILES) {
        for (int blockX = 0; blockX < width; blockX += WILDERNESS_BLOCK_TILES) {
            if (wildernessSpawned >= MAX_WILDERNESS_NPCS_PER_WORLD ||
                outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                break;
            }

            const int blockMaxY = std::min(blockY + WILDERNESS_BLOCK_TILES, height);
            const int blockMaxX = std::min(blockX + WILDERNESS_BLOCK_TILES, width);
            bool spawned = false;
            for (int y = blockY; y < blockMaxY && !spawned; ++y) {
                for (int x = blockX; x < blockMaxX; ++x) {
                    if (isUsed(used, x, y, width) || isInsideAnySettlement(world, x, y)) {
                        continue;
                    }
                    const Tile& tile = world.grid[static_cast<size_t>(y)][static_cast<size_t>(x)];
                    if (!isWalkable(tile) ||
                        (tile.biome != Biome::FOREST && tile.biome != Biome::HAUNTED)) {
                        continue;
                    }
                    if (trySpawnNpc(outHandles, used, width, x, y, "Human", "Warrior", 1)) {
                        ++wildernessSpawned;
                        spawned = true;
                        break;
                    }
                }
            }
        }
        if (wildernessSpawned >= MAX_WILDERNESS_NPCS_PER_WORLD ||
            outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
            break;
        }
    }

    auto& edm = EntityDataManager::Instance();
    const std::vector<std::string>& speciesIds = edm.getSpeciesIds();
    const std::vector<std::string>& loadedMonsterTypeIds = edm.getMonsterTypeIds();
    std::vector<std::string> monsterTypeIds;
    monsterTypeIds.reserve(loadedMonsterTypeIds.size());
    for (const std::string& monsterType : loadedMonsterTypeIds) {
        if (isWildernessMonsterType(monsterType)) {
            monsterTypeIds.push_back(monsterType);
        }
    }

    uint32_t animalsSpawned = 0;
    if (!speciesIds.empty()) {
        size_t speciesCursor = 0;
        for (int blockY = 0; blockY < height; blockY += WILDERNESS_BLOCK_TILES) {
            for (int blockX = 0; blockX < width; blockX += WILDERNESS_BLOCK_TILES) {
                if (animalsSpawned >= MAX_WILDERNESS_ANIMALS_PER_WORLD ||
                    outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                    break;
                }

                const int blockMaxY = std::min(blockY + WILDERNESS_BLOCK_TILES, height);
                const int blockMaxX = std::min(blockX + WILDERNESS_BLOCK_TILES, width);
                bool spawned = false;
                for (int y = blockY; y < blockMaxY && !spawned; ++y) {
                    for (int x = blockX; x < blockMaxX; ++x) {
                        if (isUsed(used, x, y, width) || isInsideAnySettlement(world, x, y)) {
                            continue;
                        }
                        const Tile& tile = world.grid[static_cast<size_t>(y)][static_cast<size_t>(x)];
                        if (!isWalkable(tile) || !isAnimalBiome(tile.biome)) {
                            continue;
                        }
                        const std::string& species =
                            speciesIds[speciesCursor % speciesIds.size()];
                        if (trySpawnAnimal(outHandles, used, width, x, y, species, "Adult")) {
                            ++animalsSpawned;
                            ++speciesCursor;
                            spawned = true;
                            break;
                        }
                    }
                }
            }
            if (animalsSpawned >= MAX_WILDERNESS_ANIMALS_PER_WORLD ||
                outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                break;
            }
        }
    }

    uint32_t monstersSpawned = 0;
    if (!monsterTypeIds.empty()) {
        size_t monsterCursor = 0;
        for (int blockY = 0; blockY < height; blockY += WILDERNESS_BLOCK_TILES) {
            for (int blockX = 0; blockX < width; blockX += WILDERNESS_BLOCK_TILES) {
                if (monstersSpawned >= MAX_WILDERNESS_MONSTERS_PER_WORLD ||
                    outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                    break;
                }

                const int blockMaxY = std::min(blockY + WILDERNESS_BLOCK_TILES, height);
                const int blockMaxX = std::min(blockX + WILDERNESS_BLOCK_TILES, width);
                bool spawned = false;
                for (int y = blockY; y < blockMaxY && !spawned; ++y) {
                    for (int x = blockX; x < blockMaxX; ++x) {
                        if (isUsed(used, x, y, width) || isInsideAnySettlement(world, x, y)) {
                            continue;
                        }
                        const Tile& tile = world.grid[static_cast<size_t>(y)][static_cast<size_t>(x)];
                        if (!isWalkable(tile) || !isMonsterBiome(tile.biome)) {
                            continue;
                        }
                        const std::string& monsterType =
                            monsterTypeIds[monsterCursor % monsterTypeIds.size()];
                        if (trySpawnMonster(outHandles, used, width, x, y, monsterType, "Scout")) {
                            ++monstersSpawned;
                            ++monsterCursor;
                            spawned = true;
                            break;
                        }
                    }
                }
            }
            if (monstersSpawned >= MAX_WILDERNESS_MONSTERS_PER_WORLD ||
                outHandles.size() >= MAX_POPULATED_NPCS_PER_WORLD) {
                break;
            }
        }
    }

    WORLD_MANAGER_DEBUG(std::format(
        "WorldPopulation: spawned {} entities ({} wilderness, {} animals, {} monsters) for world {}",
        outHandles.size(), wildernessSpawned, animalsSpawned, monstersSpawned, world.worldId));
}

}
