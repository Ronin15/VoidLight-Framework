/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "world/WorldPopulation.hpp"
#include "ai/Breeding.hpp"
#include "ai/CreatureNeed.hpp"
#include "core/Logger.hpp"
#include "entities/Resource.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/WorldManager.hpp"
#include "world/HarvestRespawn.hpp"
#include "world/NpcSpawn.hpp"
#include "world/WorldData.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

void WorldPopulation::populate(const WorldData& world, std::vector<EntityHandle>& outHandles,
    bool matchingWorldRestore) {
    const int height = static_cast<int>(world.grid.size());
    const int width = height > 0 ? static_cast<int>(world.grid[0].size()) : 0;
    if (width <= 0 || height <= 0) {
        return;
    }

    std::vector<uint8_t> used(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
    const bool skipTrackedGeneration = matchingWorldRestore || !outHandles.empty();
    auto& edm = EntityDataManager::Instance();

    uint32_t animalsSpawned = 0;
    uint32_t monstersSpawned = 0;
    if (skipTrackedGeneration) {
        for (const EntityHandle& handle : outHandles) {
            const size_t idx = edm.getIndex(handle);
            if (idx == SIZE_MAX) {
                continue;
            }
            const Vector2D& position = edm.getTransformByIndex(idx).position;
            const int tileX = static_cast<int>(position.getX() / TILE_SIZE);
            const int tileY = static_cast<int>(position.getY() / TILE_SIZE);
            if (inBounds(tileX, tileY, width, height)) {
                markUsed(used, tileX, tileY, width);
            }
            const CreatureCategory category = edm.getCharacterDataByIndex(idx).category;
            if (category == CreatureCategory::Animal) {
                ++animalsSpawned;
            } else if (category == CreatureCategory::Monster) {
                ++monstersSpawned;
            }
        }
    }

    uint32_t wildernessSpawned = 0;
    if (!skipTrackedGeneration) {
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
    }

    const std::vector<std::string>& speciesIds = edm.getSpeciesIds();
    const std::vector<std::string>& loadedMonsterTypeIds = edm.getMonsterTypeIds();
    std::vector<std::string> monsterTypeIds;
    monsterTypeIds.reserve(loadedMonsterTypeIds.size());
    for (const std::string& monsterType : loadedMonsterTypeIds) {
        if (isWildernessMonsterType(monsterType)) {
            monsterTypeIds.push_back(monsterType);
        }
    }

    if (!matchingWorldRestore && !speciesIds.empty()) {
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
                        const std::string* species = nullptr;
                        for (size_t attempt = 0; attempt < speciesIds.size(); ++attempt) {
                            const std::string& candidate =
                                speciesIds[(speciesCursor + attempt) % speciesIds.size()];
                            if (skipTrackedGeneration) {
                                const SpeciesInfo* info = edm.getSpeciesInfo(candidate);
                                if (info == nullptr || info->predator) {
                                    continue;
                                }
                            }
                            species = &candidate;
                            speciesCursor += attempt + 1;
                            break;
                        }
                        if (species == nullptr) {
                            break;
                        }
                        if (trySpawnAnimal(outHandles, used, width, x, y, *species, "Adult")) {
                            ++animalsSpawned;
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

    if (!skipTrackedGeneration && !monsterTypeIds.empty()) {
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

void captureTrackedActors(const std::string& worldId, TrackedActorSaveBlob& out) {
    out.worldId = worldId;
    out.records.clear();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    out.records.reserve(identities.size());

    const EntityHandle player = ai.getPlayerHandle();
    const bool playerLive = player.isValid() && edm.getIndex(player) != SIZE_MAX;

    for (size_t i = 0; i < identities.size(); ++i) {
        const size_t edmIndex = owners[i];
        if (!edm.isTrackedActor(edmIndex)) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(edmIndex);
        if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
            continue;
        }

        const ActorIdentity& identity = identities[i];
        const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
        const Vector2D& position = edm.getTransformByIndex(edmIndex).position;

        TrackedActorSaveRecord record{};
        record.id = identity.id;
        record.nameLength = identity.nameLength;
        record.name = identity.name;
        record.category = static_cast<uint8_t>(character.category);
        record.typeId = character.typeId;
        record.subtypeId = character.subtypeId;
        record.faction = character.faction;
        record.posX = position.getX();
        record.posY = position.getY();
        if (edm.hasNpcNeed(edmIndex)) {
            record.hasNeed = 1;
            record.needPressure = edm.getNpcNeedPressure(edmIndex);
        }
        if (character.category == CreatureCategory::Monster ||
            character.category == CreatureCategory::Animal) {
            record.relationScore = ai.getPlayerCreatureScore(edmIndex);
        } else if (playerLive) {
            record.relationScore = ai.getPlayerStanding(player, character.faction);
        }
        record.dead = edm.getHotDataByIndex(edmIndex).isAlive() ? 0 : 1;
        record.breedingCooldown = Behaviors::breedingCooldownRemaining(edmIndex);
        out.records.push_back(record);
    }

    auto idAlreadyCaptured = [&out](uint32_t id) {
        for (const TrackedActorSaveRecord& record : out.records) {
            if (record.id == id) {
                return true;
            }
        }
        return false;
    };

    for (const DeadTrackedActor& dead : edm.deadTrackedActors()) {
        if (dead.id == 0 || idAlreadyCaptured(dead.id)) {
            continue;
        }
        TrackedActorSaveRecord record{};
        record.id = dead.id;
        record.nameLength = dead.nameLength;
        record.name = dead.name;
        record.category = dead.category;
        record.typeId = dead.typeId;
        record.subtypeId = dead.subtypeId;
        record.faction = dead.faction;
        record.posX = dead.posX;
        record.posY = dead.posY;
        record.dead = 1;
        out.records.push_back(record);
    }
}

void restoreTrackedActors(const TrackedActorSaveBlob& blob,
    const std::string& currentWorldId,
    std::vector<EntityHandle>& outHandles) {
    outHandles.clear();
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    outHandles.reserve(blob.records.size());

    auto idIsLive = [&edm](uint32_t id) {
        const auto identities = edm.actorIdentitySidecar().dense();
        for (const ActorIdentity& identity : identities) {
            if (identity.id == id) {
                return true;
            }
        }
        return false;
    };

    auto hasLiveDeathRecord = [&edm](uint32_t id) {
        if (id == 0) {
            return false;
        }
        for (const DeathRecord& death : edm.deathRecords()) {
            if (death.id == id) {
                return true;
            }
        }
        return false;
    };

    for (const TrackedActorSaveRecord& record : blob.records) {
        if (record.id == 0 || idIsLive(record.id)) {
            continue;
        }
        if (record.dead == 1 || edm.isTrackedActorDead(record.id) ||
            hasLiveDeathRecord(record.id)) {
            continue;
        }

        std::string_view typeName;
        std::string_view subtypeName;
        const auto category = static_cast<CreatureCategory>(record.category);
        switch (category) {
            case CreatureCategory::NPC:
                typeName = edm.getRaceName(record.typeId);
                subtypeName = edm.getClassName(record.subtypeId);
                break;
            case CreatureCategory::Monster:
                typeName = edm.getMonsterTypeName(record.typeId);
                subtypeName = edm.getMonsterVariantName(record.subtypeId);
                break;
            case CreatureCategory::Animal:
                typeName = edm.getSpeciesName(record.typeId);
                subtypeName = edm.getAnimalRoleName(record.subtypeId);
                break;
            default:
                continue;
        }
        if (typeName.empty() || subtypeName.empty()) {
            continue;
        }

        ActorIdentitySpec spec{};
        spec.id = record.id;
        spec.significance = ActorIdentity::SIGNIFICANCE_TRACKED;
        spec.nameLength = record.nameLength;
        spec.name = record.name;

        const Vector2D position(record.posX, record.posY);
        EntityHandle handle{};
        switch (category) {
            case CreatureCategory::NPC:
                handle = edm.createNPCWithRaceClass(position, std::string(typeName),
                    std::string(subtypeName), Sex::Unknown, record.faction, spec);
                break;
            case CreatureCategory::Monster:
                handle = edm.createMonster(position, std::string(typeName),
                    std::string(subtypeName), Sex::Unknown, record.faction, spec);
                break;
            case CreatureCategory::Animal:
                handle = edm.createAnimal(position, std::string(typeName),
                    std::string(subtypeName), Sex::Unknown, record.faction, spec);
                break;
            default:
                break;
        }
        if (!handle.isValid()) {
            continue;
        }

        const size_t edmIndex = edm.getIndex(handle);
        if (edmIndex == SIZE_MAX) {
            continue;
        }
        if (category == CreatureCategory::Monster || category == CreatureCategory::Animal) {
            ai.restorePlayerCreatureScore(edmIndex, record.relationScore);
        }
        if (record.hasNeed == 1) {
            Behaviors::restoreNeedPressure(edmIndex, record.needPressure);
        }
        Behaviors::restoreBreedingCooldown(edmIndex, record.breedingCooldown);
        outHandles.push_back(handle);
    }
}

void captureAnonymousHerds(const std::string& worldId, WorldSaveBlob& out) {
    out.worldId = worldId;
    out.herdRecordVersion = 1;
    out.herds.clear();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const auto npcSpan = edm.getIndicesByKind(EntityKind::NPC);
    out.herds.reserve(std::min(npcSpan.size(), static_cast<size_t>(256)));

    for (size_t idx : npcSpan) {
        if (out.herds.size() >= 256) {
            break;
        }
        const EntityHandle handle = edm.getHandle(idx);
        if (!handle.isValid() || edm.getIndex(handle) != idx) {
            continue;
        }
        if (!edm.getHotDataByIndex(idx).isAlive()) {
            continue;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(idx);
        if (character.category != CreatureCategory::Animal || edm.hasActorIdentity(idx)) {
            continue;
        }

        const Vector2D& position = edm.getTransformByIndex(idx).position;
        AnonymousHerdSaveRecord record{};
        record.typeId = character.typeId;
        record.subtypeId = character.subtypeId;
        record.posX = position.getX();
        record.posY = position.getY();
        record.relationScore = ai.getPlayerCreatureScore(idx);
        Behaviors::writeAnonymousBreedingCooldown(
            record.reserved, Behaviors::breedingCooldownRemaining(idx));
        out.herds.push_back(record);
    }
}

void captureWorldSave(const std::string& worldId, WorldSaveBlob& out) {
    out.worldId = worldId;
    out.blockVersion = 1;
    out.harvestables.clear();
    out.scarceCells.clear();
    captureAnonymousHerds(worldId, out);
    if (!WorldManager::Instance().copyGenerationConfig(out.config)) {
        out.config = {};
        WORLD_MANAGER_WARN("captureWorldSave: no world loaded; generation config left default");
    }
    HarvestRespawn::copyDepletedSaveRecords(out.harvestables);
    std::vector<HarvestRespawn::ScarceAreaRecord> scarce;
    HarvestRespawn::copyScarceAreas(scarce);
    out.scarceCells.reserve(scarce.size());
    for (const HarvestRespawn::ScarceAreaRecord& cell : scarce) {
        ScarceCellSaveRecord record{};
        record.cellX = cell.cellX;
        record.cellY = cell.cellY;
        record.centerX = cell.center.getX();
        record.centerY = cell.center.getY();
        out.scarceCells.push_back(record);
    }
}

void restoreAnonymousHerds(const WorldSaveBlob& blob,
    const std::string& currentWorldId,
    std::vector<EntityHandle>& inOutHandles) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    inOutHandles.reserve(inOutHandles.size() + blob.herds.size());

    for (const AnonymousHerdSaveRecord& record : blob.herds) {
        const std::string_view species = edm.getSpeciesName(record.typeId);
        const std::string_view role = edm.getAnimalRoleName(record.subtypeId);
        if (species.empty() || role.empty()) {
            continue;
        }

        const Vector2D position(record.posX, record.posY);
        EntityHandle handle = edm.createAnimal(position, std::string(species),
            std::string(role));
        if (!handle.isValid()) {
            continue;
        }

        const size_t edmIndex = edm.getIndex(handle);
        if (edmIndex == SIZE_MAX) {
            continue;
        }
        ai.restorePlayerCreatureScore(edmIndex, record.relationScore);
        Behaviors::restoreBreedingCooldown(
            edmIndex, Behaviors::readAnonymousBreedingCooldown(record.reserved));
        inOutHandles.push_back(handle);
    }
}

void tickBreeding(const std::string& worldId, float deltaSeconds) {
    Behaviors::tickBreedingCooldowns(deltaSeconds);

    auto& worldMgr = WorldManager::Instance();
    if (!worldMgr.isWorldPopulated(worldId)) {
        return;
    }

    Behaviors::BirthRequest request{};
    if (!Behaviors::tryCommitBirth(request)) {
        return;
    }
    if (worldMgr.getPopulatedNpcCount(worldId) +
            static_cast<size_t>(request.pupsPerBirth) >
        WorldPopulation::MAX_POPULATED_NPCS_PER_WORLD) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::optional<ActorIdentitySpec> identity;
    if (request.tracked) {
        ActorIdentitySpec spec{};
        spec.id = 0;
        spec.significance = ActorIdentity::SIGNIFICANCE_TRACKED;
        identity = spec;
    }

    size_t kept = 0;
    for (uint8_t i = 0; i < request.pupsPerBirth; ++i) {
        EntityHandle pup = edm.createAnimal(
            request.pose, request.species, request.pupRole, Sex::Unknown, 0xFF, identity);
        if (!pup.isValid()) {
            break;
        }
        if (!worldMgr.appendPopulatedNpc(worldId, pup)) {
            edm.destroyEntity(pup);
            break;
        }
        ++kept;
    }

    if (kept > 0) {
        Behaviors::restoreBreedingCooldown(request.parentA, request.cooldownSeconds);
        Behaviors::restoreBreedingCooldown(request.parentB, request.cooldownSeconds);
    }
}

namespace {

constexpr size_t INVENTORY_SAVE_SLOT_CAP = 20;

void copyInventorySlots(uint32_t inventoryIndex,
    std::vector<InventorySlotSaveRecord>& outSlots) {
    outSlots.clear();
    auto& edm = EntityDataManager::Instance();
    if (!edm.isValidInventoryIndex(inventoryIndex)) {
        return;
    }

    const uint16_t maxSlots = edm.getInventoryData(inventoryIndex).maxSlots;
    const size_t slotCount = std::min(static_cast<size_t>(maxSlots), INVENTORY_SAVE_SLOT_CAP);
    if (slotCount == 0) {
        return;
    }

    std::array<InventorySlotData, INVENTORY_SAVE_SLOT_CAP> liveSlots{};
    const size_t copied = edm.getInventorySlots(inventoryIndex,
        std::span<InventorySlotData>(liveSlots.data(), slotCount));
    outSlots.reserve(copied);
    auto& templates = ResourceTemplateManager::Instance();
    for (size_t i = 0; i < copied; ++i) {
        InventorySlotSaveRecord slot{};
        if (!liveSlots[i].isEmpty()) {
            const ResourcePtr resource =
                templates.getResourceTemplate(liveSlots[i].resourceHandle);
            if (resource) {
                slot.resourceId = resource->getId();
                slot.quantity = liveSlots[i].quantity;
            }
        }
        outSlots.push_back(std::move(slot));
    }
}

void fillRestoredSlots(const std::vector<InventorySlotSaveRecord>& savedSlots,
    std::array<InventorySlotData, INVENTORY_SAVE_SLOT_CAP>& outSlots,
    size_t& outCount) {
    outCount = std::min(savedSlots.size(), INVENTORY_SAVE_SLOT_CAP);
    auto& templates = ResourceTemplateManager::Instance();
    for (size_t i = 0; i < outCount; ++i) {
        outSlots[i] = InventorySlotData{};
        if (savedSlots[i].resourceId.empty() || savedSlots[i].quantity <= 0) {
            continue;
        }
        const VoidLight::ResourceHandle handle =
            templates.getHandleById(savedSlots[i].resourceId);
        if (!handle.isValid()) {
            continue;
        }
        outSlots[i].resourceHandle = handle;
        outSlots[i].quantity = savedSlots[i].quantity;
    }
}

[[nodiscard]] size_t findLiveTrackedActorIndex(uint32_t actorId) {
    auto& edm = EntityDataManager::Instance();
    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    for (size_t i = 0; i < identities.size(); ++i) {
        if (identities[i].id != actorId) {
            continue;
        }
        const size_t edmIndex = owners[i];
        if (!edm.isTrackedActor(edmIndex)) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(edmIndex);
        if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
            continue;
        }
        return edmIndex;
    }
    return SIZE_MAX;
}

} // namespace

void captureInventories(const std::string& worldId, uint32_t playerInventoryIndex,
    InventorySaveBlob& out) {
    out.worldId = worldId;
    out.blockVersion = 1;
    out.hasPlayer = 0;
    out.playerSlots.clear();
    out.records.clear();

    auto& edm = EntityDataManager::Instance();
    if (edm.isValidInventoryIndex(playerInventoryIndex)) {
        out.hasPlayer = 1;
        copyInventorySlots(playerInventoryIndex, out.playerSlots);
    }

    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    out.records.reserve(std::min(identities.size(), static_cast<size_t>(256)));

    for (size_t i = 0; i < identities.size(); ++i) {
        if (out.records.size() >= 256) {
            break;
        }
        const size_t edmIndex = owners[i];
        if (!edm.isTrackedActor(edmIndex)) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(edmIndex);
        if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
            continue;
        }

        const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
        if (!edm.isValidInventoryIndex(character.inventoryIndex)) {
            continue;
        }

        InventoryActorSaveRecord record{};
        record.actorId = identities[i].id;
        copyInventorySlots(character.inventoryIndex, record.slots);
        if (record.slots.empty()) {
            continue;
        }
        out.records.push_back(std::move(record));
    }
}

void restoreTrackedInventories(const InventorySaveBlob& blob,
    const std::string& currentWorldId) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::array<InventorySlotData, INVENTORY_SAVE_SLOT_CAP> restored{};
    for (const InventoryActorSaveRecord& record : blob.records) {
        const size_t edmIndex = findLiveTrackedActorIndex(record.actorId);
        if (edmIndex == SIZE_MAX) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
            continue;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
        size_t slotCount = 0;
        fillRestoredSlots(record.slots, restored, slotCount);
        if (slotCount == 0) {
            continue;
        }
        if (!edm.replaceInventorySlots(character.inventoryIndex,
                std::span<const InventorySlotData>(restored.data(), slotCount))) {
            continue;
        }
    }
}

void restorePlayerInventory(const InventorySaveBlob& blob,
    const std::string& currentWorldId, uint32_t playerInventoryIndex) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId || blob.hasPlayer == 0) {
        return;
    }

    std::array<InventorySlotData, INVENTORY_SAVE_SLOT_CAP> restored{};
    size_t slotCount = 0;
    fillRestoredSlots(blob.playerSlots, restored, slotCount);
    if (slotCount == 0) {
        return;
    }
    if (!EntityDataManager::Instance().replaceInventorySlots(playerInventoryIndex,
            std::span<const InventorySlotData>(restored.data(), slotCount))) {
        return;
    }
}

void captureHealth(const std::string& worldId, HealthSaveBlob& out) {
    out.worldId = worldId;
    out.blockVersion = 1;
    out.hasPlayer = 0;
    out.playerHealth = 0.0f;
    out.records.clear();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const EntityHandle player = ai.getPlayerHandle();
    if (player.isValid() && edm.getIndex(player) != SIZE_MAX) {
        const CharacterData& character = edm.getCharacterData(player);
        if (character.health > 0.0f) {
            out.hasPlayer = 1;
            out.playerHealth = character.health;
        }
    }

    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    out.records.reserve(std::min(identities.size(), static_cast<size_t>(256)));

    for (size_t i = 0; i < identities.size(); ++i) {
        if (out.records.size() >= 256) {
            break;
        }
        const size_t edmIndex = owners[i];
        if (!edm.isTrackedActor(edmIndex)) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(edmIndex);
        if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
            continue;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
        if (character.health <= 0.0f) {
            continue;
        }
        HealthActorSaveRecord record{};
        record.actorId = identities[i].id;
        record.health = character.health;
        out.records.push_back(record);
    }
}

void restoreTrackedHealth(const HealthSaveBlob& blob,
    const std::string& currentWorldId) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    for (const HealthActorSaveRecord& record : blob.records) {
        const size_t edmIndex = findLiveTrackedActorIndex(record.actorId);
        if (edmIndex == SIZE_MAX) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
            continue;
        }
        edm.setCharacterHealth(edm.getHandle(edmIndex), record.health);
    }
}

void restorePlayerHealth(const HealthSaveBlob& blob, EntityHandle playerHandle) {
    if (blob.hasPlayer != 1) {
        return;
    }
    EntityDataManager::Instance().setCharacterHealth(playerHandle, blob.playerHealth);
}

namespace {

[[nodiscard]] MemorySubjectSaveKey encodeMemorySubject(EntityHandle subject,
    EntityHandle playerHandle) {
    MemorySubjectSaveKey key{};
    if (!subject.isValid()) {
        return key;
    }
    if (playerHandle.isValid() && subject == playerHandle) {
        key.kind = static_cast<uint8_t>(MemorySubjectKind::Player);
        return key;
    }

    auto& edm = EntityDataManager::Instance();
    const size_t edmIndex = edm.getIndex(subject);
    if (edmIndex == SIZE_MAX) {
        return key;
    }
    const ActorIdentity* identity = edm.getActorIdentity(edmIndex);
    if (identity == nullptr || identity->id == 0) {
        return key;
    }
    key.kind = static_cast<uint8_t>(MemorySubjectKind::TrackedActor);
    key.actorId = identity->id;
    return key;
}

[[nodiscard]] EntityHandle decodeMemorySubject(const MemorySubjectSaveKey& key,
    EntityHandle playerHandle) {
    if (key.kind == static_cast<uint8_t>(MemorySubjectKind::Player)) {
        return playerHandle;
    }
    if (key.kind != static_cast<uint8_t>(MemorySubjectKind::TrackedActor) ||
        key.actorId == 0) {
        return {};
    }
    const size_t edmIndex = findLiveTrackedActorIndex(key.actorId);
    if (edmIndex == SIZE_MAX) {
        return {};
    }
    return EntityDataManager::Instance().getHandle(edmIndex);
}

void copyMemoryEntryToSave(const MemoryEntry& source, EntityHandle playerHandle,
    MemoryEntrySaveRecord& dest) {
    dest.subject = encodeMemorySubject(source.subject, playerHandle);
    dest.location = source.location;
    dest.timestamp = source.timestamp;
    dest.value = source.value;
    dest.type = static_cast<uint8_t>(source.type);
    dest.importance = source.importance;
    dest.flags = source.flags;
}

void copyMemoryEntryFromSave(const MemoryEntrySaveRecord& source,
    EntityHandle playerHandle, MemoryEntry& dest) {
    dest.subject = decodeMemorySubject(source.subject, playerHandle);
    dest.location = source.location;
    dest.timestamp = source.timestamp;
    dest.value = source.value;
    dest.type = static_cast<MemoryType>(source.type);
    dest.importance = source.importance;
    dest.flags = source.flags;
}

} // namespace

void captureTrackedMemories(const std::string& worldId, TrackedMemorySaveBlob& out) {
    out.worldId = worldId;
    out.blockVersion = 1;
    out.records.clear();

    auto& edm = EntityDataManager::Instance();
    auto& ai = AIManager::Instance();
    const EntityHandle playerHandle = ai.getPlayerHandle();
    const auto identities = edm.actorIdentitySidecar().dense();
    const auto owners = edm.actorIdentitySidecar().owners();
    out.records.reserve(std::min(identities.size(), static_cast<size_t>(256)));

    for (size_t i = 0; i < identities.size(); ++i) {
        if (out.records.size() >= 256) {
            break;
        }
        const size_t edmIndex = owners[i];
        if (!edm.isTrackedActor(edmIndex)) {
            continue;
        }
        const EntityHandle handle = edm.getHandle(edmIndex);
        if (!handle.isValid() || edm.getIndex(handle) != edmIndex) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
            continue;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
        if (character.category != CreatureCategory::NPC) {
            continue;
        }
        if (!edm.hasMemoryData(edmIndex)) {
            continue;
        }

        const NPCMemoryData& memory = edm.getMemoryData(edmIndex);
        TrackedMemorySaveRecord record{};
        record.actorId = identities[i].id;
        record.aggression = memory.emotions.aggression;
        record.fear = memory.emotions.fear;
        record.curiosity = memory.emotions.curiosity;
        record.suspicion = memory.emotions.suspicion;
        record.bravery = memory.personality.bravery;
        record.personalityAggression = memory.personality.aggression;
        record.composure = memory.personality.composure;
        record.loyalty = memory.personality.loyalty;
        record.lastAttacker = encodeMemorySubject(memory.lastAttacker, playerHandle);
        record.lastTarget = encodeMemorySubject(memory.lastTarget, playerHandle);
        record.lastCombatTime = memory.lastCombatTime;
        record.totalDamageReceived = memory.totalDamageReceived;
        record.totalDamageDealt = memory.totalDamageDealt;
        record.combatEncounters = memory.combatEncounters;
        record.memoryCount = memory.memoryCount;
        record.nextInlineSlot = memory.nextInlineSlot;
        for (size_t slot = 0; slot < NPCMemoryData::INLINE_MEMORY_COUNT; ++slot) {
            copyMemoryEntryToSave(memory.memories[slot], playerHandle, record.memories[slot]);
        }
        record.locationCount = memory.locationCount;
        for (size_t slot = 0; slot < NPCMemoryData::INLINE_LOCATION_COUNT; ++slot) {
            record.locationHistory[slot] = memory.locationHistory[slot];
        }
        if (memory.hasOverflow()) {
            const MemoryOverflow* overflow = edm.getMemoryOverflow(edmIndex);
            if (overflow != nullptr) {
                record.overflow.reserve(overflow->extraMemories.size());
                for (const MemoryEntry& entry : overflow->extraMemories) {
                    MemoryEntrySaveRecord saved{};
                    copyMemoryEntryToSave(entry, playerHandle, saved);
                    record.overflow.push_back(saved);
                }
            }
        }
        out.records.push_back(std::move(record));
    }
}

void restoreTrackedMemories(const TrackedMemorySaveBlob& blob,
    const std::string& currentWorldId, EntityHandle playerHandle) {
    if (blob.worldId.empty() || blob.worldId != currentWorldId) {
        return;
    }
    if (!playerHandle.isValid()) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    std::array<MemoryEntry, 6> inlineMemories{};
    std::array<Vector2D, 4> locationHistory{};
    std::vector<MemoryEntry> overflow;
    overflow.reserve(MemoryOverflow::MAX_OVERFLOW_MEMORIES);

    for (const TrackedMemorySaveRecord& record : blob.records) {
        const size_t edmIndex = findLiveTrackedActorIndex(record.actorId);
        if (edmIndex == SIZE_MAX) {
            continue;
        }
        if (!edm.getHotDataByIndex(edmIndex).isAlive()) {
            continue;
        }
        const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
        if (character.category != CreatureCategory::NPC) {
            continue;
        }

        EmotionalState emotions{};
        emotions.aggression = record.aggression;
        emotions.fear = record.fear;
        emotions.curiosity = record.curiosity;
        emotions.suspicion = record.suspicion;
        PersonalityTraits personality{};
        personality.bravery = record.bravery;
        personality.aggression = record.personalityAggression;
        personality.composure = record.composure;
        personality.loyalty = record.loyalty;

        for (size_t slot = 0; slot < inlineMemories.size(); ++slot) {
            copyMemoryEntryFromSave(record.memories[slot], playerHandle, inlineMemories[slot]);
        }
        for (size_t slot = 0; slot < locationHistory.size(); ++slot) {
            locationHistory[slot] = record.locationHistory[slot];
        }
        overflow.clear();
        const size_t overflowCount = std::min(record.overflow.size(),
            MemoryOverflow::MAX_OVERFLOW_MEMORIES);
        for (size_t i = 0; i < overflowCount; ++i) {
            MemoryEntry entry{};
            copyMemoryEntryFromSave(record.overflow[i], playerHandle, entry);
            overflow.push_back(entry);
        }

        edm.restoreMemoryData(edmIndex, emotions, personality,
            decodeMemorySubject(record.lastAttacker, playerHandle),
            decodeMemorySubject(record.lastTarget, playerHandle),
            record.lastCombatTime, record.totalDamageReceived, record.totalDamageDealt,
            record.combatEncounters, inlineMemories, record.memoryCount,
            record.nextInlineSlot, locationHistory, record.locationCount,
            std::span<const MemoryEntry>(overflow.data(), overflow.size()));
    }
}

}
