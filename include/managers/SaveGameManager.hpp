/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
*/

#ifndef SAVE_GAME_MANAGER_HPP
#define SAVE_GAME_MANAGER_HPP

#include "world/WorldData.hpp"
#include <array>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

// Forward declarations
class Player;
class Vector2D;

// SaveGame header structure - used at the beginning of save files.
// Layout is unchanged. Writers emit version 7; versions 1–6 remain readable.
struct SaveGameHeader {
    char signature[9]{'F', 'O', 'R', 'G', 'E', 'S', 'A', 'V', 'E'}; // File signature "FORGESAVE"
    uint32_t version{7}; // Save format version
    time_t timestamp{0}; // Save timestamp
    uint32_t dataSize{0}; // Size of data section
};

// Version-2 tail after the player fields. Empty worldId is the two-argument save.
// SaveGameManager does not apply this to WorldManager; the caller restores it.
struct DiscoverySaveBlob {
    std::string worldId;
    uint16_t chunksX{0};
    uint16_t chunksY{0};
    std::vector<uint8_t> bytes;
};

// Version-3 standing tail after discovery. Empty worldId is a two- or
// three-argument save. SaveGameManager returns the blob; the caller restores it.
struct PlayerStandingSaveBlob {
    std::string worldId;
    std::array<int8_t, 16> scores{};
};

// Version-4/5 actor tail after standing. Empty worldId is a shorter save.
// SaveGameManager returns the blob; the caller restores it.
// Version 5 appends dead after needPressure. Version 4 loads with dead = 0.
struct TrackedActorSaveRecord {
    uint32_t id{0};
    uint8_t nameLength{0};
    std::array<char, 32> name{};
    uint8_t category{0};
    uint8_t typeId{0};
    uint8_t subtypeId{0};
    uint8_t faction{0};
    float posX{0.0f};
    float posY{0.0f};
    int8_t relationScore{0};
    uint8_t hasNeed{0};
    float needPressure{0.0f};
    uint8_t dead{0};
};

struct TrackedActorSaveBlob {
    std::string worldId;
    std::vector<TrackedActorSaveRecord> records;
};

// Version-6 world tail after actors. Empty worldId is a shorter save.
// SaveGameManager returns the blob; the caller restores it.
// blockVersion 1 is the Slice 27 layout. Later slices append inner tails by
// bumping blockVersion.
struct HarvestableDepletionSaveRecord {
    int32_t tileX{0};
    int32_t tileY{0};
    uint8_t harvestType{0};
    std::string resourceId;
    float remainingRespawn{0.0f};
};

struct ScarceCellSaveRecord {
    int32_t cellX{0};
    int32_t cellY{0};
    float centerX{0.0f};
    float centerY{0.0f};
};

struct AnonymousHerdSaveRecord {
    uint8_t typeId{0};
    uint8_t subtypeId{0};
    float posX{0.0f};
    float posY{0.0f};
    int8_t relationScore{0};
    std::array<uint8_t, 16> reserved{};
};

struct WorldSaveBlob {
    std::string worldId;
    uint32_t blockVersion{1};
    VoidLight::WorldGenerationConfig config{};
    std::vector<HarvestableDepletionSaveRecord> harvestables;
    std::vector<ScarceCellSaveRecord> scarceCells;
    uint32_t herdRecordVersion{1};
    std::vector<AnonymousHerdSaveRecord> herds;
};

// Version-7 inventory tail after the world tail. Empty worldId is a shorter save.
// SaveGameManager returns the blob; the caller restores it.
// Slot order is physical order, including empty holes.
struct InventorySlotSaveRecord {
    std::string resourceId;
    int16_t quantity{0};
};

struct InventoryActorSaveRecord {
    uint32_t actorId{0};
    std::vector<InventorySlotSaveRecord> slots;
};

struct InventorySaveBlob {
    std::string worldId;
    uint32_t blockVersion{1};
    uint8_t hasPlayer{0};
    std::vector<InventorySlotSaveRecord> playerSlots;
    std::vector<InventoryActorSaveRecord> records;
};

// SaveGame data structure for metadata access
struct SaveGameData {
    std::string saveName{};
    std::string timestamp{};
    int playerLevel{0};
    float playerHealth{100.0f};
    float playerXPos{0.0f}; // Added player X position
    float playerYPos{0.0f}; // Added player Y position
    std::string currentLevel{};
    // Add more fields as needed
};

/**
 * @brief Manages save/load operations for game data using binary serialization
 *
 * @note All string parameters in this class use const std::string& (not string_view)
 * because they are passed directly to filesystem APIs (std::ofstream, std::ifstream,
 * std::filesystem::path) which require std::string for construction/opening.
 */
class SaveGameManager {
public:
    ~SaveGameManager() {
        if (!m_isShutdown) {
            clean();
        }
    }

    static SaveGameManager& Instance() {
        static SaveGameManager instance;
        return instance;
    }

    // Initialize save game system
    [[nodiscard]] bool init();

    // Check if initialized
    bool isInitialized() const { return m_isInitialized; }

    // Save game data to a file. Writes version 7 with empty discovery, standing,
    // actors, world, and inventory. Returns true if save was successful
    [[nodiscard]] bool save(const std::string& saveFileName, const Player& player);

    // Save game data plus a discovery tail. Standing, actors, world, and inventory
    // are written empty. Does not call WorldManager.
    [[nodiscard]] bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery);

    // Save player, discovery, and standing blobs. Actors, world, and inventory
    // are written empty. Does not call WorldManager or AI.
    [[nodiscard]] bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing);

    // Save player, discovery, standing, and actor blobs. World and inventory
    // are written empty. Does not call WorldManager, AI, EDM, CreatureNeed, or
    // HarvestRespawn. The caller restores the returned blobs.
    [[nodiscard]] bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors);

    // Save player, discovery, standing, actor, and world blobs. Inventory is
    // written empty. Does not call WorldManager, AI, EDM, CreatureNeed, or
    // HarvestRespawn.
    [[nodiscard]] bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world);

    // Save player, discovery, standing, actor, world, and inventory blobs.
    // Does not call WorldManager, AI, EDM, CreatureNeed, or HarvestRespawn.
    [[nodiscard]] bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories);

    // Save game data to a slot (creates a file with a standard naming convention)
    // Returns true if save was successful
    [[nodiscard]] bool saveToSlot(int slotNumber, const Player& player);

    [[nodiscard]] bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery);

    [[nodiscard]] bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing);

    [[nodiscard]] bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors);

    [[nodiscard]] bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world);

    [[nodiscard]] bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories);

    // Load game data from a file. Version 2 discovery, version 3 standing,
    // version 4/5 actors, version 6 world, and version 7 inventory are read
    // and discarded. Returns true if load was successful
    [[nodiscard]] bool load(const std::string& saveFileName, Player& player) const;

    // Load player fields and the discovery tail. Version 1 returns an empty blob.
    // Version 3 standing, version 4/5 actors, version 6 world, and version 7
    // inventory are read and discarded.
    [[nodiscard]] bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery) const;

    // Load player, discovery, and standing. Version 1 returns empty blobs.
    // Version 2 returns an empty standing blob. Version 4/5 actors, version 6
    // world, and version 7 inventory are read and discarded.
    [[nodiscard]] bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing) const;

    // Load player, discovery, standing, and actors. Version 1-3 return an empty
    // actor blob. Version 4 actor records load with dead = 0. Version 6 world
    // and version 7 inventory are read and discarded. SaveGameManager does not
    // apply restore.
    [[nodiscard]] bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors) const;

    // Load player, discovery, standing, actors, and world. Versions 1–5 return an
    // empty world blob. Version 7 inventory is read and discarded.
    // SaveGameManager does not apply restore.
    [[nodiscard]] bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world) const;

    // Load player, discovery, standing, actors, world, and inventory.
    // Versions 1–6 return an empty inventory blob. SaveGameManager does not
    // apply restore.
    [[nodiscard]] bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories) const;

    // Load game data from a slot
    // Returns true if load was successful
    [[nodiscard]] bool loadFromSlot(int slotNumber, Player& player) const;

    [[nodiscard]] bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery) const;

    [[nodiscard]] bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing) const;

    [[nodiscard]] bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors) const;

    [[nodiscard]] bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world) const;

    [[nodiscard]] bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories) const;

    // Delete a save file
    // Returns true if deletion was successful
    [[nodiscard]] bool deleteSave(const std::string& saveFileName) const;

    // Delete a save slot
    // Returns true if deletion was successful
    [[nodiscard]] bool deleteSlot(int slotNumber) const;

    // Get a list of all save files in the save directory
    std::vector<std::string> getSaveFiles() const;

    // Get information about a specific save file
    SaveGameData getSaveInfo(const std::string& saveFileName) const;

    // Get information about all save slots
    std::vector<SaveGameData> getAllSaveInfo() const;

    // Check if a save file exists
    bool saveExists(const std::string& saveFileName) const;

    // Check if a save slot is in use
    bool slotExists(int slotNumber) const;

    // Validate if a file is a valid save file
    bool isValidSaveFile(const std::string& saveFileName) const;

    // Set the base directory for save files
    void setSaveDirectory(const std::string& directory);


    // Clean up resources
    void clean();

    // Check if SaveGameManager has been shut down
    bool isShutdown() const { return m_isShutdown; }

private:
    std::string m_saveDirectory{"res"}; // Default save directory
    bool m_isInitialized{false};
    bool m_isShutdown{false};

    // Helper methods
    std::string getSlotFileName(int slotNumber) const;
    std::string getFullSavePath(const std::string& saveFileName) const;
    bool ensureSaveDirectoryExists() const;
    SaveGameData extractSaveInfo(const std::string& saveFileName) const;

    // Binary file operations
    bool writeHeader(std::ofstream& file, uint32_t dataSize) const;
    bool readHeader(std::ifstream& file, SaveGameHeader& header) const;
    bool writeString(std::ofstream& file, const std::string& str) const;
    bool readString(std::ifstream& file, std::string& str) const;
    // Fast binary serialization
    bool readVector2D(std::ifstream& file, Vector2D& vec) const;

    // Delete copy constructor and assignment operator
    SaveGameManager(const SaveGameManager&) = delete; // prevent copy construction
    SaveGameManager& operator=(const SaveGameManager&) = delete; // prevent assignment

    SaveGameManager() = default;
};

#endif // SAVE_GAME_MANAGER_HPP
