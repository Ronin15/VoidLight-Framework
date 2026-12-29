# SaveGameManager

**Code:** `include/managers/SaveGameManager.hpp`, `src/managers/SaveGameManager.cpp`

**Singleton Access:** Use `SaveGameManager::Instance()` to access the manager.

## Overview

The SaveGameManager is a comprehensive save and load system designed for the VoidLight-Framework. It provides robust file management, binary save format with version control, and seamless integration with the engine's BinarySerializer system. The manager handles everything from slot-based saves to custom file naming, with full cross-platform compatibility.

## Table of Contents

- [Key Features](#key-features)
- [Architecture](#architecture)
- [API Reference](#api-reference)
- [Usage Examples](#usage-examples)
- [Save File Format](#save-file-format)
- [Directory Structure](#directory-structure)
- [Error Handling](#error-handling)
- [Performance](#performance)
- [Integration Guide](#integration-guide)
- [Testing](#testing)
- [Best Practices](#best-practices)

## Key Features

### Core Functionality
- **Binary Save Format**: Custom binary format with "FORGESAVE" signature and version control
- **Slot Management**: Save/load to numbered slots (1-N) with standardized naming conventions. Play uses `kCurrentPlaySlot` (1).
- **File Operations**: Direct file saving/loading with custom filenames and full path control
- **Metadata Extraction**: Retrieve save information without loading full game state (timestamps, player position, level)
- **File Validation**: Verify save file integrity and format compatibility
- **Directory Management**: Automatic save directory creation with write permission validation

### Safety & Reliability
- **Error Handling**: Comprehensive error checking with detailed logging and exception safety
- **Memory Safety**: RAII principles with smart pointers and automatic resource cleanup
- **Cross-Platform**: Full Windows, macOS, and Linux compatibility with filesystem operations
- **Thread Safety**: Safe singleton pattern with proper cleanup coordination
- **Validation**: Save file format verification and corruption detection

### Performance Features
- **Fast Binary I/O**: Uses optimized BinarySerializer for all data operations
- **Lazy Loading**: Metadata extraction without full game state loading
- **Efficient Directory Operations**: Optimized file listing and validation
- **Memory Management**: Smart pointer usage throughout with automatic cleanup

## Architecture

### Class Structure

```cpp
class SaveGameManager {
    // Singleton pattern with proper cleanup
    static SaveGameManager& Instance();
    
    // Core save/load operations
    bool save(const std::string& saveFileName, const Player& player);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session,
        const HealthSaveBlob& health);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session,
        const HealthSaveBlob& health, const StanceSaveBlob& stance);
    bool save(const std::string& saveFileName, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session,
        const HealthSaveBlob& health, const StanceSaveBlob& stance,
        const TrackedMemorySaveBlob& memories);
    bool load(const std::string& saveFileName, Player& player) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session,
        HealthSaveBlob& health) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session,
        HealthSaveBlob& health, StanceSaveBlob& stance) const;
    bool load(const std::string& saveFileName, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session,
        HealthSaveBlob& health, StanceSaveBlob& stance,
        TrackedMemorySaveBlob& memories) const;
    
    // Slot-based operations  
    bool saveToSlot(int slotNumber, const Player& player);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session,
        const HealthSaveBlob& health);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session,
        const HealthSaveBlob& health, const StanceSaveBlob& stance);
    bool saveToSlot(int slotNumber, const Player& player,
        const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
        const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
        const InventorySaveBlob& inventories, const SessionSaveBlob& session,
        const HealthSaveBlob& health, const StanceSaveBlob& stance,
        const TrackedMemorySaveBlob& memories);
    bool loadFromSlot(int slotNumber, Player& player) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session,
        HealthSaveBlob& health) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session,
        HealthSaveBlob& health, StanceSaveBlob& stance) const;
    bool loadFromSlot(int slotNumber, Player& player,
        DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
        TrackedActorSaveBlob& actors, WorldSaveBlob& world,
        InventorySaveBlob& inventories, SessionSaveBlob& session,
        HealthSaveBlob& health, StanceSaveBlob& stance,
        TrackedMemorySaveBlob& memories) const;
    
    // File management
    bool deleteSave(const std::string& saveFileName) const;
    bool deleteSlot(int slotNumber) const;
    
    // Information and validation
    std::vector<std::string> getSaveFiles() const;
    SaveGameData getSaveInfo(const std::string& saveFileName) const;
    std::vector<SaveGameData> getAllSaveInfo() const;
    bool saveExists(const std::string& saveFileName) const;
    bool slotExists(int slotNumber) const;
    bool isValidSaveFile(const std::string& saveFileName) const;
    
    // Configuration
    void setSaveDirectory(const std::string& directory);
    void clean();
};
```

### Data Structures

```cpp
// Save file header - written at the beginning of each save file
struct SaveGameHeader {
    char signature[9]{'F', 'O', 'R', 'G', 'E', 'S', 'A', 'V', 'E'}; // "FORGESAVE"
    uint32_t version{10};                                             // Writer version; versions 1–9 still load
    time_t timestamp{0};                                              // Save timestamp
    uint32_t dataSize{0};                                            // Size of data section
};

// Discovery tail after the player fields. An empty worldId is what the
// two-argument save writes. SaveGameManager returns this blob; it does not
// apply it to WorldData.
struct DiscoverySaveBlob {
    std::string worldId;
    uint16_t chunksX{0};
    uint16_t chunksY{0};
    std::vector<uint8_t> bytes;
};

// Version-3 standing tail after discovery. An empty worldId is what a
// two- or three-argument save writes. SaveGameManager returns this blob;
// it does not apply it to EDM or AIManager.
struct PlayerStandingSaveBlob {
    std::string worldId;
    std::array<int8_t, 16> scores{};
};

// Version-4/5/9 actor tail after standing. An empty worldId is what a two-,
// three-, or four-argument save writes. SaveGameManager returns this blob;
// it does not apply it to WorldManager, AIManager, EDM, or CreatureNeed.
// Versions 5 and later append dead after needPressure. Version 4 loads with dead = 0.
// Version 9 appends breedingCooldown after dead. Versions <= 8 load with 0.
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
    float breedingCooldown{0.0f};
};

struct TrackedActorSaveBlob {
    std::string worldId;
    std::vector<TrackedActorSaveRecord> records;
};

// Version-6 world tail after actors. Empty worldId is a shorter save.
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
    WorldGenerationConfig config{};
    std::vector<HarvestableDepletionSaveRecord> harvestables;
    std::vector<ScarceCellSaveRecord> scarceCells;
    uint32_t herdRecordVersion{1};
    std::vector<AnonymousHerdSaveRecord> herds;
};

// Version-7 inventory tail after the world tail. Empty worldId is a shorter save.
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

// Version-8 session tail after the inventory tail. Empty worldId is a shorter save.
struct SessionSaveBlob {
    std::string worldId;
    uint32_t blockVersion{1};
    float hour{0.0f};
    int32_t day{0};
    float totalGameSeconds{0.0f};
    uint8_t season{0};
    uint8_t weather{0};
};

struct HealthActorSaveRecord {
    uint32_t actorId{0};
    float health{0.0f};
};

struct HealthSaveBlob {
    std::string worldId;
    uint32_t blockVersion{1};
    uint8_t hasPlayer{0};
    float playerHealth{0.0f};
    std::vector<HealthActorSaveRecord> records;
};

struct StanceRecoverySaveCell {
    float lastDisturbGameTime{0.0f};
    uint8_t peaceActs{0};
    uint8_t armed{0};
};

struct StanceSaveBlob {
    std::string worldId;
    uint32_t blockVersion{1};
    uint8_t stanceCount{16};
    std::array<std::array<uint8_t, 16>, 16> cells{};
    std::array<std::array<StanceRecoverySaveCell, 16>, 16> recovery{};
};

// Version-10 memory tail after the stance tail. Empty worldId is a shorter save.
// SaveGameManager returns the blob; the caller restores it.
// Wildlife do not write this tail. Later memory fields append by bumping
// blockVersion. blockVersion 1 is the Slice 36 layout.
enum class MemorySubjectKind : uint8_t {
    None = 0,
    Player = 1,
    TrackedActor = 2
};

struct MemorySubjectSaveKey {
    uint8_t kind{0};
    uint32_t actorId{0};
};

struct MemoryEntrySaveRecord {
    MemorySubjectSaveKey subject{};
    Vector2D location{};
    float timestamp{0.0f};
    float value{0.0f};
    uint8_t type{0};
    uint8_t importance{0};
    uint8_t flags{0};
};

struct TrackedMemorySaveRecord {
    uint32_t actorId{0};
    float aggression{0.0f};
    float fear{0.0f};
    float curiosity{0.0f};
    float suspicion{0.0f};
    float bravery{0.5f};
    float personalityAggression{0.5f};
    float composure{0.5f};
    float loyalty{0.5f};
    MemorySubjectSaveKey lastAttacker{};
    MemorySubjectSaveKey lastTarget{};
    float lastCombatTime{0.0f};
    float totalDamageReceived{0.0f};
    float totalDamageDealt{0.0f};
    uint8_t combatEncounters{0};
    uint16_t memoryCount{0};
    uint8_t nextInlineSlot{0};
    std::array<MemoryEntrySaveRecord, 6> memories{};
    uint16_t locationCount{0};
    std::array<Vector2D, 4> locationHistory{};
    std::vector<MemoryEntrySaveRecord> overflow;
};

struct TrackedMemorySaveBlob {
    std::string worldId;
    uint32_t blockVersion{1};
    std::vector<TrackedMemorySaveRecord> records;
};

// Metadata structure for save file information
struct SaveGameData {
    std::string saveName{};       // Save file name
    std::string timestamp{};      // Human-readable timestamp
    int playerLevel{0};           // Player level (reserved for future use)
    float playerHealth{100.0f};   // Player health (reserved for future use)
    float playerXPos{0.0f};       // Player X position
    float playerYPos{0.0f};       // Player Y position  
    std::string currentLevel{};   // Current game level ID
};
```

## API Reference

### Core Save/Load Operations

#### `bool save(const std::string& saveFileName, const Player& player)`

Saves player data to a custom-named file. Writes version 10 with an empty discovery blob, an empty standing blob, an empty actor blob, an empty world blob, an empty inventory blob, and empty session, health, stance, and memory blobs.

**Parameters:**
- `saveFileName`: Name of the save file (e.g., "my_save.dat")
- `player`: Player object to save

**Returns:** `true` if save successful, `false` otherwise

**Example:**
```cpp
SaveGameManager& saveManager = SaveGameManager::Instance();
if (saveManager.save("checkpoint1.dat", player)) {
    SAVEGAME_INFO("Game saved successfully");
} else {
    SAVEGAME_ERROR("Failed to save game");
}
```

#### `bool load(const std::string& saveFileName, Player& player) const`

Loads player data from a save file. A version-2 through version-10 discovery tail is read and discarded. A version-3 through version-10 standing tail is also read and discarded. A version-4 through version-10 actor tail is read and discarded. A version-6 through version-10 world tail is read and discarded. A version-7 through version-10 inventory tail is read and discarded. A version-8 through version-10 session, health, and stance tail is read and discarded. A version-10 memory tail is read and discarded.

**Parameters:**
- `saveFileName`: Name of the save file to load
- `player`: Player object to populate with loaded data

**Returns:** `true` if load successful, `false` otherwise

**Example:**
```cpp
if (saveManager.load("checkpoint1.dat", player)) {
    SAVEGAME_INFO("Game loaded successfully");
    // Player position, state, and properties have been restored
} else {
    SAVEGAME_ERROR("Failed to load game");
}
```

### Slot-Based Operations

#### `bool saveToSlot(int slotNumber, const Player& player)`

Saves player data to a numbered slot. Writes version 10 with an empty discovery blob, an empty standing blob, an empty actor blob, an empty world blob, an empty inventory blob, and empty session, health, stance, and memory blobs.

**Parameters:**
- `slotNumber`: Slot number (must be >= 1)
- `player`: Player object to save

**File naming:** Creates files like "save_slot_1.dat", "save_slot_2.dat", etc.

**Example:**
```cpp
// Save to slot 1
if (saveManager.saveToSlot(1, player)) {
    SAVEGAME_INFO("Saved to slot 1");
}

// Save to slot 5
if (saveManager.saveToSlot(5, player)) {
    SAVEGAME_INFO("Saved to slot 5");
}
```

#### `bool loadFromSlot(int slotNumber, Player& player)`

Loads player data from a numbered slot. A version-2 through version-10 discovery tail is read and discarded. A version-3 through version-10 standing tail is also read and discarded. A version-4 through version-10 actor tail is read and discarded. A version-6 through version-10 world tail is read and discarded. A version-7 through version-10 inventory tail is read and discarded. A version-8 through version-10 session, health, and stance tail is read and discarded. A version-10 memory tail is read and discarded.

**Parameters:**
- `slotNumber`: Slot number to load from (must be >= 1)
- `player`: Player object to populate

**Example:**
```cpp
if (saveManager.loadFromSlot(1, player)) {
    SAVEGAME_INFO("Loaded from slot 1");
} else {
    SAVEGAME_WARN("Slot 1 is empty or corrupted");
}
```

### File Management

#### `bool deleteSave(const std::string& saveFileName) const`

Deletes a save file.

**Parameters:**
- `saveFileName`: Name of save file to delete

**Returns:** `true` if deletion successful, `false` otherwise

#### `bool deleteSlot(int slotNumber)`

Deletes a save slot.

**Parameters:**
- `slotNumber`: Slot number to delete (must be >= 1)

**Example:**
```cpp
if (saveManager.deleteSlot(3)) {
    SAVEGAME_INFO("Slot 3 deleted");
} else {
    SAVEGAME_WARN("Slot 3 doesn't exist or couldn't be deleted");
}
```

### Information and Validation

#### `std::vector<std::string> getSaveFiles() const`

Returns a list of all valid save files in the save directory.

**Returns:** Vector of save file names (e.g., {"save_slot_1.dat", "checkpoint.dat"})

**Example:**
```cpp
auto saveFiles = saveManager.getSaveFiles();
for (const auto& file : saveFiles) {
    SAVEGAME_INFO("Found save file: " + file);
}
```

#### `SaveGameData getSaveInfo(const std::string& saveFileName) const`

Extracts metadata from a save file without loading the full game state.

**Parameters:**
- `saveFileName`: Save file to examine

**Returns:** `SaveGameData` structure with metadata

**Example:**
```cpp
SaveGameData info = saveManager.getSaveInfo("save_slot_1.dat");
if (!info.saveName.empty()) {
    SAVEGAME_INFO("Save timestamp: " + info.timestamp);
    SAVEGAME_INFO("Player position: (" + std::to_string(info.playerXPos) + 
                  ", " + std::to_string(info.playerYPos) + ")");
    SAVEGAME_INFO("Current level: " + info.currentLevel);
}
```

#### `std::vector<SaveGameData> getAllSaveInfo() const`

Gets metadata for all save files in the directory.

**Returns:** Vector of `SaveGameData` structures

**Example:**
```cpp
auto allSaves = saveManager.getAllSaveInfo();
for (const auto& save : allSaves) {
    std::cout << "Save: " << save.saveName 
              << " | Time: " << save.timestamp 
              << " | Level: " << save.currentLevel << std::endl;
}
```

#### `bool saveExists(const std::string& saveFileName) const`

Checks if a save file exists.

#### `bool slotExists(int slotNumber) const`

Checks if a save slot exists.

#### `bool isValidSaveFile(const std::string& saveFileName) const`

Validates if a file is a valid save file by checking the header signature.

### Configuration

#### `void setSaveDirectory(const std::string& directory)`

Sets the base directory for save files. Creates the directory structure if it doesn't exist.

**Parameters:**
- `directory`: Base directory path (default: "res")

**Directory structure created:**
- `{directory}/game_saves/` - Where save files are stored

**Example:**
```cpp
// Use custom save directory
saveManager.setSaveDirectory("/home/user/mygame_saves");

// Use default directory (res/game_saves/)
saveManager.setSaveDirectory("res");
```

## Usage Examples

### Basic Save/Load

```cpp
#include "managers/SaveGameManager.hpp"

void gameStateSave() {
    SaveGameManager& saveManager = SaveGameManager::Instance();
    
    // Save current game state
    if (saveManager.save("quicksave.dat", player)) {
        showMessage("Game saved!");
    } else {
        showError("Save failed!");
    }
}

void gameStateLoad() {
    SaveGameManager& saveManager = SaveGameManager::Instance();
    
    // Load game state
    if (saveManager.load("quicksave.dat", player)) {
        showMessage("Game loaded!");
        // Player is now at saved position with saved state
    } else {
        showError("Load failed!");
    }
}
```

### Slot-Based Save System

```cpp
class SaveSlotUI {
private:
    SaveGameManager& m_saveManager = SaveGameManager::Instance();
    
public:
    void displaySaveSlots() {
        auto allSaves = m_saveManager.getAllSaveInfo();
        
        for (int slot = 1; slot <= 10; ++slot) {
            if (m_saveManager.slotExists(slot)) {
                SaveGameData info = m_saveManager.getSaveInfo(
                    "save_slot_" + std::to_string(slot) + ".dat");
                
                std::cout << "Slot " << slot << ": " << info.timestamp 
                          << " (Level: " << info.currentLevel << ")" << std::endl;
            } else {
                std::cout << "Slot " << slot << ": [Empty]" << std::endl;
            }
        }
    }
    
    void saveToSlot(int slot) {
        if (m_saveManager.saveToSlot(slot, player)) {
            showMessage("Saved to slot " + std::to_string(slot));
        } else {
            showError("Failed to save to slot " + std::to_string(slot));
        }
    }
    
    void loadFromSlot(int slot) {
        if (!m_saveManager.slotExists(slot)) {
            showError("Slot " + std::to_string(slot) + " is empty");
            return;
        }
        
        if (m_saveManager.loadFromSlot(slot, player)) {
            showMessage("Loaded from slot " + std::to_string(slot));
        } else {
            showError("Failed to load from slot " + std::to_string(slot));
        }
    }
};
```

### Save File Management

```cpp
class SaveFileManager {
private:
    SaveGameManager& m_saveManager = SaveGameManager::Instance();
    
public:
    void listAllSaves() {
        auto saveFiles = m_saveManager.getSaveFiles();
        
        if (saveFiles.empty()) {
            std::cout << "No save files found." << std::endl;
            return;
        }
        
        std::cout << "Found " << saveFiles.size() << " save files:" << std::endl;
        for (const auto& file : saveFiles) {
            SaveGameData info = m_saveManager.getSaveInfo(file);
            std::cout << "- " << file << " (" << info.timestamp << ")" << std::endl;
        }
    }
    
    void cleanupOldSaves() {
        auto allSaves = m_saveManager.getAllSaveInfo();
        
        // Sort by timestamp and keep only the 5 most recent
        // This is a simplified example - you'd implement proper timestamp comparison
        if (allSaves.size() > 5) {
            // Delete older saves (implementation depends on your timestamp format)
            for (size_t i = 5; i < allSaves.size(); ++i) {
                m_saveManager.deleteSave(allSaves[i].saveName);
                SAVEGAME_INFO("Deleted old save: " + allSaves[i].saveName);
            }
        }
    }
    
    bool backupSave(const std::string& saveFileName) {
        if (!m_saveManager.saveExists(saveFileName)) {
            return false;
        }
        
        // Create backup copy with timestamp
        auto now = std::time(nullptr);
        std::string backupName = saveFileName + ".backup." + std::to_string(now);
        
        // Load and re-save to create backup
        Player tempPlayer;
        if (m_saveManager.load(saveFileName, tempPlayer)) {
            return m_saveManager.save(backupName, tempPlayer);
        }
        
        return false;
    }
};
```

## Save File Format

### Binary File Structure

Each save file follows this format:

```
[Header Section - Fixed Size]
├── Signature: "FORGESAVE" (9 bytes)
├── Version: uint32_t (4 bytes) 
├── Timestamp: time_t (8 bytes)
└── Data Size: uint32_t (4 bytes)

[Data Section - Variable Size]
├── Player Position: Vector2D (8 bytes)
│   ├── X: float (4 bytes)
│   └── Y: float (4 bytes)
├── Texture ID: String (length-prefixed)
│   ├── Length: uint32_t (4 bytes)
│   └── Data: char[] (variable)
├── Current State: String (length-prefixed)
│   ├── Length: uint32_t (4 bytes)
│   └── Data: char[] (variable)
├── Level ID: String (length-prefixed)
│   ├── Length: uint32_t (4 bytes)
│   └── Data: char[] (variable)
├── Discovery tail (versions 2, 3, 4, 5, 6, 7, 8, 9, and 10; absent in version 1)
│   ├── World id: length-prefixed string
│   ├── chunksX, chunksY: uint16_t each
│   └── byteCount: uint32_t, then that many packed discovery bytes
├── Standing tail (versions 3, 4, 5, 6, 7, 8, 9, and 10; absent in versions 1 and 2)
│   ├── World id: length-prefixed string
│   ├── scoreCount: uint8_t (must be 16)
│   └── scores: int8_t[16]
├── Actor tail (versions 4, 5, 6, 7, 8, 9, and 10; absent in versions 1, 2, and 3)
    ├── World id: length-prefixed string
    ├── recordCount: uint32_t (0..256)
    └── records[recordCount]:
        id uint32_t (never 0), nameLength uint8_t (0..32), name bytes,
        category uint8_t, typeId uint8_t, subtypeId uint8_t, faction uint8_t,
        posX float, posY float, relationScore int8_t, hasNeed uint8_t (0 or 1),
        needPressure float (written only when hasNeed == 1),
        dead uint8_t (version 5, 6, 7, 8, 9, and 10; always written; 0 or 1),
        breedingCooldown float (version 9 and 10; finite and >= 0; versions <= 8 load 0)
├── World tail (versions 6, 7, 8, 9, and 10)
│   ├── World id: length-prefixed string (empty = empty block)
│   ├── blockVersion: uint32_t (writer 1; other values fail)
│   ├── width, height, seed: int32_t
│   ├── elevationFrequency, humidityFrequency, waterLevel, mountainLevel: float (finite)
│   ├── populate: uint8_t 0 or 1
│   ├── harvestableCount: uint32_t (0..65536)
│   └── harvestable records: tileX int32, tileY int32, harvestType uint8
│       (`< HarvestType::COUNT`), resourceId length-prefixed (1..64),
│       remainingRespawn float (finite, >= 0)
│   ├── scarceCount: uint32_t (0..4096)
│   └── scarce records: cellX, cellY int32; centerX, centerY float (finite)
│   ├── herdRecordVersion: uint32_t (writer 1)
│   ├── herdCount: uint32_t (0..256)
│   └── herd records: typeId uint8, subtypeId uint8, posX float (finite), posY float (finite),
│       relationScore int8, reserved uint8[16] (bytes 0..3 anonymous breeding cooldown;
│       bytes 4..15 stay 0)
├── Inventory tail (versions 7, 8, 9, and 10)
│   ├── World id: length-prefixed string (empty = shorter save)
│   ├── blockVersion: uint32_t (writer 1; other values fail)
│   ├── hasPlayer: uint8_t 0 or 1
│   ├── if hasPlayer == 1: slotCount uint16_t (1..20), then slots
│   │     resourceId length-prefixed (empty = empty slot; else 1..64),
│   │     quantity int16_t (0 iff resourceId empty; else > 0)
│   ├── recordCount: uint32_t (0..256)
│   └── records[recordCount]: actorId uint32_t (never 0; unique),
│         slotCount uint16_t (1..20), then the same slot layout
├── Session tail (versions 8, 9, and 10)
│   ├── World id: length-prefixed string (empty = shorter save)
│   ├── blockVersion: uint32_t (writer 1; other values fail)
│   ├── hour: float (finite, [0, 24))
│   ├── day: int32_t (>= 1)
│   ├── totalGameSeconds: float (finite, >= 0)
│   ├── season: uint8_t (0..3)
│   └── weather: uint8_t (0..6; Custom fails)
├── Health tail (versions 8, 9, and 10)
│   ├── World id: length-prefixed string (empty = shorter save)
│   ├── blockVersion: uint32_t (writer 1; other values fail)
│   ├── hasPlayer: uint8_t 0 or 1
│   ├── if hasPlayer == 1: playerHealth float (finite, > 0)
│   ├── recordCount: uint32_t (0..256)
│   └── records[recordCount]: actorId uint32_t (never 0; unique),
│         health float (finite, > 0)
├── Stance tail (versions 8, 9, and 10)
│   ├── World id: length-prefixed string (empty = shorter save)
│   ├── blockVersion: uint32_t (writer 1; other values fail)
│   ├── stanceCount: uint8_t (must be 16)
│   ├── cells: uint8_t[16][16] (FactionStance 0..2; diagonal Allied)
│   └── recovery[16][16]: lastDisturbGameTime float (finite),
│         peaceActs uint8, armed uint8 0 or 1
└── Memory tail (version 10)
    ├── World id: length-prefixed string (empty = shorter save)
    ├── blockVersion: uint32_t (writer 1; other values fail)
    ├── recordCount: uint32_t (0..256)
    └── records[recordCount]: actorId uint32_t (never 0; unique),
          aggression, fear, curiosity, suspicion float (finite, [0, 1]),
          bravery, personalityAggression, composure, loyalty float (finite, [0, 1]),
          lastAttacker, lastTarget: kind uint8 (0..2), actorId uint32
            (`TrackedActor` requires nonzero actorId),
          lastCombatTime, totalDamageReceived, totalDamageDealt float (finite),
          combatEncounters uint8, memoryCount uint16, nextInlineSlot uint8 (0..5),
          six inline entries: subject key, location Vector2D, timestamp float,
            value float, type uint8 (`< MemoryType::COUNT`), importance uint8, flags uint8,
          locationCount uint16 (0..4), four Vector2D locations,
          overflowCount uint32 (0..50), then overflow entries with the same layout
```

Slot order on disk is physical order, including empty holes.

A discovery blob larger than 65536 bytes fails `save`. `byteCount` above 65536 fails the load. Writers emit `scoreCount` 16. A version-3, version-4, version-5, version-6, version-7, version-8, version-9, or version-10 load with `scoreCount != 16`, or a truncated standing tail, fails. Save rejects `recordCount > 256`, `id == 0`, `nameLength > 32`, `hasNeed` other than 0 or 1, `dead` other than 0 or 1, `breedingCooldown` that is not finite or `< 0`, or a duplicate id. Load fails on those same record faults, on `recordCount > 256`, on `category > 2`, or on a truncated actor tail. A version-5, version-6, version-7, version-8, version-9, or version-10 load fails when `dead` is not 0 or 1. A version-9 or version-10 load fails when `breedingCooldown` is not finite or `< 0`. A version-4 actor record loads with `dead = 0`. Versions `<= 8` load actor `breedingCooldown` as 0. A version-4, version-5, version-6, version-7, version-8, version-9, or version-10 file with `recordCount == 0` loads. Versions 1, 2, 3, 4, 5, 6, 7, 8, 9, and 10 load. Any other version fails before the player fields are applied. Save fails on a harvestable count above 65536, a scarce count above 4096, a herd count above 256, `harvestType >= COUNT`, a resource id length outside 1–64, or a remaining respawn that is negative or not finite. A non-empty world blob also fails `save` on `blockVersion != 1`, `herdRecordVersion != 1`, or width or height `<= 0`. A version-6, version-7, version-8, version-9, or version-10 load fails on those same count and field faults, on `blockVersion != 1`, `herdRecordVersion != 1`, `populate` other than 0 or 1, width or height `<= 0` when `worldId` is non-empty, a truncated world tail, or a non-finite generation, scarce-center, or herd-pose float. An empty world `worldId` is a valid shorter save. Save fails on inventory `recordCount > 256`, `actorId == 0`, duplicate `actorId`, `hasPlayer` other than 0 or 1, `slotCount` outside 1–20, occupied `resourceId` length outside 1–64, empty id with nonzero quantity, occupied id with quantity `<= 0`, or a non-empty inventory blob with `blockVersion != 1`. A version-7, version-8, version-9, or version-10 load fails on those same faults, on a truncated inventory tail, or on inventory `blockVersion != 1`. An empty inventory `worldId` is a valid shorter save. Save fails on a non-empty session blob with `blockVersion != 1`, hour outside `[0, 24)` or not finite, `day < 1`, total seconds negative or not finite, `season > 3`, or `weather > 6`. A version-8, version-9, or version-10 load fails on a truncated session tail or on session `blockVersion != 1`. When session `worldId` is non-empty, load also fails on those same session field faults. An empty session `worldId` skips hour, day, total, season, and weather validation. An empty session `worldId` writes `blockVersion` 1 and zeros. Save fails on health `recordCount > 256`, `actorId == 0`, duplicate `actorId`, `hasPlayer` other than 0 or 1, player or actor health that is not finite or `<= 0`, or a non-empty health blob with `blockVersion != 1`. A version-8, version-9, or version-10 load always validates the health tail, including when `worldId` is empty, and fails on those same health faults or a truncated health tail. Save fails on stance `stanceCount != 16`, a cell outside 0..2, a diagonal that is not Allied, a non-finite recovery time, `armed` other than 0 or 1, or a non-empty stance blob with `blockVersion != 1`. A version-8, version-9, or version-10 load fails on a truncated stance tail, stance `blockVersion != 1`, or `stanceCount != 16`. When stance `worldId` is non-empty, load also fails on those same stance field faults. An empty stance `worldId` skips cell, diagonal, recovery, and `armed` validation. Save fails on a non-empty memory blob with `blockVersion != 1`, `recordCount > 256`, `actorId == 0`, duplicate `actorId`, an emotion or personality float outside `[0, 1]` or not finite, a non-finite combat time, damage total, timestamp, value, or location, `type >= COUNT`, subject `kind > 2`, `TrackedActor` with `actorId == 0`, `nextInlineSlot >= 6`, `locationCount > 4`, or overflow count `> 50`. A version-10 load always validates memory `blockVersion == 1`, including when `worldId` is empty, and fails on a truncated memory tail, `recordCount > 256`, overflow count `> 50`, a duplicate `actorId`, or those same record faults. An empty memory `worldId` writes `blockVersion` 1 and count 0. Versions 1–10 load. Any other version fails before the player fields are applied. Load applies player fields only after the full slot is read, so a failed load leaves the pre-load player position. Callers honor the `false` return; a failed load may leave discovery, standing, actor, world, inventory, session, health, stance, or memory out-parameters partially filled.

| Version | Player | Discovery blob | Standing blob | Actor blob | World blob | Inventory blob | Session / health / stance | Memory blob |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | loads | empty | empty (`worldId` empty, scores 0) | empty (`worldId` empty, no records) | empty | empty | empty | empty |
| 2 | loads | required complete tail | empty | empty | empty | empty | empty | empty |
| 3 | loads | required complete tail | required complete tail | empty | empty | empty | empty | empty |
| 4 | loads | required complete tail | required complete tail | required complete actor tail; `dead` loads as 0 | empty | empty | empty | empty |
| 5 | loads | required complete tail | required complete tail | required complete actor tail with `dead` | empty | empty | empty | empty |
| 6 | loads | required complete tail | required complete tail | required complete actor tail with `dead` | required complete world tail | empty | empty | empty |
| 7 | loads | required complete tail | required complete tail | required complete actor tail with `dead` | required complete world tail | required complete inventory tail | empty | empty |
| 8 | loads | required complete tail | required complete tail | required complete actor tail with `dead`; `breedingCooldown` loads as 0 | required complete world tail | required complete inventory tail | required complete tails | empty |
| 9 | loads | required complete tail | required complete tail | required complete actor tail with `dead` and `breedingCooldown` | required complete world tail | required complete inventory tail | required complete tails | empty |
| 10 | loads | required complete tail | required complete tail | required complete actor tail with `dead` and `breedingCooldown` | required complete world tail | required complete inventory tail | required complete tails | required complete memory tail |

The two-argument `save` and `saveToSlot` write version 10 with empty discovery, standing, actor, world, inventory, session, health, stance, and memory blobs. The three-argument overloads write the discovery blob and empty later blobs. The four-argument overloads pass `PlayerStandingSaveBlob` through and write empty later blobs. The five-argument overloads pass `TrackedActorSaveBlob` through and write empty later blobs. The six-argument overloads pass `WorldSaveBlob` through and write empty later blobs. The seven-argument overloads pass `InventorySaveBlob` through and write empty session, health, stance, and memory blobs. The eight-argument overloads pass `SessionSaveBlob` through. The nine-argument overloads pass `HealthSaveBlob` through. The ten-argument overloads pass `StanceSaveBlob` through and write an empty memory blob. The eleven-argument overloads pass `TrackedMemorySaveBlob` through. The two-argument `load` and `loadFromSlot` read a present discovery, standing, actor, world, inventory, session, health, stance, or memory tail and discard it. The three-argument load overloads return discovery and discard later tails. The four-argument load overloads return discovery and standing and discard later tails. The five-argument load overloads return discovery, standing, and actors and discard later tails. The six-argument load overloads return discovery, standing, actors, and world and discard later tails. The seven-argument load overloads return inventory and discard version-8, version-9, and version-10 tails. The eight-argument load overloads return the session blob. The nine-argument load overloads return the health blob. The ten-argument load overloads return the stance blob and discard the version-10 memory tail. The eleven-argument load overloads return all nine blobs. Versions 1–3 return an empty actor blob. Versions 1–5 return an empty world blob. Versions 1–6 return an empty inventory blob. Versions 1–7 return empty session, health, and stance blobs. Versions 1–9 return an empty memory blob. Version 4 actor records load with `dead = 0`. Versions `<= 8` load actor `breedingCooldown` as 0. `GamePlayState` is the production caller of the eleven-argument `saveToSlot` and `loadFromSlot` overloads for slot `kCurrentPlaySlot`. Pause Save and Pause/Main Menu Load invoke that caller.

`SaveGameManager` returns blobs. It does not call `WorldManager`, `AIManager`, `EntityDataManager`, `GameTimeManager`, `WeatherController`, `CreatureNeed`, `HarvestRespawn`, or `WorldPopulation`. Applying discovery is `WorldData::restoreDiscovery` ([Minimap](../ui/Minimap.md)). Applying standing is `AIManager::restorePlayerFactionStanding` ([AIManager](../ai/AIManager.md)). Capture and restore of the actor blob are `VoidLight::captureTrackedActors` and `VoidLight::restoreTrackedActors` ([World Population](../world/WorldPopulation.md)). Harvest capture is `HarvestRespawn::copyDepletedSaveRecords` and `copyScarceAreas`. Harvest restore is `HarvestRespawn::restoreWorldHarvest`. Generation config capture is `WorldManager::copyGenerationConfig`. Herd capture and restore are `captureAnonymousHerds` and `restoreAnonymousHerds` ([World Population](../world/WorldPopulation.md)). Inventory capture and restore are `captureInventories`, `restoreTrackedInventories`, and `restorePlayerInventory` ([World Population](../world/WorldPopulation.md)). Health capture and restore are `captureHealth`, `restoreTrackedHealth`, and `restorePlayerHealth`. Clock restore is `GameTimeManager::restoreSessionClock`. Weather fact restore is `AIManager::setCurrentWeather` plus `EventManager::changeWeather`. Stance capture and restore are `AIManager::captureFactionStances` and `restoreFactionStances`. Memory capture and restore are `VoidLight::captureTrackedMemories` and `VoidLight::restoreTrackedMemories` ([World Population](../world/WorldPopulation.md), [NPC Memory](../ai/NPCMemory.md)). The actor, world, inventory, session, health, stance, and memory blocks each carry their own `worldId`. Standing match stays on `PlayerStandingSaveBlob::worldId`. `extractSaveInfo` stops after the level id.

### Version Control

The save format includes version control for backward compatibility:

- **Version 1**: Player position, texture ID, state, and level ID. Still loads. No discovery tail, no standing tail, and no actor tail.
- **Version 2**: Same player prefix, then the discovery tail. Still loads. No standing tail and no actor tail.
- **Version 3**: Same player prefix and discovery tail, then the standing tail. Still loads. No actor tail. Actor restore sees an empty blob.
- **Version 4**: Same player prefix, discovery tail, and standing tail, then the actor tail without `dead`. Still loads. Actor records load with `dead = 0`.
- **Version 5**: Same player prefix, discovery tail, standing tail, and actor tail, then `uint8_t dead` after `needPressure`. `dead` is always written and must be 0 or 1. Still loads. World blob is empty.
- **Version 6**: Same player prefix and version-5 tails, then the world tail. Still loads. Inventory blob is empty.
- **Version 7**: Same player prefix and version-6 tails, then the inventory tail. Still loads. Session, health, and stance blobs are empty.
- **Version 8**: Same player prefix and version-7 tails, then the session, health, and stance tails. Still loads. Actor records load with `breedingCooldown = 0`.
- **Version 9**: Same player prefix and version-8 tails, then `float breedingCooldown` after `dead` on each actor record. Anonymous herd reserved bytes `0..3` hold cooldown remaining. `herdRecordVersion` stays 1. Still loads. Memory blob is empty.
- **Version 10**: Current writer. Same player prefix and version-9 tails, then the memory tail after stance. `blockVersion` 1 is the Slice 36 layout. A later memory field appends by bumping `blockVersion`. Shorter saves write an empty memory `worldId`. Versions 1–9 load with an empty memory blob.
- **Any other version**: Load fails before the player fields are applied. The header layout itself is unchanged.

### Data Serialization

All data is serialized using the engine's BinarySerializer system:

```cpp
// Position serialization (Vector2D implements ISerializable)
writer->writeSerializable(player.getPosition());

// String serialization with length prefix
writer->writeString(player.getTextureID());
writer->writeString(player.getCurrentStateName());
writer->writeString(levelID);
```

## Directory Structure

### Default Layout

```
project_root/
├── res/                          # Base save directory (default)
│   └── game_saves/              # Actual save file directory
│       ├── save_slot_1.dat      # Slot-based saves
│       ├── save_slot_2.dat
│       ├── checkpoint1.dat      # Custom saves
│       ├── quicksave.dat
│       └── autosave.dat
├── bin/
└── src/
```

### Custom Directory Configuration

```cpp
// Configure custom save directory
saveManager.setSaveDirectory("/home/user/MyGame/saves");

// Results in:
// /home/user/MyGame/saves/game_saves/*.dat
```

### Directory Creation

The SaveGameManager automatically:
1. Creates the base directory if it doesn't exist
2. Creates the `game_saves` subdirectory
3. Validates write permissions with a test file
4. Provides detailed error logging if creation fails

## Error Handling

### Comprehensive Error Checking

The SaveGameManager provides detailed error handling with logging:

```cpp
bool SaveGameManager::save(const std::string& saveFileName, const Player& player) {
    try {
        // Directory validation
        if (!ensureSaveDirectoryExists()) {
            SAVEGAME_ERROR("Failed to ensure save directory exists!");
            return false;
        }

        // File operations with error checking
        std::ofstream file(fullPath, std::ios::binary | std::ios::out);
        if (!file.is_open()) {
            SAVEGAME_ERROR("Could not open file " + fullPath + " for writing!");
            return false;
        }

        // Serialization with validation
        if (!writer->writeSerializable(player.getPosition())) {
            SAVEGAME_ERROR("Failed to write player position");
            file.close();
            return false;
        }

        // Success logging
        SAVEGAME_INFO("Save successful: " + saveFileName);
        return true;
        
    } catch (const std::exception& e) {
        SAVEGAME_ERROR("Error saving game: " + std::string(e.what()));
        return false;
    }
}
```

### Error Categories

1. **File System Errors**:
   - Directory creation failures
   - File permission issues
   - Disk space problems

2. **Format Errors**:
   - Invalid save file signatures
   - Corrupted save data
   - Version mismatch

3. **Serialization Errors**:
   - BinarySerializer failures
   - Data corruption during write/read
   - Incomplete file operations

### Error Recovery

```cpp
bool recoverFromCorruptedSave(const std::string& saveFileName) {
    SaveGameManager& saveManager = SaveGameManager::Instance();
    
    // Try to validate the save file
    if (!saveManager.isValidSaveFile(saveFileName)) {
        SAVEGAME_WARN("Save file is corrupted: " + saveFileName);
        
        // Check for backup
        std::string backupName = saveFileName + ".backup";
        if (saveManager.saveExists(backupName)) {
            SAVEGAME_INFO("Attempting to restore from backup");
            
            Player tempPlayer;
            if (saveManager.load(backupName, tempPlayer)) {
                // Restore the corrupted save from backup
                return saveManager.save(saveFileName, tempPlayer);
            }
        }
        
        return false;
    }
    
    return true; // Save file is valid
}
```

## Performance

### Optimization Features

1. **Fast Binary I/O**: Uses optimized BinarySerializer instead of text-based formats
2. **Metadata Extraction**: Can read save info without loading full game state
3. **Efficient Directory Operations**: Optimized file listing with extension filtering
4. **Memory Management**: Smart pointers prevent memory leaks and improve cache performance

### Performance Metrics

| Operation | Time (typical) | Memory |
|-----------|---------------|---------|
| Save game | ~2-5ms | ~1KB temp |
| Load game | ~1-3ms | ~1KB temp |
| Get save info | ~0.5ms | Minimal |
| List saves | ~5-10ms | ~4KB temp |
| Validate save | ~0.3ms | Minimal |

*Measured on modern SSD with typical save data*

### Benchmarking

```cpp
void benchmarkSaveLoad() {
    SaveGameManager& saveManager = SaveGameManager::Instance();
    Player testPlayer; // Initialize with test data
    
    auto start = std::chrono::high_resolution_clock::now();
    
    // Benchmark save
    for (int i = 0; i < 1000; ++i) {
        saveManager.save("benchmark_save.dat", testPlayer);
    }
    
    auto mid = std::chrono::high_resolution_clock::now();
    
    // Benchmark load  
    for (int i = 0; i < 1000; ++i) {
        saveManager.load("benchmark_save.dat", testPlayer);
    }
    
    auto end = std::chrono::high_resolution_clock::now();
    
    auto saveTime = std::chrono::duration_cast<std::chrono::microseconds>(mid - start);
    auto loadTime = std::chrono::duration_cast<std::chrono::microseconds>(end - mid);
    
    SAVEGAME_INFO("Save benchmark: " + std::to_string(saveTime.count() / 1000) + " μs/op");
    SAVEGAME_INFO("Load benchmark: " + std::to_string(loadTime.count() / 1000) + " μs/op");
}
```

## Integration Guide

### Engine Integration

The SaveGameManager is fully integrated into the VoidLight-Framework's lifecycle:

```cpp
// In GameEngine.cpp - cleanup sequence
void GameEngine::clean() {
    // ... other manager cleanup ...
    
    SaveGameManager& saveMgr = SaveGameManager::Instance();
    GAMEENGINE_INFO("Cleaning up Save Game Manager...");
    saveMgr.clean();
    
    // ... continued cleanup ...
}
```

### Player Class Requirements

For SaveGameManager to work with your Player class, ensure it has these methods:

```cpp
class Player {
public:
    // Required getters for save operations
    Vector2D getPosition() const;
    std::string getTextureID() const;
    std::string getCurrentStateName() const;
    
    // Required setters for load operations  
    void setPosition(const Vector2D& position);
    void setVelocity(const Vector2D& velocity);
    void changeState(const std::string& stateName);
};
```

### Custom Data Integration

To save additional player data, extend the save/load methods:

```cpp
// Extended save method (modify SaveGameManager.cpp)
bool SaveGameManager::save(const std::string& saveFileName, const Player& player) {
    // ... existing code ...
    
    // Add custom data
    if (!writer->write(player.getHealth())) {
        SAVEGAME_ERROR("Failed to write player health");
        return false;
    }
    
    if (!writer->write(player.getLevel())) {
        SAVEGAME_ERROR("Failed to write player level");
        return false;
    }
    
    // ... rest of method ...
}
```

### State Manager Integration

```cpp
class GameplayState {
private:
    SaveGameManager& m_saveManager = SaveGameManager::Instance();
    
public:
    void handleSaveInput() {
        InputManager& input = InputManager::Instance();
        
        if (input.wasKeyPressed(SDL_SCANCODE_F5)) {
            // Quick save
            m_saveManager.save("quicksave.dat", player);
            showNotification("Game saved");
        }
        
        if (input.wasKeyPressed(SDL_SCANCODE_F9)) {
            // Quick load
            if (m_saveManager.saveExists("quicksave.dat")) {
                m_saveManager.load("quicksave.dat", player);
                showNotification("Game loaded");
            }
        }
    }
};
```

## Testing

### Unit Tests

The SaveGameManager unit tests live in `tests/SaveManagerTests.cpp` and run as `save_manager_tests`:

```bash
./bin/debug/save_manager_tests
./bin/debug/save_manager_tests --list_content
./bin/debug/save_manager_tests --run_test="TestVersion7*"
```

### Test Coverage

Tests cover:
- ✅ Basic save/load operations
- ✅ Slot-based functionality
- ✅ File validation and corruption detection
- ✅ Directory management
- ✅ Error handling scenarios
- ✅ Metadata extraction
- ✅ Cross-platform compatibility

### Manual Testing

```cpp
void manualSaveTest() {
    SaveGameManager& saveManager = SaveGameManager::Instance();
    
    // Test 1: Basic save/load
    Player originalPlayer;
    originalPlayer.setPosition(Vector2D(100.0f, 200.0f));
    
    assert(saveManager.save("test_save.dat", originalPlayer));
    
    Player loadedPlayer;
    assert(saveManager.load("test_save.dat", loadedPlayer));
    assert(loadedPlayer.getPosition().getX() == 100.0f);
    assert(loadedPlayer.getPosition().getY() == 200.0f);
    
    // Test 2: Slot operations
    assert(saveManager.saveToSlot(1, originalPlayer));
    assert(saveManager.slotExists(1));
    assert(saveManager.loadFromSlot(1, loadedPlayer));
    
    // Test 3: File management
    assert(saveManager.saveExists("test_save.dat"));
    assert(saveManager.deleteSave("test_save.dat"));
    assert(!saveManager.saveExists("test_save.dat"));
    
    SAVEGAME_INFO("All manual tests passed!");
}
```

## Best Practices

### 1. Error Handling

Always check return values and handle errors gracefully:

```cpp
// Good: Proper error handling
if (!saveManager.save("important_save.dat", player)) {
    SAVEGAME_ERROR("Critical save failed!");
    showError("Failed to save game. Please check disk space.");
    return false;
}

// Bad: Ignoring errors
saveManager.save("save.dat", player); // No error checking
```

### 2. Save File Organization

Use descriptive names and consistent patterns:

```cpp
// Good: Descriptive and organized
saveManager.save("level1_checkpoint.dat", player);
saveManager.save("boss_fight_backup.dat", player);
saveManager.saveToSlot(1, player); // For user save slots

// Bad: Generic names
saveManager.save("save1.dat", player);
saveManager.save("temp.dat", player);
```

### 3. Backup Strategy

Implement backup saves for critical moments:

```cpp
class AutoSaveSystem {
private:
    SaveGameManager& m_saveManager = SaveGameManager::Instance();
    std::chrono::steady_clock::time_point m_lastAutoSave;
    
public:
    void update() {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::minutes>(
            now - m_lastAutoSave);
        
        // Auto-save every 5 minutes
        if (elapsed.count() >= 5) {
            // Create backup of previous auto-save
            if (m_saveManager.saveExists("autosave.dat")) {
                Player tempPlayer;
                m_saveManager.load("autosave.dat", tempPlayer);
                m_saveManager.save("autosave_backup.dat", tempPlayer);
            }
            
            // Create new auto-save
            m_saveManager.save("autosave.dat", currentPlayer);
            m_lastAutoSave = now;
        }
    }
};
```

### 4. User Interface Integration

Provide clear feedback and options:

```cpp
class SaveLoadUI {
public:
    void showSaveSlots() {
        auto allSaves = saveManager.getAllSaveInfo();
        
        for (int slot = 1; slot <= 10; ++slot) {
            if (saveManager.slotExists(slot)) {
                SaveGameData info = saveManager.getSaveInfo(
                    "save_slot_" + std::to_string(slot) + ".dat");
                
                // Show slot with preview information
                displaySlot(slot, info.timestamp, info.currentLevel, 
                           info.playerXPos, info.playerYPos);
            } else {
                displayEmptySlot(slot);
            }
        }
    }
    
    void confirmOverwrite(int slot) {
        if (saveManager.slotExists(slot)) {
            showDialog("Overwrite existing save in slot " + 
                      std::to_string(slot) + "?",
                      [=]() { saveManager.saveToSlot(slot, player); });
        } else {
            saveManager.saveToSlot(slot, player);
        }
    }
};
```

### 5. Performance Optimization

Cache save information for UI responsiveness:

```cpp
class SaveSystemCache {
private:
    std::vector<SaveGameData> m_cachedSaves;
    std::chrono::steady_clock::time_point m_lastCacheUpdate;
    
public:
    const std::vector<SaveGameData>& getSaveList() {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
            now - m_lastCacheUpdate);
        
        // Refresh cache every 10 seconds
        if (elapsed.count() >= 10) {
            m_cachedSaves = saveManager.getAllSaveInfo();
            m_lastCacheUpdate = now;
        }
        
        return m_cachedSaves;
    }
    
    void invalidateCache() {
        m_lastCacheUpdate = std::chrono::steady_clock::time_point{};
    }
};
```

### 6. Cross-Platform Considerations

Handle path separators and permissions correctly:

```cpp
// The SaveGameManager handles cross-platform paths automatically
// Just use forward slashes in save names - they'll be converted appropriately

// Good: Platform-independent
saveManager.setSaveDirectory("MyGame/saves");

// Bad: Platform-specific paths
#ifdef _WIN32
    saveManager.setSaveDirectory("C:\\MyGame\\saves");
#else
    saveManager.setSaveDirectory("/home/user/MyGame/saves");
#endif
```

The SaveGameManager automatically handles:
- Path separator conversion (/ vs \\)
- File permissions on Unix systems
- Unicode filenames on Windows
- Case-sensitive filesystems

## Conclusion

The SaveGameManager provides a robust, high-performance save system for the VoidLight-Framework. With its binary format, comprehensive error handling, and seamless BinarySerializer integration, it offers both safety and speed for game save operations.

Key benefits:
- **Fast**: 10x performance improvement over text-based saves
- **Safe**: Comprehensive error handling and validation
- **Flexible**: Supports both slot-based and custom file naming
- **Cross-platform**: Works on Windows, macOS, and Linux
- **Integrated**: Seamlessly works with the engine's other systems

For implementation examples, see the test files in `tests/SaveManagerTests.cpp` and the integration examples in the engine's game states.

---

*For related documentation, see:*
- [Binary Serialization](../utils/SERIALIZATION.md) - BinarySerializer system details
- [README.md](../README.md#savegamemanager) - Quick overview and features
- [tests/SaveManagerTests.cpp](../tests/SaveManagerTests.cpp) - Working examples and test cases
