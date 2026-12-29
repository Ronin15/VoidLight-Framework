/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "managers/SaveGameManager.hpp"
#include "core/Logger.hpp"
#include "entities/Player.hpp"
#include "utils/BinarySerializer.hpp"
#include "utils/FloatBits.hpp"
#include "utils/Vector2D.hpp"
#include "world/HarvestType.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <format>
#include <unordered_set>

// File signature constant
constexpr char SAVE_SIGNATURE[9] = {'F', 'O', 'R', 'G', 'E',
    'S', 'A', 'V', 'E'};
constexpr size_t SAVE_SIGNATURE_SIZE = sizeof(SAVE_SIGNATURE);
constexpr uint32_t MAX_TRACKED_ACTOR_SAVE_RECORDS = 256;
constexpr uint8_t MAX_TRACKED_ACTOR_NAME_LENGTH = 32;
constexpr uint32_t MAX_HARVESTABLE_SAVE_RECORDS = 65536;
constexpr uint32_t MAX_SCARCE_SAVE_RECORDS = 4096;
constexpr uint32_t MAX_HERD_SAVE_RECORDS = 256;
constexpr uint32_t WORLD_BLOCK_VERSION = 1;
constexpr uint32_t HERD_RECORD_VERSION = 1;
constexpr uint32_t MIN_HARVEST_RESOURCE_ID_LENGTH = 1;
constexpr uint32_t MAX_HARVEST_RESOURCE_ID_LENGTH = 64;
constexpr uint32_t MAX_INVENTORY_SAVE_RECORDS = 256;
constexpr uint16_t MIN_INVENTORY_SLOT_COUNT = 1;
constexpr uint16_t MAX_INVENTORY_SLOT_COUNT = 20;
constexpr uint32_t INVENTORY_BLOCK_VERSION = 1;
constexpr uint32_t MIN_INVENTORY_RESOURCE_ID_LENGTH = 1;
constexpr uint32_t MAX_INVENTORY_RESOURCE_ID_LENGTH = 64;
constexpr uint32_t SESSION_BLOCK_VERSION = 1;
constexpr uint32_t HEALTH_BLOCK_VERSION = 1;
constexpr uint32_t STANCE_BLOCK_VERSION = 1;
constexpr uint32_t MAX_HEALTH_SAVE_RECORDS = 256;
constexpr uint8_t STANCE_TABLE_SIZE = 16;
constexpr uint8_t MAX_WEATHER_TYPE = 6;
constexpr uint8_t MAX_SEASON_VALUE = 3;
constexpr uint8_t MAX_FACTION_STANCE = 2;
constexpr uint32_t SAVE_WRITER_VERSION = 10;
constexpr uint32_t MEMORY_BLOCK_VERSION = 1;
constexpr uint32_t MAX_MEMORY_SAVE_RECORDS = 256;
constexpr uint32_t MAX_MEMORY_OVERFLOW_SAVE = 50;
constexpr uint8_t MAX_MEMORY_INLINE_SAVE = 6;
constexpr uint8_t MAX_MEMORY_LOCATION_SAVE = 4;
constexpr uint8_t MAX_MEMORY_SUBJECT_KIND = 2;
constexpr uint8_t MEMORY_TYPE_COUNT = 10;
constexpr uint8_t MEMORY_ENTRY_FLAG_VALID = 0x01;

[[nodiscard]] bool inventorySlotIsValid(const InventorySlotSaveRecord& slot) {
    if (slot.resourceId.empty()) {
        return slot.quantity == 0;
    }
    if (slot.resourceId.size() < MIN_INVENTORY_RESOURCE_ID_LENGTH ||
        slot.resourceId.size() > MAX_INVENTORY_RESOURCE_ID_LENGTH) {
        return false;
    }
    return slot.quantity > 0;
}

[[nodiscard]] bool inventorySlotsAreValid(const std::vector<InventorySlotSaveRecord>& slots) {
    if (slots.size() < MIN_INVENTORY_SLOT_COUNT ||
        slots.size() > MAX_INVENTORY_SLOT_COUNT) {
        return false;
    }
    for (const InventorySlotSaveRecord& slot : slots) {
        if (!inventorySlotIsValid(slot)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool remainingRespawnIsValid(float remaining) {
    return VoidLight::isFiniteFloat(remaining) && remaining >= 0.0f;
}

[[nodiscard]] bool sessionBlobIsValid(const SessionSaveBlob& session) {
    if (session.blockVersion != SESSION_BLOCK_VERSION) {
        return false;
    }
    if (!VoidLight::isFiniteFloat(session.hour) || session.hour < 0.0f || session.hour >= 24.0f) {
        return false;
    }
    if (session.day < 1) {
        return false;
    }
    if (!VoidLight::isFiniteFloat(session.totalGameSeconds) || session.totalGameSeconds < 0.0f) {
        return false;
    }
    if (session.season > MAX_SEASON_VALUE) {
        return false;
    }
    return session.weather <= MAX_WEATHER_TYPE;
}

[[nodiscard]] bool healthValueIsValid(float health) {
    return VoidLight::isFiniteFloat(health) && health > 0.0f;
}

[[nodiscard]] bool healthBlobIsValid(const HealthSaveBlob& health) {
    if (health.blockVersion != HEALTH_BLOCK_VERSION) {
        return false;
    }
    if (health.hasPlayer != 0 && health.hasPlayer != 1) {
        return false;
    }
    if (health.hasPlayer == 1 && !healthValueIsValid(health.playerHealth)) {
        return false;
    }
    if (health.records.size() > MAX_HEALTH_SAVE_RECORDS) {
        return false;
    }
    std::unordered_set<uint32_t> seenIds;
    seenIds.reserve(health.records.size());
    for (const HealthActorSaveRecord& record : health.records) {
        if (record.actorId == 0 || !healthValueIsValid(record.health)) {
            return false;
        }
        if (!seenIds.insert(record.actorId).second) {
            return false;
        }
    }
    return true;
}

namespace {

[[nodiscard]] bool unitIntervalIsValid(float value) {
    return VoidLight::isFiniteFloat(value) && value >= 0.0f && value <= 1.0f;
}

[[nodiscard]] bool memorySubjectKeyIsValid(const MemorySubjectSaveKey& key) {
    if (key.kind > MAX_MEMORY_SUBJECT_KIND) {
        return false;
    }
    if (key.kind == static_cast<uint8_t>(MemorySubjectKind::TrackedActor) &&
        key.actorId == 0) {
        return false;
    }
    return true;
}

[[nodiscard]] bool memoryEntryIsValid(const MemoryEntrySaveRecord& entry) {
    if (!memorySubjectKeyIsValid(entry.subject)) {
        return false;
    }
    if (!VoidLight::isFiniteFloat(entry.location.getX()) ||
        !VoidLight::isFiniteFloat(entry.location.getY()) ||
        !VoidLight::isFiniteFloat(entry.timestamp) ||
        !VoidLight::isFiniteFloat(entry.value)) {
        return false;
    }
    return entry.type < MEMORY_TYPE_COUNT;
}

[[nodiscard]] bool memoryRecordIsValid(const TrackedMemorySaveRecord& record) {
    if (record.actorId == 0) {
        return false;
    }
    if (!unitIntervalIsValid(record.aggression) || !unitIntervalIsValid(record.fear) ||
        !unitIntervalIsValid(record.curiosity) || !unitIntervalIsValid(record.suspicion) ||
        !unitIntervalIsValid(record.bravery) ||
        !unitIntervalIsValid(record.personalityAggression) ||
        !unitIntervalIsValid(record.composure) || !unitIntervalIsValid(record.loyalty)) {
        return false;
    }
    if (!memorySubjectKeyIsValid(record.lastAttacker) ||
        !memorySubjectKeyIsValid(record.lastTarget)) {
        return false;
    }
    if (!VoidLight::isFiniteFloat(record.lastCombatTime) ||
        !VoidLight::isFiniteFloat(record.totalDamageReceived) ||
        !VoidLight::isFiniteFloat(record.totalDamageDealt)) {
        return false;
    }
    if (record.nextInlineSlot >= MAX_MEMORY_INLINE_SAVE) {
        return false;
    }
    if (record.locationCount > MAX_MEMORY_LOCATION_SAVE) {
        return false;
    }
    if (record.overflow.size() > MAX_MEMORY_OVERFLOW_SAVE) {
        return false;
    }
    for (const MemoryEntrySaveRecord& entry : record.memories) {
        if ((entry.flags & MEMORY_ENTRY_FLAG_VALID) != 0 && !memoryEntryIsValid(entry)) {
            return false;
        }
        if ((entry.flags & MEMORY_ENTRY_FLAG_VALID) == 0 &&
            !memorySubjectKeyIsValid(entry.subject)) {
            return false;
        }
    }
    for (uint16_t i = 0; i < record.locationCount; ++i) {
        if (!VoidLight::isFiniteFloat(record.locationHistory[i].getX()) ||
            !VoidLight::isFiniteFloat(record.locationHistory[i].getY())) {
            return false;
        }
    }
    for (const MemoryEntrySaveRecord& entry : record.overflow) {
        if (!memoryEntryIsValid(entry)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool memoryBlobIsValid(const TrackedMemorySaveBlob& memories) {
    if (memories.blockVersion != MEMORY_BLOCK_VERSION) {
        return false;
    }
    if (memories.records.size() > MAX_MEMORY_SAVE_RECORDS) {
        return false;
    }
    std::unordered_set<uint32_t> seenIds;
    seenIds.reserve(memories.records.size());
    for (const TrackedMemorySaveRecord& record : memories.records) {
        if (!memoryRecordIsValid(record)) {
            return false;
        }
        if (!seenIds.insert(record.actorId).second) {
            return false;
        }
    }
    return true;
}

bool writeMemorySubjectKey(BinarySerial::Writer& writer, const MemorySubjectSaveKey& key) {
    return writer.write(key.kind) && writer.write(key.actorId);
}

bool readMemorySubjectKey(BinarySerial::Reader& reader, MemorySubjectSaveKey& key) {
    return reader.read(key.kind) && reader.read(key.actorId);
}

bool writeMemoryEntry(BinarySerial::Writer& writer, const MemoryEntrySaveRecord& entry) {
    return writeMemorySubjectKey(writer, entry.subject) &&
        writer.writeSerializable(entry.location) && writer.write(entry.timestamp) &&
        writer.write(entry.value) && writer.write(entry.type) &&
        writer.write(entry.importance) && writer.write(entry.flags);
}

bool readMemoryEntry(BinarySerial::Reader& reader, MemoryEntrySaveRecord& entry) {
    return readMemorySubjectKey(reader, entry.subject) &&
        reader.readSerializable(entry.location) && reader.read(entry.timestamp) &&
        reader.read(entry.value) && reader.read(entry.type) &&
        reader.read(entry.importance) && reader.read(entry.flags);
}

} // namespace

[[nodiscard]] bool stanceBlobIsValid(const StanceSaveBlob& stance) {
    if (stance.blockVersion != STANCE_BLOCK_VERSION ||
        stance.stanceCount != STANCE_TABLE_SIZE) {
        return false;
    }
    for (uint8_t fromFaction = 0; fromFaction < STANCE_TABLE_SIZE; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < STANCE_TABLE_SIZE; ++towardFaction) {
            const uint8_t cell = stance.cells[fromFaction][towardFaction];
            if (cell > MAX_FACTION_STANCE) {
                return false;
            }
            if (fromFaction == towardFaction && cell != 0) {
                return false;
            }
            const StanceRecoverySaveCell& recovery =
                stance.recovery[fromFaction][towardFaction];
            if (!VoidLight::isFiniteFloat(recovery.lastDisturbGameTime)) {
                return false;
            }
            if (recovery.armed != 0 && recovery.armed != 1) {
                return false;
            }
        }
    }
    return true;
}

bool SaveGameManager::init() {
    if (m_isInitialized) {
        SAVEGAME_WARN("SaveGameManager already initialized");
        return true;
    }

    SAVEGAME_INFO("Initializing SaveGameManager");

    // Base directory (res/) assumed to exist as part of game resources
    // SaveGameManager only manages the game_saves subdirectory
    std::filesystem::path savePath = std::filesystem::path(m_saveDirectory) / "game_saves";

    try {
        if (!std::filesystem::exists(savePath)) {
            if (!std::filesystem::create_directory(savePath)) {
                SAVEGAME_ERROR("Failed to create game_saves directory");
                return false;
            }
            SAVEGAME_INFO("Created game_saves directory");
        }
    } catch (const std::exception& e) {
        SAVEGAME_ERROR(std::format("Error creating save directory: {}", e.what()));
        return false;
    }

    m_isInitialized = true;
    SAVEGAME_INFO("SaveGameManager initialized successfully");
    return true;
}

bool SaveGameManager::save(const std::string& saveFileName, const Player& player) {
    return save(saveFileName, player, DiscoverySaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery) {
    return save(saveFileName, player, discovery, PlayerStandingSaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing) {
    return save(saveFileName, player, discovery, standing, TrackedActorSaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors) {
    return save(saveFileName, player, discovery, standing, actors, WorldSaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors,
    const WorldSaveBlob& world) {
    return save(saveFileName, player, discovery, standing, actors, world,
        InventorySaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors,
    const WorldSaveBlob& world, const InventorySaveBlob& inventories) {
    return save(saveFileName, player, discovery, standing, actors, world, inventories,
        SessionSaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors,
    const WorldSaveBlob& world, const InventorySaveBlob& inventories,
    const SessionSaveBlob& session) {
    return save(saveFileName, player, discovery, standing, actors, world, inventories,
        session, HealthSaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors,
    const WorldSaveBlob& world, const InventorySaveBlob& inventories,
    const SessionSaveBlob& session, const HealthSaveBlob& health) {
    return save(saveFileName, player, discovery, standing, actors, world, inventories,
        session, health, StanceSaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors,
    const WorldSaveBlob& world, const InventorySaveBlob& inventories,
    const SessionSaveBlob& session, const HealthSaveBlob& health,
    const StanceSaveBlob& stance) {
    return save(saveFileName, player, discovery, standing, actors, world, inventories,
        session, health, stance, TrackedMemorySaveBlob{});
}

bool SaveGameManager::save(const std::string& saveFileName,
    const Player& player, const DiscoverySaveBlob& discovery,
    const PlayerStandingSaveBlob& standing, const TrackedActorSaveBlob& actors,
    const WorldSaveBlob& world, const InventorySaveBlob& inventories,
    const SessionSaveBlob& session, const HealthSaveBlob& health,
    const StanceSaveBlob& stance, const TrackedMemorySaveBlob& memories) {
    if (discovery.bytes.size() > 65536) {
        SAVEGAME_ERROR("Discovery blob exceeds 65536 bytes");
        return false;
    }

    // No need for null check with references - they're always valid

    // Ensure the game_saves subdirectory exists
    if (!ensureSaveDirectoryExists()) {
        SAVEGAME_ERROR("Failed to ensure save directory exists!");
        return false;
    }

    try {
        // Create full path for the save file
        std::string fullPath = getFullSavePath(saveFileName);

        // Make sure parent directory exists once more
        std::filesystem::path filePath(fullPath);
        std::filesystem::path parentPath = filePath.parent_path();
        if (!std::filesystem::exists(parentPath)) {
            // Create parent directory if it doesn't exist
            std::filesystem::create_directories(parentPath);
        }

        // Open binary file for writing
        std::ofstream file(fullPath, std::ios::binary | std::ios::out);
        if (!file.is_open()) {
            SAVEGAME_ERROR(std::format("Could not open file {} for writing!", fullPath));
            SAVEGAME_DEBUG(std::format("Parent directory {} exists: {}",
                parentPath.string(), (std::filesystem::exists(parentPath) ? "yes" : "no")));
            return false;
        }
        SAVEGAME_DEBUG(std::format("Opened file for writing: {}", fullPath));

        // We'll write the header at the end once we know the data size
        // For now, just skip past where the header will be
        file.seekp(sizeof(SaveGameHeader));

        // Start of data section - track position to calculate data size
        std::streampos dataStart = file.tellp();

        // Write player data using BinarySerializer
        BinarySerial::Writer writer(file);

        // Write position
        if (!writer.writeSerializable(player.getPosition())) {
            SAVEGAME_ERROR("Failed to write player position");
            file.close();
            return false;
        }

        // Write textureID
        if (!writer.writeString(player.getTextureID())) {
            SAVEGAME_ERROR("Failed to write player textureID");
            file.close();
            return false;
        }

        // Write current state
        if (!writer.writeString(player.getCurrentStateName())) {
            SAVEGAME_ERROR("Failed to write player state");
            file.close();
            return false;
        }

        // Write current level (this would come from your game state)
        if (!writer.writeString(
                "current_level_id")) { // Replace with actual level ID
            SAVEGAME_ERROR("Failed to write level ID");
            file.close();
            return false;
        }

        if (!writer.writeString(discovery.worldId)) {
            SAVEGAME_ERROR("Failed to write discovery world id");
            file.close();
            return false;
        }
        if (!writer.write(discovery.chunksX) || !writer.write(discovery.chunksY)) {
            SAVEGAME_ERROR("Failed to write discovery dimensions");
            file.close();
            return false;
        }
        const uint32_t byteCount = static_cast<uint32_t>(discovery.bytes.size());
        if (!writer.write(byteCount)) {
            SAVEGAME_ERROR("Failed to write discovery byte count");
            file.close();
            return false;
        }
        if (byteCount > 0) {
            file.write(reinterpret_cast<const char*>(discovery.bytes.data()),
                static_cast<std::streamsize>(byteCount));
            if (!file.good()) {
                SAVEGAME_ERROR("Failed to write discovery bytes");
                file.close();
                return false;
            }
        }

        if (!writer.writeString(standing.worldId)) {
            SAVEGAME_ERROR("Failed to write standing world id");
            file.close();
            return false;
        }
        const uint8_t scoreCount =
            static_cast<uint8_t>(standing.scores.size());
        if (scoreCount != 16) {
            SAVEGAME_ERROR(std::format("Standing score count must be 16, got {}",
                scoreCount));
            file.close();
            return false;
        }
        if (!writer.write(scoreCount)) {
            SAVEGAME_ERROR("Failed to write standing score count");
            file.close();
            return false;
        }
        for (int8_t score : standing.scores) {
            if (!writer.write(score)) {
                SAVEGAME_ERROR("Failed to write standing scores");
                file.close();
                return false;
            }
        }

        if (actors.records.size() > MAX_TRACKED_ACTOR_SAVE_RECORDS) {
            SAVEGAME_ERROR(std::format("Actor record count exceeds {}, got {}",
                MAX_TRACKED_ACTOR_SAVE_RECORDS, actors.records.size()));
            file.close();
            return false;
        }
        std::unordered_set<uint32_t> seenIds;
        seenIds.reserve(actors.records.size());
        for (const TrackedActorSaveRecord& record : actors.records) {
            if (record.id == 0) {
                SAVEGAME_ERROR("Actor record id must be nonzero");
                file.close();
                return false;
            }
            if (record.nameLength > MAX_TRACKED_ACTOR_NAME_LENGTH) {
                SAVEGAME_ERROR(std::format("Actor name length exceeds {}, got {}",
                    MAX_TRACKED_ACTOR_NAME_LENGTH, record.nameLength));
                file.close();
                return false;
            }
            if (record.hasNeed != 0 && record.hasNeed != 1) {
                SAVEGAME_ERROR(std::format("Actor hasNeed must be 0 or 1, got {}",
                    record.hasNeed));
                file.close();
                return false;
            }
            if (record.dead != 0 && record.dead != 1) {
                SAVEGAME_ERROR(std::format("Actor dead must be 0 or 1, got {}",
                    record.dead));
                file.close();
                return false;
            }
            if (!VoidLight::isFiniteFloat(record.breedingCooldown) ||
                record.breedingCooldown < 0.0f) {
                SAVEGAME_ERROR("Actor breeding cooldown must be finite and >= 0");
                file.close();
                return false;
            }
            if (!seenIds.insert(record.id).second) {
                SAVEGAME_ERROR(std::format("Duplicate actor id {}", record.id));
                file.close();
                return false;
            }
        }

        if (!writer.writeString(actors.worldId)) {
            SAVEGAME_ERROR("Failed to write actor world id");
            file.close();
            return false;
        }
        const uint32_t recordCount = static_cast<uint32_t>(actors.records.size());
        if (!writer.write(recordCount)) {
            SAVEGAME_ERROR("Failed to write actor record count");
            file.close();
            return false;
        }
        for (const TrackedActorSaveRecord& record : actors.records) {
            if (!writer.write(record.id) || !writer.write(record.nameLength)) {
                SAVEGAME_ERROR("Failed to write actor identity");
                file.close();
                return false;
            }
            if (record.nameLength > 0) {
                file.write(record.name.data(),
                    static_cast<std::streamsize>(record.nameLength));
                if (!file.good()) {
                    SAVEGAME_ERROR("Failed to write actor name");
                    file.close();
                    return false;
                }
            }
            if (!writer.write(record.category) || !writer.write(record.typeId) ||
                !writer.write(record.subtypeId) || !writer.write(record.faction) ||
                !writer.write(record.posX) || !writer.write(record.posY) ||
                !writer.write(record.relationScore) || !writer.write(record.hasNeed)) {
                SAVEGAME_ERROR("Failed to write actor record");
                file.close();
                return false;
            }
            if (record.hasNeed == 1 && !writer.write(record.needPressure)) {
                SAVEGAME_ERROR("Failed to write actor need pressure");
                file.close();
                return false;
            }
            if (!writer.write(record.dead)) {
                SAVEGAME_ERROR("Failed to write actor dead bit");
                file.close();
                return false;
            }
            if (!writer.write(record.breedingCooldown)) {
                SAVEGAME_ERROR("Failed to write actor breeding cooldown");
                file.close();
                return false;
            }
        }

        if (world.harvestables.size() > MAX_HARVESTABLE_SAVE_RECORDS) {
            SAVEGAME_ERROR(std::format("Harvestable record count exceeds {}, got {}",
                MAX_HARVESTABLE_SAVE_RECORDS, world.harvestables.size()));
            file.close();
            return false;
        }
        if (world.scarceCells.size() > MAX_SCARCE_SAVE_RECORDS) {
            SAVEGAME_ERROR(std::format("Scarce cell count exceeds {}, got {}",
                MAX_SCARCE_SAVE_RECORDS, world.scarceCells.size()));
            file.close();
            return false;
        }
        if (world.herds.size() > MAX_HERD_SAVE_RECORDS) {
            SAVEGAME_ERROR(std::format("Herd record count exceeds {}, got {}",
                MAX_HERD_SAVE_RECORDS, world.herds.size()));
            file.close();
            return false;
        }
        if (!world.worldId.empty()) {
            if (world.blockVersion != WORLD_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("World block version must be {}, got {}",
                    WORLD_BLOCK_VERSION, world.blockVersion));
                file.close();
                return false;
            }
            if (world.herdRecordVersion != HERD_RECORD_VERSION) {
                SAVEGAME_ERROR(std::format("Herd record version must be {}, got {}",
                    HERD_RECORD_VERSION, world.herdRecordVersion));
                file.close();
                return false;
            }
            if (world.config.width <= 0 || world.config.height <= 0) {
                SAVEGAME_ERROR("World width and height must be positive");
                file.close();
                return false;
            }
        }
        for (const HarvestableDepletionSaveRecord& record : world.harvestables) {
            if (record.harvestType >= static_cast<uint8_t>(VoidLight::HarvestType::COUNT)) {
                SAVEGAME_ERROR(std::format("Unknown harvest type {}", record.harvestType));
                file.close();
                return false;
            }
            if (record.resourceId.size() < MIN_HARVEST_RESOURCE_ID_LENGTH ||
                record.resourceId.size() > MAX_HARVEST_RESOURCE_ID_LENGTH) {
                SAVEGAME_ERROR(std::format("Harvest resource id length must be {}-{}, got {}",
                    MIN_HARVEST_RESOURCE_ID_LENGTH, MAX_HARVEST_RESOURCE_ID_LENGTH,
                    record.resourceId.size()));
                file.close();
                return false;
            }
            if (!remainingRespawnIsValid(record.remainingRespawn)) {
                SAVEGAME_ERROR("Harvest remaining respawn must be finite and >= 0");
                file.close();
                return false;
            }
        }

        if (!writer.writeString(world.worldId)) {
            SAVEGAME_ERROR("Failed to write world id");
            file.close();
            return false;
        }
        const uint32_t blockVersion =
            world.worldId.empty() ? WORLD_BLOCK_VERSION : world.blockVersion;
        if (!writer.write(blockVersion)) {
            SAVEGAME_ERROR("Failed to write world block version");
            file.close();
            return false;
        }
        const int32_t width = static_cast<int32_t>(world.config.width);
        const int32_t height = static_cast<int32_t>(world.config.height);
        const int32_t seed = static_cast<int32_t>(world.config.seed);
        if (!writer.write(width) || !writer.write(height) || !writer.write(seed) ||
            !writer.write(world.config.elevationFrequency) ||
            !writer.write(world.config.humidityFrequency) ||
            !writer.write(world.config.waterLevel) ||
            !writer.write(world.config.mountainLevel)) {
            SAVEGAME_ERROR("Failed to write world generation config");
            file.close();
            return false;
        }
        const uint8_t populate = world.config.populate ? 1 : 0;
        if (!writer.write(populate)) {
            SAVEGAME_ERROR("Failed to write world populate flag");
            file.close();
            return false;
        }
        const uint32_t harvestableCount =
            static_cast<uint32_t>(world.harvestables.size());
        if (!writer.write(harvestableCount)) {
            SAVEGAME_ERROR("Failed to write harvestable record count");
            file.close();
            return false;
        }
        for (const HarvestableDepletionSaveRecord& record : world.harvestables) {
            if (!writer.write(record.tileX) || !writer.write(record.tileY) ||
                !writer.write(record.harvestType) ||
                !writer.writeString(record.resourceId) ||
                !writer.write(record.remainingRespawn)) {
                SAVEGAME_ERROR("Failed to write harvestable record");
                file.close();
                return false;
            }
        }
        const uint32_t scarceCount = static_cast<uint32_t>(world.scarceCells.size());
        if (!writer.write(scarceCount)) {
            SAVEGAME_ERROR("Failed to write scarce cell count");
            file.close();
            return false;
        }
        for (const ScarceCellSaveRecord& cell : world.scarceCells) {
            if (!writer.write(cell.cellX) || !writer.write(cell.cellY) ||
                !writer.write(cell.centerX) || !writer.write(cell.centerY)) {
                SAVEGAME_ERROR("Failed to write scarce cell");
                file.close();
                return false;
            }
        }
        const uint32_t herdRecordVersion =
            world.worldId.empty() ? HERD_RECORD_VERSION : world.herdRecordVersion;
        if (!writer.write(herdRecordVersion)) {
            SAVEGAME_ERROR("Failed to write herd record version");
            file.close();
            return false;
        }
        const uint32_t herdCount = static_cast<uint32_t>(world.herds.size());
        if (!writer.write(herdCount)) {
            SAVEGAME_ERROR("Failed to write herd record count");
            file.close();
            return false;
        }
        for (const AnonymousHerdSaveRecord& record : world.herds) {
            if (!writer.write(record.typeId) || !writer.write(record.subtypeId) ||
                !writer.write(record.posX) || !writer.write(record.posY) ||
                !writer.write(record.relationScore)) {
                SAVEGAME_ERROR("Failed to write herd record");
                file.close();
                return false;
            }
            for (uint8_t reserved : record.reserved) {
                if (!writer.write(reserved)) {
                    SAVEGAME_ERROR("Failed to write herd reserved bytes");
                    file.close();
                    return false;
                }
            }
        }

        const bool emptyInventory = inventories.worldId.empty();
        if (!emptyInventory) {
            if (inventories.blockVersion != INVENTORY_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Inventory block version must be {}, got {}",
                    INVENTORY_BLOCK_VERSION, inventories.blockVersion));
                file.close();
                return false;
            }
            if (inventories.hasPlayer != 0 && inventories.hasPlayer != 1) {
                SAVEGAME_ERROR(std::format("Inventory hasPlayer must be 0 or 1, got {}",
                    inventories.hasPlayer));
                file.close();
                return false;
            }
            if (inventories.hasPlayer == 1 &&
                !inventorySlotsAreValid(inventories.playerSlots)) {
                SAVEGAME_ERROR("Player inventory slots are invalid");
                file.close();
                return false;
            }
            if (inventories.records.size() > MAX_INVENTORY_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Inventory record count exceeds {}, got {}",
                    MAX_INVENTORY_SAVE_RECORDS, inventories.records.size()));
                file.close();
                return false;
            }
            std::unordered_set<uint32_t> seenInventoryIds;
            seenInventoryIds.reserve(inventories.records.size());
            for (const InventoryActorSaveRecord& record : inventories.records) {
                if (record.actorId == 0) {
                    SAVEGAME_ERROR("Inventory actor id must be nonzero");
                    file.close();
                    return false;
                }
                if (!inventorySlotsAreValid(record.slots)) {
                    SAVEGAME_ERROR(std::format("Inventory slots for actor {} are invalid",
                        record.actorId));
                    file.close();
                    return false;
                }
                if (!seenInventoryIds.insert(record.actorId).second) {
                    SAVEGAME_ERROR(std::format("Duplicate inventory actor id {}",
                        record.actorId));
                    file.close();
                    return false;
                }
            }
        }

        if (!writer.writeString(inventories.worldId)) {
            SAVEGAME_ERROR("Failed to write inventory world id");
            file.close();
            return false;
        }
        const uint32_t inventoryBlockVersion =
            emptyInventory ? INVENTORY_BLOCK_VERSION : inventories.blockVersion;
        if (!writer.write(inventoryBlockVersion)) {
            SAVEGAME_ERROR("Failed to write inventory block version");
            file.close();
            return false;
        }
        const uint8_t hasPlayer = emptyInventory ? 0 : inventories.hasPlayer;
        if (!writer.write(hasPlayer)) {
            SAVEGAME_ERROR("Failed to write inventory hasPlayer");
            file.close();
            return false;
        }
        if (hasPlayer == 1) {
            const uint16_t playerSlotCount =
                static_cast<uint16_t>(inventories.playerSlots.size());
            if (!writer.write(playerSlotCount)) {
                SAVEGAME_ERROR("Failed to write player inventory slot count");
                file.close();
                return false;
            }
            for (const InventorySlotSaveRecord& slot : inventories.playerSlots) {
                if (!writer.writeString(slot.resourceId) || !writer.write(slot.quantity)) {
                    SAVEGAME_ERROR("Failed to write player inventory slot");
                    file.close();
                    return false;
                }
            }
        }
        const uint32_t inventoryRecordCount = emptyInventory
            ? 0
            : static_cast<uint32_t>(inventories.records.size());
        if (!writer.write(inventoryRecordCount)) {
            SAVEGAME_ERROR("Failed to write inventory record count");
            file.close();
            return false;
        }
        if (!emptyInventory) {
            for (const InventoryActorSaveRecord& record : inventories.records) {
                if (!writer.write(record.actorId)) {
                    SAVEGAME_ERROR("Failed to write inventory actor id");
                    file.close();
                    return false;
                }
                const uint16_t slotCount = static_cast<uint16_t>(record.slots.size());
                if (!writer.write(slotCount)) {
                    SAVEGAME_ERROR("Failed to write inventory slot count");
                    file.close();
                    return false;
                }
                for (const InventorySlotSaveRecord& slot : record.slots) {
                    if (!writer.writeString(slot.resourceId) ||
                        !writer.write(slot.quantity)) {
                        SAVEGAME_ERROR("Failed to write inventory slot");
                        file.close();
                        return false;
                    }
                }
            }
        }

        const bool emptySession = session.worldId.empty();
        if (!emptySession && !sessionBlobIsValid(session)) {
            SAVEGAME_ERROR("Session blob is invalid");
            file.close();
            return false;
        }
        if (!writer.writeString(session.worldId)) {
            SAVEGAME_ERROR("Failed to write session world id");
            file.close();
            return false;
        }
        const uint32_t sessionBlockVersion = SESSION_BLOCK_VERSION;
        const float sessionHour = emptySession ? 0.0f : session.hour;
        const int32_t sessionDay = emptySession ? 0 : session.day;
        const float sessionTotal = emptySession ? 0.0f : session.totalGameSeconds;
        const uint8_t sessionSeason = emptySession ? 0 : session.season;
        const uint8_t sessionWeather = emptySession ? 0 : session.weather;
        if (!writer.write(sessionBlockVersion) || !writer.write(sessionHour) ||
            !writer.write(sessionDay) || !writer.write(sessionTotal) ||
            !writer.write(sessionSeason) || !writer.write(sessionWeather)) {
            SAVEGAME_ERROR("Failed to write session tail");
            file.close();
            return false;
        }

        const bool emptyHealth = health.worldId.empty();
        if (!emptyHealth && !healthBlobIsValid(health)) {
            SAVEGAME_ERROR("Health blob is invalid");
            file.close();
            return false;
        }
        if (!writer.writeString(health.worldId)) {
            SAVEGAME_ERROR("Failed to write health world id");
            file.close();
            return false;
        }
        const uint32_t healthBlockVersion = HEALTH_BLOCK_VERSION;
        const uint8_t healthHasPlayer = emptyHealth ? 0 : health.hasPlayer;
        if (!writer.write(healthBlockVersion) || !writer.write(healthHasPlayer)) {
            SAVEGAME_ERROR("Failed to write health header");
            file.close();
            return false;
        }
        if (healthHasPlayer == 1) {
            if (!writer.write(health.playerHealth)) {
                SAVEGAME_ERROR("Failed to write player health");
                file.close();
                return false;
            }
        }
        const uint32_t healthRecordCount = emptyHealth
            ? 0
            : static_cast<uint32_t>(health.records.size());
        if (!writer.write(healthRecordCount)) {
            SAVEGAME_ERROR("Failed to write health record count");
            file.close();
            return false;
        }
        if (!emptyHealth) {
            for (const HealthActorSaveRecord& record : health.records) {
                if (!writer.write(record.actorId) || !writer.write(record.health)) {
                    SAVEGAME_ERROR("Failed to write health record");
                    file.close();
                    return false;
                }
            }
        }

        const bool emptyStance = stance.worldId.empty();
        if (!emptyStance && !stanceBlobIsValid(stance)) {
            SAVEGAME_ERROR("Stance blob is invalid");
            file.close();
            return false;
        }
        if (!writer.writeString(stance.worldId)) {
            SAVEGAME_ERROR("Failed to write stance world id");
            file.close();
            return false;
        }
        const uint32_t stanceBlockVersion = STANCE_BLOCK_VERSION;
        const uint8_t stanceCount = STANCE_TABLE_SIZE;
        if (!writer.write(stanceBlockVersion) || !writer.write(stanceCount)) {
            SAVEGAME_ERROR("Failed to write stance header");
            file.close();
            return false;
        }
        for (uint8_t fromFaction = 0; fromFaction < STANCE_TABLE_SIZE; ++fromFaction) {
            for (uint8_t towardFaction = 0; towardFaction < STANCE_TABLE_SIZE; ++towardFaction) {
                const uint8_t cell = emptyStance
                    ? 0
                    : stance.cells[fromFaction][towardFaction];
                if (!writer.write(cell)) {
                    SAVEGAME_ERROR("Failed to write stance cell");
                    file.close();
                    return false;
                }
            }
        }
        for (uint8_t fromFaction = 0; fromFaction < STANCE_TABLE_SIZE; ++fromFaction) {
            for (uint8_t towardFaction = 0; towardFaction < STANCE_TABLE_SIZE; ++towardFaction) {
                const StanceRecoverySaveCell emptyRecovery{};
                const StanceRecoverySaveCell& recovery = emptyStance
                    ? emptyRecovery
                    : stance.recovery[fromFaction][towardFaction];
                if (!writer.write(recovery.lastDisturbGameTime) ||
                    !writer.write(recovery.peaceActs) || !writer.write(recovery.armed)) {
                    SAVEGAME_ERROR("Failed to write stance recovery cell");
                    file.close();
                    return false;
                }
            }
        }

        const bool emptyMemory = memories.worldId.empty();
        if (!emptyMemory && !memoryBlobIsValid(memories)) {
            SAVEGAME_ERROR("Memory blob is invalid");
            file.close();
            return false;
        }
        if (!writer.writeString(memories.worldId)) {
            SAVEGAME_ERROR("Failed to write memory world id");
            file.close();
            return false;
        }
        const uint32_t memoryBlockVersion = MEMORY_BLOCK_VERSION;
        const uint32_t memoryRecordCount = emptyMemory
            ? 0
            : static_cast<uint32_t>(memories.records.size());
        if (!writer.write(memoryBlockVersion) || !writer.write(memoryRecordCount)) {
            SAVEGAME_ERROR("Failed to write memory header");
            file.close();
            return false;
        }
        if (!emptyMemory) {
            for (const TrackedMemorySaveRecord& record : memories.records) {
                if (!writer.write(record.actorId) || !writer.write(record.aggression) ||
                    !writer.write(record.fear) || !writer.write(record.curiosity) ||
                    !writer.write(record.suspicion) || !writer.write(record.bravery) ||
                    !writer.write(record.personalityAggression) ||
                    !writer.write(record.composure) || !writer.write(record.loyalty) ||
                    !writeMemorySubjectKey(writer, record.lastAttacker) ||
                    !writeMemorySubjectKey(writer, record.lastTarget) ||
                    !writer.write(record.lastCombatTime) ||
                    !writer.write(record.totalDamageReceived) ||
                    !writer.write(record.totalDamageDealt) ||
                    !writer.write(record.combatEncounters) ||
                    !writer.write(record.memoryCount) ||
                    !writer.write(record.nextInlineSlot)) {
                    SAVEGAME_ERROR("Failed to write memory record");
                    file.close();
                    return false;
                }
                for (const MemoryEntrySaveRecord& entry : record.memories) {
                    if (!writeMemoryEntry(writer, entry)) {
                        SAVEGAME_ERROR("Failed to write inline memory entry");
                        file.close();
                        return false;
                    }
                }
                if (!writer.write(record.locationCount)) {
                    SAVEGAME_ERROR("Failed to write memory location count");
                    file.close();
                    return false;
                }
                for (const Vector2D& location : record.locationHistory) {
                    if (!writer.writeSerializable(location)) {
                        SAVEGAME_ERROR("Failed to write memory location");
                        file.close();
                        return false;
                    }
                }
                const uint32_t overflowCount =
                    static_cast<uint32_t>(record.overflow.size());
                if (!writer.write(overflowCount)) {
                    SAVEGAME_ERROR("Failed to write memory overflow count");
                    file.close();
                    return false;
                }
                for (const MemoryEntrySaveRecord& entry : record.overflow) {
                    if (!writeMemoryEntry(writer, entry)) {
                        SAVEGAME_ERROR("Failed to write overflow memory entry");
                        file.close();
                        return false;
                    }
                }
            }
        }

        // End of data section - calculate data size
        std::streampos dataEnd = file.tellp();
        uint32_t dataSize = static_cast<uint32_t>(dataEnd - dataStart);

        // Go back and write the header
        file.seekp(0);
        writeHeader(file, dataSize);

        file.close();

        SAVEGAME_INFO(std::format("Save successful: {}", saveFileName));
        return true;
    } catch (const std::exception& e) {
        SAVEGAME_ERROR(std::format("Error saving game: {}", e.what()));
        return false;
    }
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player) {
    return saveToSlot(slotNumber, player, DiscoverySaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery) {
    return saveToSlot(slotNumber, player, discovery, PlayerStandingSaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing) {
    return saveToSlot(slotNumber, player, discovery, standing, TrackedActorSaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors) {
    return saveToSlot(slotNumber, player, discovery, standing, actors, WorldSaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world) {
    return saveToSlot(slotNumber, player, discovery, standing, actors, world,
        InventorySaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories) {
    return saveToSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        SessionSaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session) {
    return saveToSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        session, HealthSaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session,
    const HealthSaveBlob& health) {
    return saveToSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        session, health, StanceSaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session,
    const HealthSaveBlob& health, const StanceSaveBlob& stance) {
    return saveToSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        session, health, stance, TrackedMemorySaveBlob{});
}

bool SaveGameManager::saveToSlot(int slotNumber, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session,
    const HealthSaveBlob& health, const StanceSaveBlob& stance,
    const TrackedMemorySaveBlob& memories) {
    if (slotNumber < 1) {
        SAVEGAME_ERROR(std::format("Invalid slot number: {}", slotNumber));
        return false;
    }

    std::string fileName = getSlotFileName(slotNumber);
    return save(fileName, player, discovery, standing, actors, world, inventories, session,
        health, stance, memories);
}

bool SaveGameManager::load(const std::string& saveFileName, Player& player) const {
    DiscoverySaveBlob ignored;
    return load(saveFileName, player, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery) const {
    PlayerStandingSaveBlob ignored;
    return load(saveFileName, player, discovery, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing) const {
    TrackedActorSaveBlob ignored;
    return load(saveFileName, player, discovery, standing, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors) const {
    WorldSaveBlob ignored;
    return load(saveFileName, player, discovery, standing, actors, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors,
    WorldSaveBlob& world) const {
    InventorySaveBlob ignored;
    return load(saveFileName, player, discovery, standing, actors, world, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors,
    WorldSaveBlob& world, InventorySaveBlob& inventories) const {
    SessionSaveBlob ignored;
    return load(saveFileName, player, discovery, standing, actors, world, inventories,
        ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors,
    WorldSaveBlob& world, InventorySaveBlob& inventories,
    SessionSaveBlob& session) const {
    HealthSaveBlob ignored;
    return load(saveFileName, player, discovery, standing, actors, world, inventories,
        session, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors,
    WorldSaveBlob& world, InventorySaveBlob& inventories,
    SessionSaveBlob& session, HealthSaveBlob& health) const {
    StanceSaveBlob ignored;
    return load(saveFileName, player, discovery, standing, actors, world, inventories,
        session, health, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors,
    WorldSaveBlob& world, InventorySaveBlob& inventories,
    SessionSaveBlob& session, HealthSaveBlob& health, StanceSaveBlob& stance) const {
    TrackedMemorySaveBlob ignored;
    return load(saveFileName, player, discovery, standing, actors, world, inventories,
        session, health, stance, ignored);
}

bool SaveGameManager::load(const std::string& saveFileName,
    Player& player, DiscoverySaveBlob& discovery,
    PlayerStandingSaveBlob& standing, TrackedActorSaveBlob& actors,
    WorldSaveBlob& world, InventorySaveBlob& inventories,
    SessionSaveBlob& session, HealthSaveBlob& health, StanceSaveBlob& stance,
    TrackedMemorySaveBlob& memories) const {
    discovery = DiscoverySaveBlob{};
    standing = PlayerStandingSaveBlob{};
    actors = TrackedActorSaveBlob{};
    world = WorldSaveBlob{};
    inventories = InventorySaveBlob{};
    session = SessionSaveBlob{};
    health = HealthSaveBlob{};
    stance = StanceSaveBlob{};
    memories = TrackedMemorySaveBlob{};
    // No need for null check with references - they're always valid

    // Check if the file exists
    std::string fullPath = getFullSavePath(saveFileName);
    if (!std::filesystem::exists(fullPath)) {
        SAVEGAME_ERROR(std::format("Save file does not exist: {}", saveFileName));
        return false;
    }

    try {
        // Open binary file for reading
        std::ifstream file(fullPath, std::ios::binary | std::ios::in);
        if (!file.is_open()) {
            SAVEGAME_ERROR(std::format("Could not open file for reading: {}", fullPath));
            return false;
        }

        // Read and validate header
        SaveGameHeader header;
        if (!readHeader(file, header)) {
            SAVEGAME_ERROR("Invalid save file format");
            file.close();
            return false;
        }

        if (header.version < 1 || header.version > SAVE_WRITER_VERSION) {
            SAVEGAME_ERROR(std::format("Unsupported save version: {}", header.version));
            file.close();
            return false;
        }

        // Read player data using BinarySerializer
        BinarySerial::Reader reader(file);

        // Read position
        Vector2D position(0.0f, 0.0f);
        if (!reader.readSerializable(position)) {
            SAVEGAME_ERROR("Error reading player position");
            file.close();
            return false;
        }

        // Read textureID
        std::string textureID;
        if (!reader.readString(textureID)) {
            SAVEGAME_ERROR("Error reading player textureID!");
            file.close();
            return false;
        }

        // Read state
        std::string state;
        if (!reader.readString(state)) {
            SAVEGAME_ERROR("Error reading player state!");
            file.close();
            return false;
        }

        // Read level ID (not using it yet, but reading for future use)
        std::string levelID;
        if (!reader.readString(levelID)) {
            SAVEGAME_ERROR("Error reading level ID!");
            file.close();
            return false;
        }

        if (header.version >= 2) {
            if (!reader.readString(discovery.worldId)) {
                SAVEGAME_ERROR("Error reading discovery world id");
                file.close();
                return false;
            }
            if (!reader.read(discovery.chunksX) || !reader.read(discovery.chunksY)) {
                SAVEGAME_ERROR("Error reading discovery dimensions");
                file.close();
                return false;
            }
            uint32_t byteCount = 0;
            if (!reader.read(byteCount)) {
                SAVEGAME_ERROR("Error reading discovery byte count");
                file.close();
                return false;
            }
            if (byteCount > 65536) {
                SAVEGAME_ERROR(std::format("Discovery byte count exceeds 65536: {}", byteCount));
                file.close();
                return false;
            }
            discovery.bytes.resize(byteCount);
            if (byteCount > 0) {
                file.read(reinterpret_cast<char*>(discovery.bytes.data()),
                    static_cast<std::streamsize>(byteCount));
                if (!file.good() || file.gcount() != static_cast<std::streamsize>(byteCount)) {
                    SAVEGAME_ERROR("Error reading discovery bytes");
                    file.close();
                    return false;
                }
            }
        }

        if (header.version >= 3) {
            if (!reader.readString(standing.worldId)) {
                SAVEGAME_ERROR("Error reading standing world id");
                file.close();
                return false;
            }
            uint8_t scoreCount = 0;
            if (!reader.read(scoreCount)) {
                SAVEGAME_ERROR("Error reading standing score count");
                file.close();
                return false;
            }
            if (scoreCount != 16) {
                SAVEGAME_ERROR(std::format("Standing score count must be 16, got {}",
                    scoreCount));
                file.close();
                return false;
            }
            for (int8_t& score : standing.scores) {
                if (!reader.read(score)) {
                    SAVEGAME_ERROR("Error reading standing scores");
                    file.close();
                    return false;
                }
            }
        }

        if (header.version >= 4) {
            if (!reader.readString(actors.worldId)) {
                SAVEGAME_ERROR("Error reading actor world id");
                file.close();
                return false;
            }
            uint32_t recordCount = 0;
            if (!reader.read(recordCount)) {
                SAVEGAME_ERROR("Error reading actor record count");
                file.close();
                return false;
            }
            if (recordCount > MAX_TRACKED_ACTOR_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Actor record count exceeds {}, got {}",
                    MAX_TRACKED_ACTOR_SAVE_RECORDS, recordCount));
                file.close();
                return false;
            }
            actors.records.reserve(recordCount);
            std::unordered_set<uint32_t> seenIds;
            seenIds.reserve(recordCount);
            for (uint32_t i = 0; i < recordCount; ++i) {
                TrackedActorSaveRecord record{};
                if (!reader.read(record.id) || !reader.read(record.nameLength)) {
                    SAVEGAME_ERROR("Error reading actor identity");
                    file.close();
                    return false;
                }
                if (record.id == 0) {
                    SAVEGAME_ERROR("Actor record id must be nonzero");
                    file.close();
                    return false;
                }
                if (record.nameLength > MAX_TRACKED_ACTOR_NAME_LENGTH) {
                    SAVEGAME_ERROR(std::format("Actor name length exceeds {}, got {}",
                        MAX_TRACKED_ACTOR_NAME_LENGTH, record.nameLength));
                    file.close();
                    return false;
                }
                if (record.nameLength > 0) {
                    file.read(record.name.data(),
                        static_cast<std::streamsize>(record.nameLength));
                    if (!file.good() ||
                        file.gcount() != static_cast<std::streamsize>(record.nameLength)) {
                        SAVEGAME_ERROR("Error reading actor name");
                        file.close();
                        return false;
                    }
                }
                if (!reader.read(record.category) || !reader.read(record.typeId) ||
                    !reader.read(record.subtypeId) || !reader.read(record.faction) ||
                    !reader.read(record.posX) || !reader.read(record.posY) ||
                    !reader.read(record.relationScore) || !reader.read(record.hasNeed)) {
                    SAVEGAME_ERROR("Error reading actor record");
                    file.close();
                    return false;
                }
                if (record.category > 2) {
                    SAVEGAME_ERROR(std::format("Unknown actor category {}", record.category));
                    file.close();
                    return false;
                }
                if (record.hasNeed != 0 && record.hasNeed != 1) {
                    SAVEGAME_ERROR(std::format("Actor hasNeed must be 0 or 1, got {}",
                        record.hasNeed));
                    file.close();
                    return false;
                }
                if (record.hasNeed == 1) {
                    if (!reader.read(record.needPressure)) {
                        SAVEGAME_ERROR("Error reading actor need pressure");
                        file.close();
                        return false;
                    }
                } else {
                    record.needPressure = 0.0f;
                }
                if (header.version >= 5) {
                    if (!reader.read(record.dead)) {
                        SAVEGAME_ERROR("Error reading actor dead bit");
                        file.close();
                        return false;
                    }
                    if (record.dead != 0 && record.dead != 1) {
                        SAVEGAME_ERROR(std::format("Actor dead must be 0 or 1, got {}",
                            record.dead));
                        file.close();
                        return false;
                    }
                } else {
                    record.dead = 0;
                }
                if (header.version >= 9) {
                    if (!reader.read(record.breedingCooldown)) {
                        SAVEGAME_ERROR("Error reading actor breeding cooldown");
                        file.close();
                        return false;
                    }
                    if (!VoidLight::isFiniteFloat(record.breedingCooldown) ||
                        record.breedingCooldown < 0.0f) {
                        SAVEGAME_ERROR("Actor breeding cooldown must be finite and >= 0");
                        file.close();
                        return false;
                    }
                } else {
                    record.breedingCooldown = 0.0f;
                }
                if (!seenIds.insert(record.id).second) {
                    SAVEGAME_ERROR(std::format("Duplicate actor id {}", record.id));
                    file.close();
                    return false;
                }
                actors.records.push_back(record);
            }
        }

        if (header.version >= 6) {
            if (!reader.readString(world.worldId)) {
                SAVEGAME_ERROR("Error reading world id");
                file.close();
                return false;
            }
            if (!reader.read(world.blockVersion)) {
                SAVEGAME_ERROR("Error reading world block version");
                file.close();
                return false;
            }
            if (world.blockVersion != WORLD_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported world block version: {}",
                    world.blockVersion));
                file.close();
                return false;
            }
            int32_t width = 0;
            int32_t height = 0;
            int32_t seed = 0;
            if (!reader.read(width) || !reader.read(height) || !reader.read(seed) ||
                !reader.read(world.config.elevationFrequency) ||
                !reader.read(world.config.humidityFrequency) ||
                !reader.read(world.config.waterLevel) ||
                !reader.read(world.config.mountainLevel)) {
                SAVEGAME_ERROR("Error reading world generation config");
                file.close();
                return false;
            }
            if (!VoidLight::isFiniteFloat(world.config.elevationFrequency) ||
                !VoidLight::isFiniteFloat(world.config.humidityFrequency) ||
                !VoidLight::isFiniteFloat(world.config.waterLevel) ||
                !VoidLight::isFiniteFloat(world.config.mountainLevel)) {
                SAVEGAME_ERROR("World generation floats must be finite");
                file.close();
                return false;
            }
            world.config.width = static_cast<int>(width);
            world.config.height = static_cast<int>(height);
            world.config.seed = static_cast<int>(seed);
            uint8_t populate = 0;
            if (!reader.read(populate)) {
                SAVEGAME_ERROR("Error reading world populate flag");
                file.close();
                return false;
            }
            if (populate != 0 && populate != 1) {
                SAVEGAME_ERROR(std::format("World populate must be 0 or 1, got {}", populate));
                file.close();
                return false;
            }
            world.config.populate = populate == 1;
            if (!world.worldId.empty() &&
                (world.config.width <= 0 || world.config.height <= 0)) {
                SAVEGAME_ERROR("World width and height must be positive");
                file.close();
                return false;
            }
            uint32_t harvestableCount = 0;
            if (!reader.read(harvestableCount)) {
                SAVEGAME_ERROR("Error reading harvestable record count");
                file.close();
                return false;
            }
            if (harvestableCount > MAX_HARVESTABLE_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Harvestable record count exceeds {}, got {}",
                    MAX_HARVESTABLE_SAVE_RECORDS, harvestableCount));
                file.close();
                return false;
            }
            world.harvestables.reserve(harvestableCount);
            for (uint32_t i = 0; i < harvestableCount; ++i) {
                HarvestableDepletionSaveRecord record{};
                if (!reader.read(record.tileX) || !reader.read(record.tileY) ||
                    !reader.read(record.harvestType) ||
                    !reader.readString(record.resourceId) ||
                    !reader.read(record.remainingRespawn)) {
                    SAVEGAME_ERROR("Error reading harvestable record");
                    file.close();
                    return false;
                }
                if (record.harvestType >= static_cast<uint8_t>(VoidLight::HarvestType::COUNT)) {
                    SAVEGAME_ERROR(std::format("Unknown harvest type {}", record.harvestType));
                    file.close();
                    return false;
                }
                if (record.resourceId.size() < MIN_HARVEST_RESOURCE_ID_LENGTH ||
                    record.resourceId.size() > MAX_HARVEST_RESOURCE_ID_LENGTH) {
                    SAVEGAME_ERROR(std::format(
                        "Harvest resource id length must be {}-{}, got {}",
                        MIN_HARVEST_RESOURCE_ID_LENGTH, MAX_HARVEST_RESOURCE_ID_LENGTH,
                        record.resourceId.size()));
                    file.close();
                    return false;
                }
                if (!remainingRespawnIsValid(record.remainingRespawn)) {
                    SAVEGAME_ERROR("Harvest remaining respawn must be finite and >= 0");
                    file.close();
                    return false;
                }
                world.harvestables.push_back(std::move(record));
            }
            uint32_t scarceCount = 0;
            if (!reader.read(scarceCount)) {
                SAVEGAME_ERROR("Error reading scarce cell count");
                file.close();
                return false;
            }
            if (scarceCount > MAX_SCARCE_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Scarce cell count exceeds {}, got {}",
                    MAX_SCARCE_SAVE_RECORDS, scarceCount));
                file.close();
                return false;
            }
            world.scarceCells.reserve(scarceCount);
            for (uint32_t i = 0; i < scarceCount; ++i) {
                ScarceCellSaveRecord cell{};
                if (!reader.read(cell.cellX) || !reader.read(cell.cellY) ||
                    !reader.read(cell.centerX) || !reader.read(cell.centerY)) {
                    SAVEGAME_ERROR("Error reading scarce cell");
                    file.close();
                    return false;
                }
                if (!VoidLight::isFiniteFloat(cell.centerX) || !VoidLight::isFiniteFloat(cell.centerY)) {
                    SAVEGAME_ERROR("Scarce cell centers must be finite");
                    file.close();
                    return false;
                }
                world.scarceCells.push_back(cell);
            }
            if (!reader.read(world.herdRecordVersion)) {
                SAVEGAME_ERROR("Error reading herd record version");
                file.close();
                return false;
            }
            if (world.herdRecordVersion != HERD_RECORD_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported herd record version: {}",
                    world.herdRecordVersion));
                file.close();
                return false;
            }
            uint32_t herdCount = 0;
            if (!reader.read(herdCount)) {
                SAVEGAME_ERROR("Error reading herd record count");
                file.close();
                return false;
            }
            if (herdCount > MAX_HERD_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Herd record count exceeds {}, got {}",
                    MAX_HERD_SAVE_RECORDS, herdCount));
                file.close();
                return false;
            }
            world.herds.reserve(herdCount);
            for (uint32_t i = 0; i < herdCount; ++i) {
                AnonymousHerdSaveRecord record{};
                if (!reader.read(record.typeId) || !reader.read(record.subtypeId) ||
                    !reader.read(record.posX) || !reader.read(record.posY) ||
                    !reader.read(record.relationScore)) {
                    SAVEGAME_ERROR("Error reading herd record");
                    file.close();
                    return false;
                }
                if (!VoidLight::isFiniteFloat(record.posX) || !VoidLight::isFiniteFloat(record.posY)) {
                    SAVEGAME_ERROR("Herd pose floats must be finite");
                    file.close();
                    return false;
                }
                for (uint8_t& reserved : record.reserved) {
                    if (!reader.read(reserved)) {
                        SAVEGAME_ERROR("Error reading herd reserved bytes");
                        file.close();
                        return false;
                    }
                }
                world.herds.push_back(record);
            }
        }

        if (header.version >= 7) {
            if (!reader.readString(inventories.worldId)) {
                SAVEGAME_ERROR("Error reading inventory world id");
                file.close();
                return false;
            }
            if (!reader.read(inventories.blockVersion)) {
                SAVEGAME_ERROR("Error reading inventory block version");
                file.close();
                return false;
            }
            if (inventories.blockVersion != INVENTORY_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported inventory block version: {}",
                    inventories.blockVersion));
                file.close();
                return false;
            }
            if (!reader.read(inventories.hasPlayer)) {
                SAVEGAME_ERROR("Error reading inventory hasPlayer");
                file.close();
                return false;
            }
            if (inventories.hasPlayer != 0 && inventories.hasPlayer != 1) {
                SAVEGAME_ERROR(std::format("Inventory hasPlayer must be 0 or 1, got {}",
                    inventories.hasPlayer));
                file.close();
                return false;
            }
            if (inventories.hasPlayer == 1) {
                uint16_t playerSlotCount = 0;
                if (!reader.read(playerSlotCount)) {
                    SAVEGAME_ERROR("Error reading player inventory slot count");
                    file.close();
                    return false;
                }
                if (playerSlotCount < MIN_INVENTORY_SLOT_COUNT ||
                    playerSlotCount > MAX_INVENTORY_SLOT_COUNT) {
                    SAVEGAME_ERROR(std::format(
                        "Player inventory slot count must be {}-{}, got {}",
                        MIN_INVENTORY_SLOT_COUNT, MAX_INVENTORY_SLOT_COUNT,
                        playerSlotCount));
                    file.close();
                    return false;
                }
                inventories.playerSlots.reserve(playerSlotCount);
                for (uint16_t i = 0; i < playerSlotCount; ++i) {
                    InventorySlotSaveRecord slot{};
                    if (!reader.readString(slot.resourceId) ||
                        !reader.read(slot.quantity)) {
                        SAVEGAME_ERROR("Error reading player inventory slot");
                        file.close();
                        return false;
                    }
                    if (!inventorySlotIsValid(slot)) {
                        SAVEGAME_ERROR("Player inventory slot is invalid");
                        file.close();
                        return false;
                    }
                    inventories.playerSlots.push_back(std::move(slot));
                }
            }
            uint32_t inventoryRecordCount = 0;
            if (!reader.read(inventoryRecordCount)) {
                SAVEGAME_ERROR("Error reading inventory record count");
                file.close();
                return false;
            }
            if (inventoryRecordCount > MAX_INVENTORY_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Inventory record count exceeds {}, got {}",
                    MAX_INVENTORY_SAVE_RECORDS, inventoryRecordCount));
                file.close();
                return false;
            }
            inventories.records.reserve(inventoryRecordCount);
            std::unordered_set<uint32_t> seenInventoryIds;
            seenInventoryIds.reserve(inventoryRecordCount);
            for (uint32_t i = 0; i < inventoryRecordCount; ++i) {
                InventoryActorSaveRecord record{};
                if (!reader.read(record.actorId)) {
                    SAVEGAME_ERROR("Error reading inventory actor id");
                    file.close();
                    return false;
                }
                if (record.actorId == 0) {
                    SAVEGAME_ERROR("Inventory actor id must be nonzero");
                    file.close();
                    return false;
                }
                if (!seenInventoryIds.insert(record.actorId).second) {
                    SAVEGAME_ERROR(std::format("Duplicate inventory actor id {}",
                        record.actorId));
                    file.close();
                    return false;
                }
                uint16_t slotCount = 0;
                if (!reader.read(slotCount)) {
                    SAVEGAME_ERROR("Error reading inventory slot count");
                    file.close();
                    return false;
                }
                if (slotCount < MIN_INVENTORY_SLOT_COUNT ||
                    slotCount > MAX_INVENTORY_SLOT_COUNT) {
                    SAVEGAME_ERROR(std::format(
                        "Inventory slot count must be {}-{}, got {}",
                        MIN_INVENTORY_SLOT_COUNT, MAX_INVENTORY_SLOT_COUNT,
                        slotCount));
                    file.close();
                    return false;
                }
                record.slots.reserve(slotCount);
                for (uint16_t slotIndex = 0; slotIndex < slotCount; ++slotIndex) {
                    InventorySlotSaveRecord slot{};
                    if (!reader.readString(slot.resourceId) ||
                        !reader.read(slot.quantity)) {
                        SAVEGAME_ERROR("Error reading inventory slot");
                        file.close();
                        return false;
                    }
                    if (!inventorySlotIsValid(slot)) {
                        SAVEGAME_ERROR("Inventory slot is invalid");
                        file.close();
                        return false;
                    }
                    record.slots.push_back(std::move(slot));
                }
                inventories.records.push_back(std::move(record));
            }
        }

        if (header.version >= 8) {
            if (!reader.readString(session.worldId)) {
                SAVEGAME_ERROR("Error reading session world id");
                file.close();
                return false;
            }
            if (!reader.read(session.blockVersion) || !reader.read(session.hour) ||
                !reader.read(session.day) || !reader.read(session.totalGameSeconds) ||
                !reader.read(session.season) || !reader.read(session.weather)) {
                SAVEGAME_ERROR("Error reading session tail");
                file.close();
                return false;
            }
            if (session.blockVersion != SESSION_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported session block version: {}",
                    session.blockVersion));
                file.close();
                return false;
            }
            if (!session.worldId.empty() && !sessionBlobIsValid(session)) {
                SAVEGAME_ERROR("Session blob is invalid");
                file.close();
                return false;
            }

            if (!reader.readString(health.worldId)) {
                SAVEGAME_ERROR("Error reading health world id");
                file.close();
                return false;
            }
            if (!reader.read(health.blockVersion)) {
                SAVEGAME_ERROR("Error reading health block version");
                file.close();
                return false;
            }
            if (health.blockVersion != HEALTH_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported health block version: {}",
                    health.blockVersion));
                file.close();
                return false;
            }
            if (!reader.read(health.hasPlayer)) {
                SAVEGAME_ERROR("Error reading health hasPlayer");
                file.close();
                return false;
            }
            if (health.hasPlayer != 0 && health.hasPlayer != 1) {
                SAVEGAME_ERROR(std::format("Health hasPlayer must be 0 or 1, got {}",
                    health.hasPlayer));
                file.close();
                return false;
            }
            if (health.hasPlayer == 1) {
                if (!reader.read(health.playerHealth)) {
                    SAVEGAME_ERROR("Error reading player health");
                    file.close();
                    return false;
                }
                if (!healthValueIsValid(health.playerHealth)) {
                    SAVEGAME_ERROR("Player health is invalid");
                    file.close();
                    return false;
                }
            }
            uint32_t healthRecordCount = 0;
            if (!reader.read(healthRecordCount)) {
                SAVEGAME_ERROR("Error reading health record count");
                file.close();
                return false;
            }
            if (healthRecordCount > MAX_HEALTH_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Health record count exceeds {}, got {}",
                    MAX_HEALTH_SAVE_RECORDS, healthRecordCount));
                file.close();
                return false;
            }
            health.records.reserve(healthRecordCount);
            std::unordered_set<uint32_t> seenHealthIds;
            seenHealthIds.reserve(healthRecordCount);
            for (uint32_t i = 0; i < healthRecordCount; ++i) {
                HealthActorSaveRecord record{};
                if (!reader.read(record.actorId) || !reader.read(record.health)) {
                    SAVEGAME_ERROR("Error reading health record");
                    file.close();
                    return false;
                }
                if (record.actorId == 0 || !healthValueIsValid(record.health)) {
                    SAVEGAME_ERROR("Health record is invalid");
                    file.close();
                    return false;
                }
                if (!seenHealthIds.insert(record.actorId).second) {
                    SAVEGAME_ERROR(std::format("Duplicate health actor id {}",
                        record.actorId));
                    file.close();
                    return false;
                }
                health.records.push_back(record);
            }

            if (!reader.readString(stance.worldId)) {
                SAVEGAME_ERROR("Error reading stance world id");
                file.close();
                return false;
            }
            if (!reader.read(stance.blockVersion) || !reader.read(stance.stanceCount)) {
                SAVEGAME_ERROR("Error reading stance header");
                file.close();
                return false;
            }
            if (stance.blockVersion != STANCE_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported stance block version: {}",
                    stance.blockVersion));
                file.close();
                return false;
            }
            if (stance.stanceCount != STANCE_TABLE_SIZE) {
                SAVEGAME_ERROR(std::format("Stance count must be {}, got {}",
                    STANCE_TABLE_SIZE, stance.stanceCount));
                file.close();
                return false;
            }
            for (uint8_t fromFaction = 0; fromFaction < STANCE_TABLE_SIZE; ++fromFaction) {
                for (uint8_t towardFaction = 0; towardFaction < STANCE_TABLE_SIZE;
                    ++towardFaction) {
                    if (!reader.read(stance.cells[fromFaction][towardFaction])) {
                        SAVEGAME_ERROR("Error reading stance cell");
                        file.close();
                        return false;
                    }
                }
            }
            for (uint8_t fromFaction = 0; fromFaction < STANCE_TABLE_SIZE; ++fromFaction) {
                for (uint8_t towardFaction = 0; towardFaction < STANCE_TABLE_SIZE;
                    ++towardFaction) {
                    StanceRecoverySaveCell& recovery =
                        stance.recovery[fromFaction][towardFaction];
                    if (!reader.read(recovery.lastDisturbGameTime) ||
                        !reader.read(recovery.peaceActs) || !reader.read(recovery.armed)) {
                        SAVEGAME_ERROR("Error reading stance recovery cell");
                        file.close();
                        return false;
                    }
                }
            }
            if (!stance.worldId.empty() && !stanceBlobIsValid(stance)) {
                SAVEGAME_ERROR("Stance blob is invalid");
                file.close();
                return false;
            }
        }

        if (header.version >= 10) {
            if (!reader.readString(memories.worldId)) {
                SAVEGAME_ERROR("Error reading memory world id");
                file.close();
                return false;
            }
            if (!reader.read(memories.blockVersion)) {
                SAVEGAME_ERROR("Error reading memory block version");
                file.close();
                return false;
            }
            if (memories.blockVersion != MEMORY_BLOCK_VERSION) {
                SAVEGAME_ERROR(std::format("Unsupported memory block version: {}",
                    memories.blockVersion));
                file.close();
                return false;
            }
            uint32_t memoryRecordCount = 0;
            if (!reader.read(memoryRecordCount)) {
                SAVEGAME_ERROR("Error reading memory record count");
                file.close();
                return false;
            }
            if (memoryRecordCount > MAX_MEMORY_SAVE_RECORDS) {
                SAVEGAME_ERROR(std::format("Memory record count exceeds {}, got {}",
                    MAX_MEMORY_SAVE_RECORDS, memoryRecordCount));
                file.close();
                return false;
            }
            memories.records.reserve(memoryRecordCount);
            std::unordered_set<uint32_t> seenMemoryIds;
            seenMemoryIds.reserve(memoryRecordCount);
            for (uint32_t i = 0; i < memoryRecordCount; ++i) {
                TrackedMemorySaveRecord record{};
                if (!reader.read(record.actorId) || !reader.read(record.aggression) ||
                    !reader.read(record.fear) || !reader.read(record.curiosity) ||
                    !reader.read(record.suspicion) || !reader.read(record.bravery) ||
                    !reader.read(record.personalityAggression) ||
                    !reader.read(record.composure) || !reader.read(record.loyalty) ||
                    !readMemorySubjectKey(reader, record.lastAttacker) ||
                    !readMemorySubjectKey(reader, record.lastTarget) ||
                    !reader.read(record.lastCombatTime) ||
                    !reader.read(record.totalDamageReceived) ||
                    !reader.read(record.totalDamageDealt) ||
                    !reader.read(record.combatEncounters) ||
                    !reader.read(record.memoryCount) ||
                    !reader.read(record.nextInlineSlot)) {
                    SAVEGAME_ERROR("Error reading memory record");
                    file.close();
                    return false;
                }
                for (MemoryEntrySaveRecord& entry : record.memories) {
                    if (!readMemoryEntry(reader, entry)) {
                        SAVEGAME_ERROR("Error reading inline memory entry");
                        file.close();
                        return false;
                    }
                }
                if (!reader.read(record.locationCount)) {
                    SAVEGAME_ERROR("Error reading memory location count");
                    file.close();
                    return false;
                }
                for (Vector2D& location : record.locationHistory) {
                    if (!reader.readSerializable(location)) {
                        SAVEGAME_ERROR("Error reading memory location");
                        file.close();
                        return false;
                    }
                }
                uint32_t overflowCount = 0;
                if (!reader.read(overflowCount)) {
                    SAVEGAME_ERROR("Error reading memory overflow count");
                    file.close();
                    return false;
                }
                if (overflowCount > MAX_MEMORY_OVERFLOW_SAVE) {
                    SAVEGAME_ERROR(std::format("Memory overflow count exceeds {}, got {}",
                        MAX_MEMORY_OVERFLOW_SAVE, overflowCount));
                    file.close();
                    return false;
                }
                record.overflow.reserve(overflowCount);
                for (uint32_t overflowIndex = 0; overflowIndex < overflowCount;
                    ++overflowIndex) {
                    MemoryEntrySaveRecord entry{};
                    if (!readMemoryEntry(reader, entry)) {
                        SAVEGAME_ERROR("Error reading overflow memory entry");
                        file.close();
                        return false;
                    }
                    record.overflow.push_back(entry);
                }
                if (!memoryRecordIsValid(record)) {
                    SAVEGAME_ERROR("Memory record is invalid");
                    file.close();
                    return false;
                }
                if (!seenMemoryIds.insert(record.actorId).second) {
                    SAVEGAME_ERROR(std::format("Duplicate memory actor id {}",
                        record.actorId));
                    file.close();
                    return false;
                }
                memories.records.push_back(std::move(record));
            }
            if (!memories.worldId.empty() && !memoryBlobIsValid(memories)) {
                SAVEGAME_ERROR("Memory blob is invalid");
                file.close();
                return false;
            }
        }

        // Apply player fields only after the full slot has been read.
        player.setVelocity(Vector2D(0, 0)); // Reset velocity
        player.setPosition(position);
        player.changeState(state);

        file.close();

        SAVEGAME_INFO(std::format("Game loaded: {}", saveFileName));
        return true;
    } catch (const std::exception& e) {
        SAVEGAME_ERROR(std::format("Error loading game: {}", e.what()));
        return false;
    }
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player) const {
    DiscoverySaveBlob ignored;
    return loadFromSlot(slotNumber, player, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery) const {
    PlayerStandingSaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing) const {
    TrackedActorSaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors) const {
    WorldSaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, actors, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world) const {
    InventorySaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, actors, world,
        ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world,
    InventorySaveBlob& inventories) const {
    SessionSaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world,
    InventorySaveBlob& inventories, SessionSaveBlob& session) const {
    HealthSaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        session, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world,
    InventorySaveBlob& inventories, SessionSaveBlob& session,
    HealthSaveBlob& health) const {
    StanceSaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        session, health, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world,
    InventorySaveBlob& inventories, SessionSaveBlob& session,
    HealthSaveBlob& health, StanceSaveBlob& stance) const {
    TrackedMemorySaveBlob ignored;
    return loadFromSlot(slotNumber, player, discovery, standing, actors, world, inventories,
        session, health, stance, ignored);
}

bool SaveGameManager::loadFromSlot(int slotNumber, Player& player,
    DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world,
    InventorySaveBlob& inventories, SessionSaveBlob& session,
    HealthSaveBlob& health, StanceSaveBlob& stance,
    TrackedMemorySaveBlob& memories) const {
    if (slotNumber < 1) {
        SAVEGAME_ERROR(std::format("Invalid slot number: {}", slotNumber));
        return false;
    }

    std::string fileName = getSlotFileName(slotNumber);
    return load(fileName, player, discovery, standing, actors, world, inventories, session,
        health, stance, memories);
}

bool SaveGameManager::deleteSave(const std::string& saveFileName) const {
    try {
        std::string fullPath = getFullSavePath(saveFileName);
        if (std::filesystem::exists(fullPath)) {
            std::filesystem::remove(fullPath);
            SAVEGAME_INFO(std::format("Save file deleted: {}", saveFileName));
            return true;
        } else {
            SAVEGAME_ERROR(std::format("Save file does not exist: {}", fullPath));
            return false;
        }
    } catch (const std::filesystem::filesystem_error& e) {
        SAVEGAME_ERROR(std::format("Error deleting save file: {}", e.what()));
        return false;
    }
}

bool SaveGameManager::deleteSlot(int slotNumber) const {
    if (slotNumber < 1) {
        SAVEGAME_ERROR(std::format("Invalid slot number: {}", slotNumber));
        return false;
    }

    std::string fileName = getSlotFileName(slotNumber);
    return deleteSave(fileName);
}

std::vector<std::string> SaveGameManager::getSaveFiles() const {
    std::vector<std::string> saveFiles;
    saveFiles.reserve(10); // Reserve capacity for typical number of save files
    std::filesystem::path savePath = std::filesystem::path(m_saveDirectory) / "game_saves";

    // Check if the directory exists
    if (!std::filesystem::exists(savePath) ||
        !std::filesystem::is_directory(savePath)) {
        return saveFiles; // Return empty vector
    }

    try {
        // Iterate through all files in the directory
        for (const auto& entry : std::filesystem::directory_iterator(savePath)) {
            if (entry.is_regular_file()) {
                // Get file path and extension
                const auto& filePath = entry.path();
                std::string extension = filePath.extension().string();

                // Convert extension to lowercase for case-insensitive comparison
                std::transform(extension.begin(), extension.end(), extension.begin(),
                    [](unsigned char c) { return std::tolower(c); });

                // Check if the file is a save file (.dat extension)
                if (extension == ".dat") {
                    // Verify it's a valid save file by checking the header
                    if (isValidSaveFile(filePath.filename().string())) {
                        saveFiles.push_back(filePath.filename().string());
                    }
                }
            }
        }
    } catch (const std::filesystem::filesystem_error& e) {
        SAVEGAME_ERROR(std::format("Error listing save files: {}", e.what()));
    }

    return saveFiles;
}

SaveGameData
SaveGameManager::getSaveInfo(const std::string& saveFileName) const {
    return extractSaveInfo(saveFileName);
}

std::vector<SaveGameData> SaveGameManager::getAllSaveInfo() const {
    std::vector<SaveGameData> saveInfoList;
    saveInfoList.reserve(10); // Reserve capacity for typical number of saves
    std::vector<std::string> files = getSaveFiles();

    for (const auto& file : files) {
        SaveGameData info = extractSaveInfo(file);
        saveInfoList.push_back(info);
    }

    return saveInfoList;
}

bool SaveGameManager::saveExists(const std::string& saveFileName) const {
    return std::filesystem::exists(getFullSavePath(saveFileName));
}

bool SaveGameManager::slotExists(int slotNumber) const {
    if (slotNumber < 1) {
        return false;
    }

    std::string fileName = getSlotFileName(slotNumber);
    return saveExists(fileName);
}

bool SaveGameManager::isValidSaveFile(const std::string& saveFileName) const {
    // Check if file exists
    std::string fullPath = getFullSavePath(saveFileName);
    if (!std::filesystem::exists(fullPath)) {
        return false;
    }

    try {
        // Open file and check header
        std::ifstream file(fullPath, std::ios::binary | std::ios::in);
        if (!file.is_open()) {
            return false;
        }

        // Read header
        SaveGameHeader header;
        if (!readHeader(file, header)) {
            file.close();
            return false;
        }

        // Check signature using constexpr array
        if (std::memcmp(header.signature, SAVE_SIGNATURE,
                SAVE_SIGNATURE_SIZE) != 0) {
            file.close();
            return false;
        }

        file.close();
        return true;
    } catch (const std::exception& e) {
        return false;
    }
}

void SaveGameManager::setSaveDirectory(const std::string& directory) {
    // Base directory is assumed to exist as part of game resources
    // Just store it - game_saves subdirectory creation happens in init() or on first save
    m_saveDirectory = directory;
}

void SaveGameManager::clean() {
    if (m_isShutdown) {
        return;
    }

    // Set shutdown flag
    m_isShutdown = true;

    SAVEGAME_INFO("Save Game Manager resources cleaned!");
}

// Private helper methods
std::string SaveGameManager::getSlotFileName(int slotNumber) const {
    return std::format("save_slot_{}.dat", slotNumber);
}

std::string
SaveGameManager::getFullSavePath(const std::string& saveFileName) const {
    return (std::filesystem::path(m_saveDirectory) / "game_saves" / saveFileName).string();
}

bool SaveGameManager::ensureSaveDirectoryExists() const {
    try {
        // Base directory (res/) assumed to exist as part of game resources
        // SaveGameManager only manages the game_saves subdirectory
        std::filesystem::path savePath = std::filesystem::path(m_saveDirectory) / "game_saves";

        if (!std::filesystem::exists(savePath)) {
            // Create the game_saves directory (not parent directories)
            if (!std::filesystem::create_directory(savePath)) {
                SAVEGAME_ERROR("Failed to create save directory");
                return false;
            }
        }

        // Verify directory exists after creation attempt
        if (!std::filesystem::exists(savePath)) {
            SAVEGAME_ERROR("Directory still doesn't exist after creation attempt");
            return false;
        }

        // Verify directory is writable by attempting to create a test file
        {
            std::filesystem::path testFilePath = savePath / "test_write.tmp";
            std::ofstream testFile(testFilePath);
            if (!testFile.is_open()) {
                SAVEGAME_ERROR("Directory exists but is not writable");
                return false;
            }
            testFile << "Test"; // Actually write something
            testFile.close();
            if (std::filesystem::exists(testFilePath)) {
                std::filesystem::remove(testFilePath);
            } else {
                SAVEGAME_ERROR("Test file was not created properly");
                return false;
            }
        }

        return true;
    } catch (const std::exception& e) {
        SAVEGAME_ERROR(std::format("Error creating save directory: {}", e.what()));
        return false;
    }
}

SaveGameData
SaveGameManager::extractSaveInfo(const std::string& saveFileName) const {
    SaveGameData info;
    info.saveName = saveFileName;

    // Check if the file exists
    std::string fullPath = getFullSavePath(saveFileName);
    if (!std::filesystem::exists(fullPath)) {
        return info; // Return empty info
    }

    try {
        // Open binary file for reading
        std::ifstream file(fullPath, std::ios::binary | std::ios::in);
        if (!file.is_open()) {
            return info; // Return empty info
        }

        // Read and validate header
        SaveGameHeader header;
        if (!readHeader(file, header)) {
            SAVEGAME_ERROR("Invalid save file format when extracting info!");
            file.close();
            return info;
        }

        // Set timestamp from header using thread-safe localtime
        std::tm timeinfo;
#ifdef _WIN32
        localtime_s(&timeinfo, &header.timestamp);
#else
        localtime_r(&header.timestamp, &timeinfo);
#endif
        char buffer[80];
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeinfo);
        info.timestamp = buffer;

        // Read position (skip the actual data, we just want to read ahead)
        Vector2D position(0.0f, 0.0f);
        if (!readVector2D(file, position)) {
            file.close();
            return info;
        }

        // Store position in info
        info.playerXPos = position.getX();
        info.playerYPos = position.getY();

        // Skip textureID (read but don't store)
        std::string textureID;
        if (!readString(file, textureID)) {
            file.close();
            return info;
        }

        // Skip state (read but don't store)
        std::string state;
        if (!readString(file, state)) {
            file.close();
            return info;
        }

        // Read level ID
        std::string levelID;
        if (!readString(file, levelID)) {
            file.close();
            return info;
        }
        info.currentLevel = levelID;

        file.close();
    } catch (const std::exception& e) {
        SAVEGAME_ERROR(std::format("Error extracting save info: {}", e.what()));
    }

    return info;
}

// Add the missing binary file operations
bool SaveGameManager::writeHeader(std::ofstream& file,
    uint32_t dataSize) const {
    SaveGameHeader header;
    // Initialize signature using the same constant
    std::memcpy(header.signature, SAVE_SIGNATURE,
        SAVE_SIGNATURE_SIZE);
    header.version = SAVE_WRITER_VERSION;
    header.timestamp =
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    header.dataSize = dataSize;

    file.write(reinterpret_cast<const char*>(&header), sizeof(SaveGameHeader));
    return file.good();
}

bool SaveGameManager::readHeader(std::ifstream& file,
    SaveGameHeader& header) const {
    file.read(reinterpret_cast<char*>(&header), sizeof(SaveGameHeader));

    // Verify header signature using constexpr array
    if (std::memcmp(header.signature, SAVE_SIGNATURE,
            SAVE_SIGNATURE_SIZE) != 0) {
        return false;
    }

    return file.good();
}

// These methods are now replaced by BinarySerializer - kept for compatibility
// if needed elsewhere
bool SaveGameManager::writeString(std::ofstream& file,
    const std::string& str) const {
    BinarySerial::Writer writer(file);
    return writer.writeString(str);
}

bool SaveGameManager::readString(std::ifstream& file, std::string& str) const {
    BinarySerial::Reader reader(file);
    return reader.readString(str);
}

bool SaveGameManager::readVector2D(std::ifstream& file, Vector2D& vec) const {
    BinarySerial::Reader reader(file);
    return reader.readSerializable(vec);
}
