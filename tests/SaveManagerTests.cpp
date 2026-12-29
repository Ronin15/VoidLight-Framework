/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
*/

#define BOOST_TEST_MODULE SaveManagerTests
#include <boost/test/unit_test.hpp>
#include "utils/BinarySerializer.hpp"
#include "mocks/MockPlayer.hpp"
#include "entities/Player.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/SaveGameManager.hpp"
#include "world/HarvestType.hpp"
#include "world/WorldData.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <thread>
#include <vector>

// Global fixture for test setup and cleanup
struct TestFixture {
    TestFixture() {
        if (!EntityDataManager::Instance().init()) {
            throw std::runtime_error("EntityDataManager::init() failed");
        }
        // Ensure the relative output directory exists before any test writes to
        // it. Without this the suite is order/cwd-dependent: saveToFile() fails
        // when tests/test_data/ is absent (fresh build tree, ctest working dir,
        // or after cleanup), making tests flaky. std::filesystem is portable
        // (forward slashes resolve correctly on Windows too).
        std::error_code ec;
        std::filesystem::create_directories("tests/test_data", ec);
        if (ec) {
            throw std::runtime_error("Failed to create tests/test_data directory: " + ec.message());
        }
    }

    ~TestFixture() {
        // Clean up any leftover test files
        try {
            std::filesystem::remove("tests/test_data/test_mockplayer.dat");
            std::filesystem::remove("tests/test_data/test_slot_1.dat");
            std::filesystem::remove("tests/test_data/valid_test.dat");
            std::filesystem::remove("tests/test_data/integration_test.dat");
            std::filesystem::remove("tests/test_data/test_vector.dat");
            std::filesystem::remove("tests/test_data/test_writer.dat");
            std::filesystem::remove("tests/test_data/test_primitives.dat");
            std::filesystem::remove("tests/test_data/test_vector_int.dat");
            std::filesystem::remove("tests/test_data/test_vector_float.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_discovery.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_empty.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_v1.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_v3.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_v4.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_huge.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice16_standing.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice16_twoarg.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice16_v2.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice16_trunc.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice16_badcount.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_actors.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_twoarg.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_v3.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_trunc.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_count.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice20_id0.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice8_v5.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice25_dead.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice25_v4.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice25_baddead.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_world.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_v5.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_trunc.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_badblock.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice27_twoarg.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_inventory.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_twoarg.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_v6.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_trunc.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_badblock.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice28_dupid.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_session.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_twoarg.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_v7.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_trunc.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_badblock.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice29_badweather.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice34_v9.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice34_v8.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice34_cooldown.dat");
            std::filesystem::remove("tests/test_data/game_saves/slice34_herd.dat");
        } catch (...) {}

        EntityDataManager::Instance().clean();
    }
};

BOOST_GLOBAL_FIXTURE(TestFixture);

BOOST_AUTO_TEST_CASE(TestSaveAndLoad) {
    // Test BinarySerializer directly with MockPlayer (which implements ISerializable)
    MockPlayer player;
    player.setTestPosition(123.0f, 456.0f);
    player.setTestTextureID("test_texture");
    player.setTestState("running");

    // Save using BinarySerializer convenience function
    bool saveResult = BinarySerial::saveToFile("tests/test_data/test_mockplayer.dat", player);
    BOOST_CHECK(saveResult);

    // Create a new player with different state
    MockPlayer loadedPlayer;
    loadedPlayer.setTestPosition(0.0f, 0.0f);
    loadedPlayer.setTestTextureID("different_texture");
    loadedPlayer.setTestState("idle");

    // Load using BinarySerializer convenience function
    bool loadResult = BinarySerial::loadFromFile("tests/test_data/test_mockplayer.dat", loadedPlayer);
    BOOST_CHECK(loadResult);

    // Check that the state was loaded correctly
    BOOST_CHECK_CLOSE(loadedPlayer.getPosition().getX(), 123.0f, 0.001f);
    BOOST_CHECK_CLOSE(loadedPlayer.getPosition().getY(), 456.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedPlayer.getCurrentStateName(), "running");
    BOOST_CHECK_EQUAL(loadedPlayer.getTextureID(), "test_texture");

    // Clean up
    std::filesystem::remove("tests/test_data/test_mockplayer.dat");
}

BOOST_AUTO_TEST_CASE(TestSlotOperations) {
    // Test BinarySerializer with multiple files (simulating slot behavior)
    MockPlayer player;
    player.setTestPosition(123.0f, 456.0f);

    // Save to "slot 1" (just a different filename)
    bool saveResult = BinarySerial::saveToFile("tests/test_data/test_slot_1.dat", player);
    BOOST_CHECK(saveResult);

    // Check if the file exists
    BOOST_CHECK(std::filesystem::exists("tests/test_data/test_slot_1.dat"));

    // Load from "slot 1"
    MockPlayer loadedPlayer;
    bool loadResult = BinarySerial::loadFromFile("tests/test_data/test_slot_1.dat", loadedPlayer);
    BOOST_CHECK(loadResult);

    // Check slot data was loaded correctly
    BOOST_CHECK_CLOSE(loadedPlayer.getPosition().getX(), 123.0f, 0.001f);

    // Delete the file
    bool deleteResult = std::filesystem::remove("tests/test_data/test_slot_1.dat");
    BOOST_CHECK(deleteResult);

    // Check that the file no longer exists
    BOOST_CHECK(!std::filesystem::exists("tests/test_data/test_slot_1.dat"));
}

BOOST_AUTO_TEST_CASE(TestErrorHandling) {
    // Create a test player
    MockPlayer player;

    // Try to load a non-existent file
    bool loadResult = BinarySerial::loadFromFile("non_existent.dat", player);
    BOOST_CHECK(!loadResult);

    // Test invalid file access (try to save to invalid path)
    bool saveResult = BinarySerial::saveToFile("/invalid/path/test.dat", player);
    BOOST_CHECK(!saveResult); // Should fail for invalid path

    // Test valid save and file existence validation
    saveResult = BinarySerial::saveToFile("tests/test_data/valid_test.dat", player);
    BOOST_CHECK(saveResult);

    // Test file existence
    BOOST_CHECK(std::filesystem::exists("tests/test_data/valid_test.dat"));
    BOOST_CHECK(!std::filesystem::exists("non_existent.dat"));

    // Clean up
    std::filesystem::remove("tests/test_data/valid_test.dat");

    std::cout << "TestErrorHandling completed successfully" << std::endl;
}

BOOST_AUTO_TEST_CASE(TestNewSerializationSystem) {
    // Test the new serialization system directly
    std::cout << "Testing new fast serialization system..." << std::endl;

    // Test Vector2D serialization
    Vector2D originalPos(123.456f, 789.012f);
    Vector2D loadedPos;

    // Test convenience functions
    bool saveSuccess = BinarySerial::saveToFile("tests/test_data/test_vector.dat", originalPos);
    BOOST_CHECK(saveSuccess);

    bool loadSuccess = BinarySerial::loadFromFile("tests/test_data/test_vector.dat", loadedPos);
    BOOST_CHECK(loadSuccess);

    BOOST_CHECK_CLOSE(loadedPos.getX(), originalPos.getX(), 0.001f);
    BOOST_CHECK_CLOSE(loadedPos.getY(), originalPos.getY(), 0.001f);

    // Test Writer/Reader-based serialization
    {
        auto writer = BinarySerial::Writer::createFileWriter("tests/test_data/test_writer.dat");
        BOOST_CHECK(writer != nullptr);
        if (writer) {
            bool result = writer->writeSerializable(originalPos);
            BOOST_CHECK(result);
            BOOST_CHECK(writer->good());
        }
    }

    {
        Vector2D writerLoadedPos;
        auto reader = BinarySerial::Reader::createFileReader("tests/test_data/test_writer.dat");
        BOOST_CHECK(reader != nullptr);
        if (reader) {
            bool result = reader->readSerializable(writerLoadedPos);
            BOOST_CHECK(result);
            BOOST_CHECK(reader->good());
            BOOST_CHECK_CLOSE(writerLoadedPos.getX(), originalPos.getX(), 0.001f);
            BOOST_CHECK_CLOSE(writerLoadedPos.getY(), originalPos.getY(), 0.001f);
        }
    }

    std::cout << "New serialization system tests completed successfully" << std::endl;
}

BOOST_AUTO_TEST_CASE(TestBinaryWriterReader) {
    std::cout << "Testing binary writer/reader..." << std::endl;

    // Test basic data types with Writer/Reader
    {
        auto writer = BinarySerial::Writer::createFileWriter("tests/test_data/test_primitives.dat");
        BOOST_CHECK(writer != nullptr);
        if (writer) {
            BOOST_CHECK(writer->write(42));
            BOOST_CHECK(writer->write(3.14f));
            BOOST_CHECK(writer->write(true));
            BOOST_CHECK(writer->writeString("test string"));
            BOOST_CHECK(writer->good());
        }
    }

    // Load the primitives
    {
        auto reader = BinarySerial::Reader::createFileReader("tests/test_data/test_primitives.dat");
        BOOST_CHECK(reader != nullptr);
        if (reader) {
            int intVal;
            float floatVal;
            bool boolVal;
            std::string stringVal;

            BOOST_CHECK(reader->read(intVal));
            BOOST_CHECK(reader->read(floatVal));
            BOOST_CHECK(reader->read(boolVal));
            BOOST_CHECK(reader->readString(stringVal));
            BOOST_CHECK(reader->good());

            BOOST_CHECK_EQUAL(intVal, 42);
            BOOST_CHECK_CLOSE(floatVal, 3.14f, 0.001f);
            BOOST_CHECK_EQUAL(boolVal, true);
            BOOST_CHECK_EQUAL(stringVal, "test string");
        }
    }

    std::cout << "Binary writer/reader tests completed successfully" << std::endl;
}

BOOST_AUTO_TEST_CASE(TestBorrowedStreamWriterReader) {
    std::cout << "Testing borrowed stream writer/reader..." << std::endl;

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    {
        BinarySerial::Writer writer(stream);
        BOOST_CHECK(writer.write(99));
        BOOST_CHECK(writer.writeString("borrowed stream"));
        BOOST_CHECK(writer.good());
    }

    stream.seekg(0);

    {
        BinarySerial::Reader reader(stream);
        int intVal = 0;
        std::string stringVal;

        BOOST_CHECK(reader.read(intVal));
        BOOST_CHECK(reader.readString(stringVal));
        BOOST_CHECK(reader.good());
        BOOST_CHECK_EQUAL(intVal, 99);
        BOOST_CHECK_EQUAL(stringVal, "borrowed stream");
    }

    std::cout << "Borrowed stream writer/reader tests completed successfully"
              << std::endl;
}

BOOST_AUTO_TEST_CASE(TestVectorSerialization) {
    std::cout << "Testing vector serialization..." << std::endl;

    // Test vector<int> serialization
    {
        std::vector<int> originalScores = {100, 250, 300, 175, 400};

        // Write the vector and ensure the writer is destroyed to flush the stream
        {
            auto writer = BinarySerial::Writer::createFileWriter("tests/test_data/test_vector_int.dat");
            BOOST_CHECK(writer != nullptr);
            if (writer) {
                BOOST_CHECK(writer->writeVector(originalScores));
                BOOST_CHECK(writer->good());
            }
        } // Writer is destroyed here, ensuring stream is closed and flushed

        // Now read the vector
        std::vector<int> loadedScores;
        auto reader = BinarySerial::Reader::createFileReader("tests/test_data/test_vector_int.dat");
        BOOST_CHECK(reader != nullptr);
        if (reader) {
            BOOST_CHECK(reader->readVector(loadedScores));
            BOOST_CHECK(reader->good());
            BOOST_CHECK_EQUAL(loadedScores.size(), originalScores.size());
            for (size_t i = 0; i < originalScores.size(); ++i) {
                BOOST_CHECK_EQUAL(loadedScores[i], originalScores[i]);
            }
        }
    }

    // Test vector<float> serialization
    {
        std::vector<float> originalValues = {1.1f, 2.2f, 3.3f, 4.4f};
        auto writer = BinarySerial::Writer::createFileWriter("tests/test_data/test_vector_float.dat");
        BOOST_CHECK(writer != nullptr);
        if (writer) {
            BOOST_CHECK(writer->writeVector(originalValues));
            writer->flush();
        }

        std::vector<float> loadedValues;
        auto reader = BinarySerial::Reader::createFileReader("tests/test_data/test_vector_float.dat");
        BOOST_CHECK(reader != nullptr);
        if (reader) {
            BOOST_CHECK(reader->readVector(loadedValues));
            BOOST_CHECK_EQUAL(loadedValues.size(), originalValues.size());
            for (size_t i = 0; i < originalValues.size(); ++i) {
                BOOST_CHECK_CLOSE(loadedValues[i], originalValues[i], 0.001f);
            }
        }
    }

    std::cout << "Vector serialization tests completed successfully" << std::endl;
}

BOOST_AUTO_TEST_CASE(TestPerformanceComparison) {
    std::cout << "Testing serialization performance..." << std::endl;

    // Create test data
    Vector2D testPos(123.456f, 789.012f);
    std::string testString = "Performance test string with some content";
    std::vector<int> testVector(1000, 42); // 1000 integers

    // Time the new serialization system
    auto start = std::chrono::high_resolution_clock::now();

    for (int i = 0; i < 100; ++i) { // 100 iterations
        std::string filename = "tests/test_data/perf_test_" + std::to_string(i) + ".dat";

        {
            // Scope the writer to ensure proper cleanup
            auto writer = BinarySerial::Writer::createFileWriter(filename);
            if (writer) {
                writer->writeSerializable(testPos);
                writer->writeString(testString);
                writer->writeVector(testVector);
                writer->flush(); // Ensure data is written
            }
        } // Writer destructor called here, releasing file handle

        // Small delay on Windows to allow file handle cleanup
#ifdef _WIN32
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif

        // Clean up with error checking
        try {
            if (std::filesystem::exists(filename)) {
                std::filesystem::remove(filename);
            }
        } catch (const std::exception& e) {
            // On Windows, file may still be locked briefly - this is expected
#ifndef _WIN32
            std::cout << "Warning: Failed to remove file " << filename << ": " << e.what() << std::endl;
#endif
        }
    }

    auto end = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);

    std::cout << "New serialization system: 100 operations took "
              << duration.count() << " microseconds" << std::endl;

    // Basic performance check - should complete in reasonable time
    // Windows file system operations are slower due to file locking
#ifdef _WIN32
    BOOST_CHECK(duration.count() < 2000000); // Less than 2 seconds for 100 operations on Windows
#else
    BOOST_CHECK(duration.count() < 100000); // Less than 100ms for 100 operations on Unix
#endif

    std::cout << "Performance test completed successfully" << std::endl;
}

BOOST_AUTO_TEST_CASE(TestBinarySerializerIntegration) {
    // Test that BinarySerializer works properly with complex objects
    MockPlayer player;
    player.setTestPosition(999.0f, 888.0f);
    player.setTestTextureID("integration_test");
    player.setTestState("serializer_test");

    // Test save with BinarySerializer
    bool saveResult = BinarySerial::saveToFile("tests/test_data/integration_test.dat", player);
    BOOST_CHECK(saveResult);

    // Test load with BinarySerializer
    MockPlayer loadedPlayer;
    bool loadResult = BinarySerial::loadFromFile("tests/test_data/integration_test.dat", loadedPlayer);
    BOOST_CHECK(loadResult);

    // Verify data integrity through BinarySerializer
    BOOST_CHECK_CLOSE(loadedPlayer.getPosition().getX(), 999.0f, 0.001f);
    BOOST_CHECK_CLOSE(loadedPlayer.getPosition().getY(), 888.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedPlayer.getTextureID(), "integration_test");
    BOOST_CHECK_EQUAL(loadedPlayer.getCurrentStateName(), "serializer_test");

    // Test file existence functionality
    BOOST_CHECK(std::filesystem::exists("tests/test_data/integration_test.dat"));

    // Clean up
    std::filesystem::remove("tests/test_data/integration_test.dat");
    BOOST_CHECK(!std::filesystem::exists("tests/test_data/integration_test.dat"));

    std::cout << "BinarySerializer integration test completed successfully" << std::endl;
}

void prepareSlice8SaveManager() {
    auto& saves = SaveGameManager::Instance();
    saves.setSaveDirectory("tests/test_data");
    BOOST_REQUIRE(saves.init());
}

void writeLegacySave(const std::string& fileName, uint32_t version, const Player& player,
    bool oversizedTail) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    if (oversizedTail) {
        BOOST_REQUIRE(writer.writeString("generated_9"));
        const uint16_t chunks = 1;
        const uint32_t byteCount = 65537;
        BOOST_REQUIRE(writer.write(chunks));
        BOOST_REQUIRE(writer.write(chunks));
        BOOST_REQUIRE(writer.write(byteCount));
    }
    const std::streampos dataEnd = file.tellp();
    const uint32_t dataSize = static_cast<uint32_t>(dataEnd - dataStart);
    file.seekp(0);
    SaveGameHeader header{};
    const char signature[9] = {'F', 'O', 'R', 'G', 'E', 'S', 'A', 'V', 'E'};
    std::memcpy(header.signature, signature, 9);
    header.version = version;
    header.timestamp = std::time(nullptr);
    header.dataSize = dataSize;
    file.write(reinterpret_cast<const char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
}

void writeDiscoveryTail(std::ofstream& file, BinarySerial::Writer& writer,
    const DiscoverySaveBlob& discovery) {
    BOOST_REQUIRE(writer.writeString(discovery.worldId));
    BOOST_REQUIRE(writer.write(discovery.chunksX));
    BOOST_REQUIRE(writer.write(discovery.chunksY));
    const uint32_t byteCount = static_cast<uint32_t>(discovery.bytes.size());
    BOOST_REQUIRE(writer.write(byteCount));
    if (byteCount > 0) {
        file.write(reinterpret_cast<const char*>(discovery.bytes.data()),
            static_cast<std::streamsize>(byteCount));
        BOOST_REQUIRE(file.good());
    }
}

void stampSaveHeader(std::ofstream& file, uint32_t version, std::streampos dataStart) {
    const std::streampos dataEnd = file.tellp();
    const uint32_t dataSize = static_cast<uint32_t>(dataEnd - dataStart);
    file.seekp(0);
    SaveGameHeader header{};
    const char signature[9] = {'F', 'O', 'R', 'G', 'E', 'S', 'A', 'V', 'E'};
    std::memcpy(header.signature, signature, 9);
    header.version = version;
    header.timestamp = std::time(nullptr);
    header.dataSize = dataSize;
    file.write(reinterpret_cast<const char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
}

void writeVersion2DiscoverySave(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    stampSaveHeader(file, 2, dataStart);
}

void writeVersion3StandingSave(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const std::string& standingWorldId,
    uint8_t scoreCount, const std::vector<int8_t>& scores) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    BOOST_REQUIRE(writer.writeString(standingWorldId));
    BOOST_REQUIRE(writer.write(scoreCount));
    for (int8_t score : scores) {
        BOOST_REQUIRE(writer.write(score));
    }
    stampSaveHeader(file, 3, dataStart);
}

void writeStandingTail(BinarySerial::Writer& writer, const PlayerStandingSaveBlob& standing) {
    BOOST_REQUIRE(writer.writeString(standing.worldId));
    const uint8_t scoreCount = static_cast<uint8_t>(standing.scores.size());
    BOOST_REQUIRE(writer.write(scoreCount));
    for (int8_t score : standing.scores) {
        BOOST_REQUIRE(writer.write(score));
    }
}

void writeVersion4ActorPrefix(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const std::string& actorWorldId, uint32_t recordCount) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    writeStandingTail(writer, standing);
    BOOST_REQUIRE(writer.writeString(actorWorldId));
    BOOST_REQUIRE(writer.write(recordCount));
    stampSaveHeader(file, 4, dataStart);
}

void writeVersion4ShortActorRecord(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    writeStandingTail(writer, standing);
    BOOST_REQUIRE(writer.writeString(std::string("generated_99")));
    const uint32_t recordCount = 1;
    BOOST_REQUIRE(writer.write(recordCount));
    const uint32_t id = 7;
    const uint8_t nameLength = 0;
    const uint8_t category = static_cast<uint8_t>(CreatureCategory::Animal);
    const uint8_t typeId = 0;
    const uint8_t subtypeId = 0;
    const uint8_t faction = 15;
    const float posX = 40.0f;
    const float posY = 72.0f;
    const int8_t relationScore = -50;
    const uint8_t hasNeed = 1;
    BOOST_REQUIRE(writer.write(id));
    BOOST_REQUIRE(writer.write(nameLength));
    BOOST_REQUIRE(writer.write(category));
    BOOST_REQUIRE(writer.write(typeId));
    BOOST_REQUIRE(writer.write(subtypeId));
    BOOST_REQUIRE(writer.write(faction));
    BOOST_REQUIRE(writer.write(posX));
    BOOST_REQUIRE(writer.write(posY));
    BOOST_REQUIRE(writer.write(relationScore));
    BOOST_REQUIRE(writer.write(hasNeed));
    stampSaveHeader(file, 4, dataStart);
}

void writeVersion4ActorIdZero(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    writeStandingTail(writer, standing);
    BOOST_REQUIRE(writer.writeString(std::string("generated_99")));
    const uint32_t recordCount = 1;
    BOOST_REQUIRE(writer.write(recordCount));
    const uint32_t id = 0;
    const uint8_t nameLength = 0;
    BOOST_REQUIRE(writer.write(id));
    BOOST_REQUIRE(writer.write(nameLength));
    stampSaveHeader(file, 4, dataStart);
}

BOOST_AUTO_TEST_CASE(TestSaveLoadRestoresDiscoveryForMatchingWorld) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob blob;
    blob.worldId = world.worldId;
    blob.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    blob.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    blob.bytes = world.discovery;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice8_discovery.dat", player, blob));

    world.clearDiscovery();
    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedBlob;
    BOOST_REQUIRE(saves.load("slice8_discovery.dat", loaded, loadedBlob));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 40.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 72.0f, 0.001f);
    BOOST_REQUIRE(world.restoreDiscovery(loadedBlob.worldId, loadedBlob.chunksX,
        loadedBlob.chunksY, loadedBlob.bytes));
    BOOST_CHECK(world.discovery == blob.bytes);

    VoidLight::WorldData other;
    other.worldId = "generated_100";
    other.allocateDiscovery(32, 32);
    BOOST_REQUIRE(other.markExploredNeighborhood(0, 0));
    BOOST_CHECK(!other.restoreDiscovery(loadedBlob.worldId, loadedBlob.chunksX,
        loadedBlob.chunksY, loadedBlob.bytes));
    for (uint8_t byte : other.discovery) {
        BOOST_CHECK_EQUAL(byte, 0);
    }

    Player emptyPlayer;
    emptyPlayer.setPosition(Vector2D(9.0f, 8.0f));
    BOOST_REQUIRE(saves.save("slice8_empty.dat", emptyPlayer));
    DiscoverySaveBlob emptyBlob;
    Player emptyLoaded;
    BOOST_REQUIRE(saves.load("slice8_empty.dat", emptyLoaded, emptyBlob));
    BOOST_CHECK_CLOSE(emptyLoaded.getPosition().getX(), 9.0f, 0.001f);
    BOOST_CHECK(emptyBlob.worldId.empty());
    BOOST_CHECK(emptyBlob.bytes.empty());
    BOOST_CHECK_EQUAL(emptyBlob.chunksX, 0);
    BOOST_CHECK_EQUAL(emptyBlob.chunksY, 0);

    const auto kept = world.discovery;
    BOOST_CHECK(!world.restoreDiscovery(emptyBlob.worldId, emptyBlob.chunksX,
        emptyBlob.chunksY, emptyBlob.bytes));
    BOOST_CHECK(world.discovery == kept);

    writeLegacySave("slice8_huge.dat", 2, player, true);
    DiscoverySaveBlob huge;
    Player hugePlayer;
    BOOST_CHECK(!saves.load("slice8_huge.dat", hugePlayer, huge));
}

BOOST_AUTO_TEST_CASE(TestVersion1SaveLoadsPlayerWithoutDiscovery) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeLegacySave("slice8_v1.dat", 1, source, false);

    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob blob;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    BOOST_REQUIRE(saves.load("slice8_v1.dat", loaded, blob, standing, actors));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 15.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 25.0f, 0.001f);
    BOOST_CHECK(blob.worldId.empty());
    BOOST_CHECK(blob.bytes.empty());
    BOOST_CHECK_EQUAL(blob.chunksX, 0);
    BOOST_CHECK_EQUAL(blob.chunksY, 0);
    BOOST_CHECK(standing.worldId.empty());
    for (int8_t score : standing.scores) {
        BOOST_CHECK_EQUAL(score, 0);
    }
    BOOST_CHECK(actors.worldId.empty());
    BOOST_CHECK(actors.records.empty());

    Player twoArg;
    twoArg.setPosition(Vector2D(1.0f, 1.0f));
    BOOST_REQUIRE(saves.load("slice8_v1.dat", twoArg));
    BOOST_CHECK_CLOSE(twoArg.getPosition().getX(), 15.0f, 0.001f);
    BOOST_CHECK_CLOSE(twoArg.getPosition().getY(), 25.0f, 0.001f);

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(0, 0));
    const auto kept = world.discovery;
    BOOST_CHECK(!world.restoreDiscovery(blob.worldId, blob.chunksX, blob.chunksY, blob.bytes));
    BOOST_CHECK(world.discovery == kept);

    writeLegacySave("slice8_v5.dat", 5, source, false);
    Player rejected;
    rejected.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob rejectedBlob;
    PlayerStandingSaveBlob rejectedStanding;
    TrackedActorSaveBlob rejectedActors;
    BOOST_CHECK(!saves.load("slice8_v5.dat", rejected, rejectedBlob, rejectedStanding,
        rejectedActors));
    BOOST_CHECK_CLOSE(rejected.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(rejected.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion3SaveLoadRoundTripsStandingBlob) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    standing.scores[0] = 15;
    standing.scores[1] = -50;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice16_standing.dat", player, discovery, standing));

    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    BOOST_REQUIRE(saves.load("slice16_standing.dat", loaded, loadedDiscovery, loadedStanding));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 40.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 72.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedDiscovery.worldId, "generated_99");
    BOOST_CHECK(loadedDiscovery.bytes == discovery.bytes);
    BOOST_CHECK_EQUAL(loadedStanding.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedStanding.scores[1], -50);
    BOOST_CHECK_EQUAL(loadedStanding.scores[0], 15);
    BOOST_CHECK_EQUAL(loadedStanding.scores[2], 0);

    Player twoArgPlayer;
    twoArgPlayer.setPosition(Vector2D(9.0f, 8.0f));
    BOOST_REQUIRE(saves.save("slice16_twoarg.dat", twoArgPlayer));
    Player twoArgLoaded;
    twoArgLoaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob twoArgDiscovery;
    PlayerStandingSaveBlob twoArgStanding;
    BOOST_REQUIRE(saves.load("slice16_twoarg.dat", twoArgLoaded, twoArgDiscovery, twoArgStanding));
    BOOST_CHECK_CLOSE(twoArgLoaded.getPosition().getX(), 9.0f, 0.001f);
    BOOST_CHECK_CLOSE(twoArgLoaded.getPosition().getY(), 8.0f, 0.001f);
    BOOST_CHECK(twoArgDiscovery.worldId.empty());
    BOOST_CHECK(twoArgStanding.worldId.empty());
    for (int8_t score : twoArgStanding.scores) {
        BOOST_CHECK_EQUAL(score, 0);
    }
}

BOOST_AUTO_TEST_CASE(TestVersion2SaveLoadsPlayerAndDiscoveryWithoutStanding) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion2DiscoverySave("slice16_v2.dat", source, discovery);

    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    BOOST_REQUIRE(saves.load("slice16_v2.dat", loaded, loadedDiscovery, loadedStanding));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 15.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 25.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedDiscovery.worldId, "generated_99");
    BOOST_CHECK(loadedDiscovery.bytes == discovery.bytes);
    BOOST_CHECK(loadedStanding.worldId.empty());
    for (int8_t score : loadedStanding.scores) {
        BOOST_CHECK_EQUAL(score, 0);
    }
}

BOOST_AUTO_TEST_CASE(TestVersion3TruncatedStandingFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion3StandingSave("slice16_trunc.dat", source, discovery, "generated_99",
        16, {1, 2, 3});

    Player truncated;
    truncated.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob truncatedDiscovery;
    PlayerStandingSaveBlob truncatedStanding;
    BOOST_CHECK(!saves.load("slice16_trunc.dat", truncated, truncatedDiscovery,
        truncatedStanding));
    BOOST_CHECK_CLOSE(truncated.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(truncated.getPosition().getY(), 5.0f, 0.001f);

    writeVersion3StandingSave("slice16_badcount.dat", source, discovery, "generated_99",
        8, {0, 0, 0, 0, 0, 0, 0, 0});
    Player badCount;
    badCount.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob badDiscovery;
    PlayerStandingSaveBlob badStanding;
    BOOST_CHECK(!saves.load("slice16_badcount.dat", badCount, badDiscovery, badStanding));
    BOOST_CHECK_CLOSE(badCount.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(badCount.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion4SaveLoadRoundTripsActorBlob) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    standing.scores[0] = 15;
    standing.scores[1] = -50;

    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    TrackedActorSaveRecord wolf{};
    wolf.id = 7;
    wolf.nameLength = 3;
    wolf.name[0] = 'R';
    wolf.name[1] = 'i';
    wolf.name[2] = 'p';
    wolf.category = static_cast<uint8_t>(CreatureCategory::Animal);
    wolf.typeId = 1;
    wolf.subtypeId = 2;
    wolf.faction = 15;
    wolf.posX = 40.0f;
    wolf.posY = 72.0f;
    wolf.relationScore = -50;
    wolf.hasNeed = 1;
    wolf.needPressure = 0.8f;
    TrackedActorSaveRecord villager{};
    villager.id = 3;
    villager.category = static_cast<uint8_t>(CreatureCategory::NPC);
    villager.relationScore = 15;
    villager.hasNeed = 1;
    villager.needPressure = 0.4f;
    actors.records.push_back(wolf);
    actors.records.push_back(villager);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice20_actors.dat", player, discovery, standing, actors));

    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_actors.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 40.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 72.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedDiscovery.worldId, "generated_99");
    BOOST_CHECK(loadedDiscovery.bytes == discovery.bytes);
    BOOST_CHECK_EQUAL(loadedStanding.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedStanding.scores[1], -50);
    BOOST_CHECK_EQUAL(loadedActors.worldId, "generated_99");
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 2u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].id, 7u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].nameLength, 3);
    BOOST_CHECK_EQUAL(loadedActors.records[0].name[0], 'R');
    BOOST_CHECK_EQUAL(loadedActors.records[0].name[1], 'i');
    BOOST_CHECK_EQUAL(loadedActors.records[0].name[2], 'p');
    BOOST_CHECK_EQUAL(loadedActors.records[0].relationScore, -50);
    BOOST_CHECK_CLOSE(loadedActors.records[0].needPressure, 0.8f, 0.001f);
    BOOST_CHECK_EQUAL(loadedActors.records[1].id, 3u);
    BOOST_CHECK_EQUAL(loadedActors.records[1].relationScore, 15);
    BOOST_CHECK_CLOSE(loadedActors.records[1].needPressure, 0.4f, 0.001f);

    Player twoArgPlayer;
    twoArgPlayer.setPosition(Vector2D(9.0f, 8.0f));
    BOOST_REQUIRE(saves.save("slice20_twoarg.dat", twoArgPlayer));
    Player twoArgLoaded;
    twoArgLoaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob twoArgDiscovery;
    PlayerStandingSaveBlob twoArgStanding;
    TrackedActorSaveBlob twoArgActors;
    BOOST_REQUIRE(saves.load("slice20_twoarg.dat", twoArgLoaded, twoArgDiscovery, twoArgStanding,
        twoArgActors));
    BOOST_CHECK_CLOSE(twoArgLoaded.getPosition().getX(), 9.0f, 0.001f);
    BOOST_CHECK_CLOSE(twoArgLoaded.getPosition().getY(), 8.0f, 0.001f);
    BOOST_CHECK(twoArgDiscovery.worldId.empty());
    BOOST_CHECK(twoArgStanding.worldId.empty());
    BOOST_CHECK(twoArgActors.worldId.empty());
    BOOST_CHECK(twoArgActors.records.empty());
}

BOOST_AUTO_TEST_CASE(TestVersion3SaveLoadsPlayerStandingWithoutActors) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    std::vector<int8_t> scores(16, 0);
    scores[1] = -50;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion3StandingSave("slice20_v3.dat", source, discovery, "generated_99", 16, scores);

    Player loaded;
    loaded.setPosition(Vector2D(0.0f, 0.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice20_v3.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 15.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 25.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedDiscovery.worldId, "generated_99");
    BOOST_CHECK(loadedDiscovery.bytes == discovery.bytes);
    BOOST_CHECK_EQUAL(loadedStanding.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedStanding.scores[1], -50);
    BOOST_CHECK(loadedActors.worldId.empty());
    BOOST_CHECK(loadedActors.records.empty());
}

BOOST_AUTO_TEST_CASE(TestVersion4TruncatedActorBlockFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));

    writeVersion4ShortActorRecord("slice20_trunc.dat", source, discovery, standing);
    Player truncated;
    truncated.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob truncatedDiscovery;
    PlayerStandingSaveBlob truncatedStanding;
    TrackedActorSaveBlob truncatedActors;
    BOOST_CHECK(!saves.load("slice20_trunc.dat", truncated, truncatedDiscovery,
        truncatedStanding, truncatedActors));
    BOOST_CHECK_CLOSE(truncated.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(truncated.getPosition().getY(), 5.0f, 0.001f);

    writeVersion4ActorPrefix("slice20_count.dat", source, discovery, standing,
        "generated_99", 257);
    Player badCount;
    badCount.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob badDiscovery;
    PlayerStandingSaveBlob badStanding;
    TrackedActorSaveBlob badActors;
    BOOST_CHECK(!saves.load("slice20_count.dat", badCount, badDiscovery, badStanding,
        badActors));
    BOOST_CHECK_CLOSE(badCount.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(badCount.getPosition().getY(), 5.0f, 0.001f);

    writeVersion4ActorIdZero("slice20_id0.dat", source, discovery, standing);
    Player badId;
    badId.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob badIdDiscovery;
    PlayerStandingSaveBlob badIdStanding;
    TrackedActorSaveBlob badIdActors;
    BOOST_CHECK(!saves.load("slice20_id0.dat", badId, badIdDiscovery, badIdStanding,
        badIdActors));
    BOOST_CHECK_CLOSE(badId.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(badId.getPosition().getY(), 5.0f, 0.001f);
}

void writeVersion4CompleteActorRecord(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    writeStandingTail(writer, standing);
    BOOST_REQUIRE(writer.writeString(std::string("generated_99")));
    const uint32_t recordCount = 1;
    BOOST_REQUIRE(writer.write(recordCount));
    const uint32_t id = 7;
    const uint8_t nameLength = 0;
    const uint8_t category = static_cast<uint8_t>(CreatureCategory::Animal);
    const uint8_t typeId = 1;
    const uint8_t subtypeId = 2;
    const uint8_t faction = 15;
    const float posX = 40.0f;
    const float posY = 72.0f;
    const int8_t relationScore = -50;
    const uint8_t hasNeed = 1;
    const float needPressure = 0.8f;
    BOOST_REQUIRE(writer.write(id));
    BOOST_REQUIRE(writer.write(nameLength));
    BOOST_REQUIRE(writer.write(category));
    BOOST_REQUIRE(writer.write(typeId));
    BOOST_REQUIRE(writer.write(subtypeId));
    BOOST_REQUIRE(writer.write(faction));
    BOOST_REQUIRE(writer.write(posX));
    BOOST_REQUIRE(writer.write(posY));
    BOOST_REQUIRE(writer.write(relationScore));
    BOOST_REQUIRE(writer.write(hasNeed));
    BOOST_REQUIRE(writer.write(needPressure));
    stampSaveHeader(file, 4, dataStart);
}

void writeVersion5ActorDeadBit(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    uint8_t dead) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    writeStandingTail(writer, standing);
    BOOST_REQUIRE(writer.writeString(std::string("generated_99")));
    const uint32_t recordCount = 1;
    BOOST_REQUIRE(writer.write(recordCount));
    const uint32_t id = 7;
    const uint8_t nameLength = 0;
    const uint8_t category = static_cast<uint8_t>(CreatureCategory::Animal);
    const uint8_t typeId = 1;
    const uint8_t subtypeId = 2;
    const uint8_t faction = 15;
    const float posX = 40.0f;
    const float posY = 72.0f;
    const int8_t relationScore = -50;
    const uint8_t hasNeed = 0;
    BOOST_REQUIRE(writer.write(id));
    BOOST_REQUIRE(writer.write(nameLength));
    BOOST_REQUIRE(writer.write(category));
    BOOST_REQUIRE(writer.write(typeId));
    BOOST_REQUIRE(writer.write(subtypeId));
    BOOST_REQUIRE(writer.write(faction));
    BOOST_REQUIRE(writer.write(posX));
    BOOST_REQUIRE(writer.write(posY));
    BOOST_REQUIRE(writer.write(relationScore));
    BOOST_REQUIRE(writer.write(hasNeed));
    BOOST_REQUIRE(writer.write(dead));
    stampSaveHeader(file, 5, dataStart);
}

BOOST_AUTO_TEST_CASE(TestVersion5SaveLoadRoundTripsDeadBit) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";

    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    TrackedActorSaveRecord wolf{};
    wolf.id = 7;
    wolf.category = static_cast<uint8_t>(CreatureCategory::Animal);
    wolf.dead = 1;
    actors.records.push_back(wolf);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice25_dead.dat", player, discovery, standing, actors));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice25_dead.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].id, 7u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].dead, 1);
}

BOOST_AUTO_TEST_CASE(TestVersion4ActorBlobLoadsWithDeadZero) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion4CompleteActorRecord("slice25_v4.dat", source, discovery, standing);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice25_v4.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].id, 7u);
    BOOST_CHECK_CLOSE(loadedActors.records[0].needPressure, 0.8f, 0.001f);
    BOOST_CHECK_EQUAL(loadedActors.records[0].dead, 0);
}

BOOST_AUTO_TEST_CASE(TestVersion5DeadBitOtherThanZeroOrOneFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion5ActorDeadBit("slice25_baddead.dat", source, discovery, standing, 2);

    Player loaded;
    loaded.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_CHECK(!saves.load("slice25_baddead.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 5.0f, 0.001f);
}

void writeVersion6WorldBlob(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world, bool truncateWorld) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::filesystem::create_directories("tests/test_data/game_saves");
    std::ofstream file(fullPath, std::ios::binary | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(sizeof(SaveGameHeader));
    const std::streampos dataStart = file.tellp();
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeSerializable(player.getPosition()));
    BOOST_REQUIRE(writer.writeString(player.getTextureID()));
    BOOST_REQUIRE(writer.writeString(player.getCurrentStateName()));
    BOOST_REQUIRE(writer.writeString("current_level_id"));
    writeDiscoveryTail(file, writer, discovery);
    writeStandingTail(writer, standing);
    BOOST_REQUIRE(writer.writeString(actors.worldId));
    const uint32_t recordCount = static_cast<uint32_t>(actors.records.size());
    BOOST_REQUIRE(writer.write(recordCount));
    for (const TrackedActorSaveRecord& record : actors.records) {
        BOOST_REQUIRE(writer.write(record.id));
        BOOST_REQUIRE(writer.write(record.nameLength));
        if (record.nameLength > 0) {
            file.write(record.name.data(), static_cast<std::streamsize>(record.nameLength));
            BOOST_REQUIRE(file.good());
        }
        BOOST_REQUIRE(writer.write(record.category));
        BOOST_REQUIRE(writer.write(record.typeId));
        BOOST_REQUIRE(writer.write(record.subtypeId));
        BOOST_REQUIRE(writer.write(record.faction));
        BOOST_REQUIRE(writer.write(record.posX));
        BOOST_REQUIRE(writer.write(record.posY));
        BOOST_REQUIRE(writer.write(record.relationScore));
        BOOST_REQUIRE(writer.write(record.hasNeed));
        if (record.hasNeed == 1) {
            BOOST_REQUIRE(writer.write(record.needPressure));
        }
        BOOST_REQUIRE(writer.write(record.dead));
    }
    BOOST_REQUIRE(writer.writeString(world.worldId));
    if (truncateWorld) {
        stampSaveHeader(file, 6, dataStart);
        return;
    }
    BOOST_REQUIRE(writer.write(world.blockVersion));
    const int32_t width = static_cast<int32_t>(world.config.width);
    const int32_t height = static_cast<int32_t>(world.config.height);
    const int32_t seed = static_cast<int32_t>(world.config.seed);
    BOOST_REQUIRE(writer.write(width));
    BOOST_REQUIRE(writer.write(height));
    BOOST_REQUIRE(writer.write(seed));
    BOOST_REQUIRE(writer.write(world.config.elevationFrequency));
    BOOST_REQUIRE(writer.write(world.config.humidityFrequency));
    BOOST_REQUIRE(writer.write(world.config.waterLevel));
    BOOST_REQUIRE(writer.write(world.config.mountainLevel));
    const uint8_t populate = world.config.populate ? 1 : 0;
    BOOST_REQUIRE(writer.write(populate));
    const uint32_t harvestableCount = static_cast<uint32_t>(world.harvestables.size());
    BOOST_REQUIRE(writer.write(harvestableCount));
    for (const HarvestableDepletionSaveRecord& record : world.harvestables) {
        BOOST_REQUIRE(writer.write(record.tileX));
        BOOST_REQUIRE(writer.write(record.tileY));
        BOOST_REQUIRE(writer.write(record.harvestType));
        BOOST_REQUIRE(writer.writeString(record.resourceId));
        BOOST_REQUIRE(writer.write(record.remainingRespawn));
    }
    const uint32_t scarceCount = static_cast<uint32_t>(world.scarceCells.size());
    BOOST_REQUIRE(writer.write(scarceCount));
    for (const ScarceCellSaveRecord& cell : world.scarceCells) {
        BOOST_REQUIRE(writer.write(cell.cellX));
        BOOST_REQUIRE(writer.write(cell.cellY));
        BOOST_REQUIRE(writer.write(cell.centerX));
        BOOST_REQUIRE(writer.write(cell.centerY));
    }
    BOOST_REQUIRE(writer.write(world.herdRecordVersion));
    const uint32_t herdCount = static_cast<uint32_t>(world.herds.size());
    BOOST_REQUIRE(writer.write(herdCount));
    for (const AnonymousHerdSaveRecord& record : world.herds) {
        BOOST_REQUIRE(writer.write(record.typeId));
        BOOST_REQUIRE(writer.write(record.subtypeId));
        BOOST_REQUIRE(writer.write(record.posX));
        BOOST_REQUIRE(writer.write(record.posY));
        BOOST_REQUIRE(writer.write(record.relationScore));
        for (uint8_t reserved : record.reserved) {
            BOOST_REQUIRE(writer.write(reserved));
        }
    }
    stampSaveHeader(file, 6, dataStart);
}

BOOST_AUTO_TEST_CASE(TestVersion6SaveLoadRoundTripsWorldBlob) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    TrackedActorSaveRecord wolf{};
    wolf.id = 7;
    wolf.category = static_cast<uint8_t>(CreatureCategory::Animal);
    wolf.dead = 1;
    actors.records.push_back(wolf);

    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.config.elevationFrequency = 0.1f;
    world.config.humidityFrequency = 0.1f;
    world.config.waterLevel = 0.3f;
    world.config.mountainLevel = 0.7f;
    world.config.populate = false;
    HarvestableDepletionSaveRecord harvest{};
    harvest.tileX = 4;
    harvest.tileY = 5;
    harvest.harvestType = static_cast<uint8_t>(VoidLight::HarvestType::Chopping);
    harvest.resourceId = "wood";
    harvest.remainingRespawn = 12.5f;
    world.harvestables.push_back(harvest);
    ScarceCellSaveRecord scarce{};
    scarce.cellX = 1;
    scarce.cellY = 2;
    scarce.centerX = 48.0f;
    scarce.centerY = 80.0f;
    world.scarceCells.push_back(scarce);
    world.herdRecordVersion = 1;
    AnonymousHerdSaveRecord herd{};
    herd.typeId = 2;
    herd.subtypeId = 1;
    herd.posX = 64.0f;
    herd.posY = 96.0f;
    herd.relationScore = -3;
    world.herds.push_back(herd);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice27_world.dat", player, discovery, standing, actors, world));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_world.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    BOOST_CHECK_EQUAL(loadedWorld.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedWorld.config.seed, 99);
    BOOST_CHECK_EQUAL(loadedWorld.config.width, 32);
    BOOST_CHECK_EQUAL(loadedWorld.config.height, 32);
    BOOST_REQUIRE_EQUAL(loadedWorld.harvestables.size(), 1u);
    BOOST_CHECK_EQUAL(loadedWorld.harvestables[0].tileX, 4);
    BOOST_CHECK_EQUAL(loadedWorld.harvestables[0].tileY, 5);
    BOOST_CHECK_EQUAL(loadedWorld.harvestables[0].harvestType,
        static_cast<uint8_t>(VoidLight::HarvestType::Chopping));
    BOOST_CHECK_EQUAL(loadedWorld.harvestables[0].resourceId, "wood");
    BOOST_CHECK_CLOSE(loadedWorld.harvestables[0].remainingRespawn, 12.5f, 0.001f);
    BOOST_REQUIRE_EQUAL(loadedWorld.scarceCells.size(), 1u);
    BOOST_CHECK_EQUAL(loadedWorld.scarceCells[0].cellX, 1);
    BOOST_CHECK_EQUAL(loadedWorld.scarceCells[0].cellY, 2);
    BOOST_CHECK_CLOSE(loadedWorld.scarceCells[0].centerX, 48.0f, 0.001f);
    BOOST_CHECK_CLOSE(loadedWorld.scarceCells[0].centerY, 80.0f, 0.001f);
    BOOST_REQUIRE_EQUAL(loadedWorld.herds.size(), 1u);
    BOOST_CHECK_EQUAL(loadedWorld.herds[0].typeId, 2);
    BOOST_CHECK_EQUAL(loadedWorld.herds[0].subtypeId, 1);
    BOOST_CHECK_CLOSE(loadedWorld.herds[0].posX, 64.0f, 0.001f);
    BOOST_CHECK_CLOSE(loadedWorld.herds[0].posY, 96.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedWorld.herds[0].relationScore, -3);
    for (uint8_t reserved : loadedWorld.herds[0].reserved) {
        BOOST_CHECK_EQUAL(reserved, 0);
    }

    Player discarded;
    DiscoverySaveBlob discardedDiscovery;
    PlayerStandingSaveBlob discardedStanding;
    TrackedActorSaveBlob discardedActors;
    BOOST_REQUIRE(saves.load("slice27_world.dat", discarded, discardedDiscovery,
        discardedStanding, discardedActors));
    BOOST_REQUIRE_EQUAL(discardedActors.records.size(), 1u);
    BOOST_CHECK_EQUAL(discardedActors.records[0].id, 7u);
    BOOST_CHECK_EQUAL(discardedActors.records[0].dead, 1);

    Player twoArgPlayer;
    twoArgPlayer.setPosition(Vector2D(9.0f, 8.0f));
    BOOST_REQUIRE(saves.save("slice27_twoarg.dat", twoArgPlayer));
    Player twoArgLoaded;
    DiscoverySaveBlob twoArgDiscovery;
    PlayerStandingSaveBlob twoArgStanding;
    TrackedActorSaveBlob twoArgActors;
    WorldSaveBlob twoArgWorld;
    BOOST_REQUIRE(saves.load("slice27_twoarg.dat", twoArgLoaded, twoArgDiscovery,
        twoArgStanding, twoArgActors, twoArgWorld));
    BOOST_CHECK(twoArgWorld.worldId.empty());
    BOOST_CHECK(twoArgWorld.harvestables.empty());
    BOOST_CHECK(twoArgWorld.scarceCells.empty());
    BOOST_CHECK(twoArgWorld.herds.empty());
}

WorldSaveBlob makeFiniteVersion6WorldBlob() {
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.config.elevationFrequency = 0.1f;
    world.config.humidityFrequency = 0.1f;
    world.config.waterLevel = 0.3f;
    world.config.mountainLevel = 0.7f;
    world.config.populate = false;
    HarvestableDepletionSaveRecord harvest{};
    harvest.tileX = 4;
    harvest.tileY = 5;
    harvest.harvestType = static_cast<uint8_t>(VoidLight::HarvestType::Chopping);
    harvest.resourceId = "wood";
    harvest.remainingRespawn = 12.5f;
    world.harvestables.push_back(harvest);
    ScarceCellSaveRecord scarce{};
    scarce.cellX = 1;
    scarce.cellY = 2;
    scarce.centerX = 48.0f;
    scarce.centerY = 80.0f;
    world.scarceCells.push_back(scarce);
    world.herdRecordVersion = 1;
    AnonymousHerdSaveRecord herd{};
    herd.typeId = 2;
    herd.subtypeId = 1;
    herd.posX = 64.0f;
    herd.posY = 96.0f;
    herd.relationScore = -3;
    world.herds.push_back(herd);
    return world;
}

bool loadVersion6WorldBlob(SaveGameManager& saves, const std::string& fileName) {
    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    return saves.load(fileName, loaded, loadedDiscovery, loadedStanding, loadedActors,
        loadedWorld);
}

BOOST_AUTO_TEST_CASE(TestVersion6NonFiniteGenerationFloatFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";

    const float nanValue = std::numeric_limits<float>::quiet_NaN();
    const char* files[4] = {
        "slice27_nan_elev.dat",
        "slice27_nan_humid.dat",
        "slice27_nan_water.dat",
        "slice27_nan_mountain.dat",
    };
    for (int i = 0; i < 4; ++i) {
        WorldSaveBlob world = makeFiniteVersion6WorldBlob();
        if (i == 0) {
            world.config.elevationFrequency = nanValue;
        } else if (i == 1) {
            world.config.humidityFrequency = nanValue;
        } else if (i == 2) {
            world.config.waterLevel = nanValue;
        } else {
            world.config.mountainLevel = nanValue;
        }
        Player player;
        player.setPosition(Vector2D(40.0f, 72.0f));
        BOOST_REQUIRE(saves.save(files[i], player, discovery, standing, actors, world));
        BOOST_CHECK(!loadVersion6WorldBlob(saves, files[i]));
        std::filesystem::remove(std::string("tests/test_data/game_saves/") + files[i]);
    }
}

BOOST_AUTO_TEST_CASE(TestVersion6NonFiniteScarceCenterFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";

    WorldSaveBlob nanX = makeFiniteVersion6WorldBlob();
    nanX.scarceCells[0].centerX = std::numeric_limits<float>::quiet_NaN();
    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice27_nan_scarce_x.dat", player, discovery, standing, actors,
        nanX));
    BOOST_CHECK(!loadVersion6WorldBlob(saves, "slice27_nan_scarce_x.dat"));

    WorldSaveBlob infY = makeFiniteVersion6WorldBlob();
    infY.scarceCells[0].centerY = std::numeric_limits<float>::infinity();
    BOOST_REQUIRE(saves.save("slice27_inf_scarce_y.dat", player, discovery, standing, actors,
        infY));
    BOOST_CHECK(!loadVersion6WorldBlob(saves, "slice27_inf_scarce_y.dat"));

    std::filesystem::remove("tests/test_data/game_saves/slice27_nan_scarce_x.dat");
    std::filesystem::remove("tests/test_data/game_saves/slice27_inf_scarce_y.dat");
}

BOOST_AUTO_TEST_CASE(TestVersion6NonFiniteHerdPoseFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";

    WorldSaveBlob nanX = makeFiniteVersion6WorldBlob();
    nanX.herds[0].posX = std::numeric_limits<float>::quiet_NaN();
    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice27_nan_herd_x.dat", player, discovery, standing, actors,
        nanX));
    BOOST_CHECK(!loadVersion6WorldBlob(saves, "slice27_nan_herd_x.dat"));

    WorldSaveBlob infY = makeFiniteVersion6WorldBlob();
    infY.herds[0].posY = std::numeric_limits<float>::infinity();
    BOOST_REQUIRE(saves.save("slice27_inf_herd_y.dat", player, discovery, standing, actors,
        infY));
    BOOST_CHECK(!loadVersion6WorldBlob(saves, "slice27_inf_herd_y.dat"));

    std::filesystem::remove("tests/test_data/game_saves/slice27_nan_herd_x.dat");
    std::filesystem::remove("tests/test_data/game_saves/slice27_inf_herd_y.dat");
}

BOOST_AUTO_TEST_CASE(TestVersion5SaveLoadsPlayerActorsWithoutWorld) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    VoidLight::WorldData world;
    world.worldId = "generated_99";
    world.allocateDiscovery(32, 32);
    BOOST_REQUIRE(world.markExploredNeighborhood(8, 8));

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    discovery.chunksX = static_cast<uint16_t>(world.discoveryChunksX);
    discovery.chunksY = static_cast<uint16_t>(world.discoveryChunksY);
    discovery.bytes = world.discovery;

    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion5ActorDeadBit("slice27_v5.dat", source, discovery, standing, 1);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice27_v5.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    BOOST_CHECK(loadedWorld.worldId.empty());
    BOOST_CHECK(loadedWorld.harvestables.empty());
    BOOST_CHECK(loadedWorld.scarceCells.empty());
    BOOST_CHECK(loadedWorld.herds.empty());
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].dead, 1);
}

BOOST_AUTO_TEST_CASE(TestVersion6TruncatedWorldTailFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";

    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion6WorldBlob("slice27_trunc.dat", source, discovery, standing, actors, world,
        true);

    Player truncated;
    truncated.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob truncatedDiscovery;
    PlayerStandingSaveBlob truncatedStanding;
    TrackedActorSaveBlob truncatedActors;
    WorldSaveBlob truncatedWorld;
    BOOST_CHECK(!saves.load("slice27_trunc.dat", truncated, truncatedDiscovery,
        truncatedStanding, truncatedActors, truncatedWorld));
    BOOST_CHECK_CLOSE(truncated.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(truncated.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion6BadBlockVersionFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";

    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 2;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion6WorldBlob("slice27_badblock.dat", source, discovery, standing, actors, world,
        false);

    Player loaded;
    loaded.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_CHECK(!saves.load("slice27_badblock.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 5.0f, 0.001f);
}

void fillEmptyInventorySlots(std::vector<InventorySlotSaveRecord>& slots, uint16_t count) {
    slots.assign(count, InventorySlotSaveRecord{});
}

void writeVersion7InventoryTail(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, bool truncateInventory) {
    writeVersion6WorldBlob(fileName, player, discovery, standing, actors, world, false);
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::ofstream file(fullPath, std::ios::binary | std::ios::in | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(0, std::ios::end);
    const std::streampos dataStart = static_cast<std::streamoff>(sizeof(SaveGameHeader));
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeString(inventories.worldId));
    if (truncateInventory) {
        stampSaveHeader(file, 7, dataStart);
        return;
    }
    BOOST_REQUIRE(writer.write(inventories.blockVersion));
    BOOST_REQUIRE(writer.write(inventories.hasPlayer));
    if (inventories.hasPlayer == 1) {
        const uint16_t playerSlotCount =
            static_cast<uint16_t>(inventories.playerSlots.size());
        BOOST_REQUIRE(writer.write(playerSlotCount));
        for (const InventorySlotSaveRecord& slot : inventories.playerSlots) {
            BOOST_REQUIRE(writer.writeString(slot.resourceId));
            BOOST_REQUIRE(writer.write(slot.quantity));
        }
    }
    const uint32_t recordCount = static_cast<uint32_t>(inventories.records.size());
    BOOST_REQUIRE(writer.write(recordCount));
    for (const InventoryActorSaveRecord& record : inventories.records) {
        BOOST_REQUIRE(writer.write(record.actorId));
        const uint16_t slotCount = static_cast<uint16_t>(record.slots.size());
        BOOST_REQUIRE(writer.write(slotCount));
        for (const InventorySlotSaveRecord& slot : record.slots) {
            BOOST_REQUIRE(writer.writeString(slot.resourceId));
            BOOST_REQUIRE(writer.write(slot.quantity));
        }
    }
    stampSaveHeader(file, 7, dataStart);
}

BOOST_AUTO_TEST_CASE(TestVersion7SaveLoadRoundTripsInventoryBlob) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;

    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 1;
    inventories.hasPlayer = 1;
    fillEmptyInventorySlots(inventories.playerSlots, 20);
    inventories.playerSlots[0].resourceId = "gold_coins";
    inventories.playerSlots[0].quantity = 40;
    inventories.playerSlots[2].resourceId = "health_potion";
    inventories.playerSlots[2].quantity = 1;
    InventoryActorSaveRecord merchant{};
    merchant.actorId = 7;
    fillEmptyInventorySlots(merchant.slots, 20);
    merchant.slots[0].resourceId = "bread";
    merchant.slots[0].quantity = 4;
    inventories.records.push_back(merchant);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice28_inventory.dat", player, discovery, standing, actors,
        world, inventories));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_inventory.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    BOOST_CHECK_EQUAL(loadedInventories.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedInventories.hasPlayer, 1);
    BOOST_REQUIRE_EQUAL(loadedInventories.playerSlots.size(), 20u);
    BOOST_CHECK_EQUAL(loadedInventories.playerSlots[0].resourceId, "gold_coins");
    BOOST_CHECK_EQUAL(loadedInventories.playerSlots[0].quantity, 40);
    BOOST_CHECK(loadedInventories.playerSlots[1].resourceId.empty());
    BOOST_CHECK_EQUAL(loadedInventories.playerSlots[1].quantity, 0);
    BOOST_CHECK_EQUAL(loadedInventories.playerSlots[2].resourceId, "health_potion");
    BOOST_CHECK_EQUAL(loadedInventories.playerSlots[2].quantity, 1);
    BOOST_REQUIRE_EQUAL(loadedInventories.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedInventories.records[0].actorId, 7u);
    BOOST_REQUIRE_EQUAL(loadedInventories.records[0].slots.size(), 20u);
    BOOST_CHECK_EQUAL(loadedInventories.records[0].slots[0].resourceId, "bread");
    BOOST_CHECK_EQUAL(loadedInventories.records[0].slots[0].quantity, 4);

    Player discarded;
    DiscoverySaveBlob discardedDiscovery;
    PlayerStandingSaveBlob discardedStanding;
    TrackedActorSaveBlob discardedActors;
    WorldSaveBlob discardedWorld;
    BOOST_REQUIRE(saves.load("slice28_inventory.dat", discarded, discardedDiscovery,
        discardedStanding, discardedActors, discardedWorld));
    BOOST_CHECK_EQUAL(discardedWorld.worldId, "generated_99");
    BOOST_CHECK_EQUAL(discardedWorld.config.seed, 99);

    Player twoArgPlayer;
    twoArgPlayer.setPosition(Vector2D(9.0f, 8.0f));
    BOOST_REQUIRE(saves.save("slice28_twoarg.dat", twoArgPlayer));
    Player twoArgLoaded;
    DiscoverySaveBlob twoArgDiscovery;
    PlayerStandingSaveBlob twoArgStanding;
    TrackedActorSaveBlob twoArgActors;
    WorldSaveBlob twoArgWorld;
    InventorySaveBlob twoArgInventories;
    BOOST_REQUIRE(saves.load("slice28_twoarg.dat", twoArgLoaded, twoArgDiscovery,
        twoArgStanding, twoArgActors, twoArgWorld, twoArgInventories));
    BOOST_CHECK(twoArgInventories.worldId.empty());
    BOOST_CHECK_EQUAL(twoArgInventories.hasPlayer, 0);
    BOOST_CHECK(twoArgInventories.records.empty());
}

BOOST_AUTO_TEST_CASE(TestVersion6SaveLoadsPlayerWorldWithoutInventory) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion6WorldBlob("slice28_v6.dat", source, discovery, standing, actors, world,
        false);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_REQUIRE(saves.load("slice28_v6.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    BOOST_CHECK_EQUAL(loadedWorld.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedWorld.config.seed, 99);
    BOOST_CHECK(loadedInventories.worldId.empty());
    BOOST_CHECK_EQUAL(loadedInventories.hasPlayer, 0);
    BOOST_CHECK(loadedInventories.records.empty());
}

BOOST_AUTO_TEST_CASE(TestVersion7TruncatedInventoryTailFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion7InventoryTail("slice28_trunc.dat", source, discovery, standing, actors,
        world, inventories, true);

    Player truncated;
    truncated.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob truncatedDiscovery;
    PlayerStandingSaveBlob truncatedStanding;
    TrackedActorSaveBlob truncatedActors;
    WorldSaveBlob truncatedWorld;
    InventorySaveBlob truncatedInventories;
    BOOST_CHECK(!saves.load("slice28_trunc.dat", truncated, truncatedDiscovery,
        truncatedStanding, truncatedActors, truncatedWorld, truncatedInventories));
    BOOST_CHECK_CLOSE(truncated.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(truncated.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion7BadInventoryBlockVersionFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 2;
    inventories.hasPlayer = 0;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion7InventoryTail("slice28_badblock.dat", source, discovery, standing, actors,
        world, inventories, false);

    Player loaded;
    loaded.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    BOOST_CHECK(!saves.load("slice28_badblock.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion7DuplicateInventoryActorIdFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;

    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 1;
    InventoryActorSaveRecord first{};
    first.actorId = 7;
    fillEmptyInventorySlots(first.slots, 20);
    InventoryActorSaveRecord second = first;
    inventories.records.push_back(first);
    inventories.records.push_back(second);

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    BOOST_CHECK(!saves.save("slice28_dupid.dat", source, discovery, standing, actors, world,
        inventories));
}

void fillDefaultStanceBlob(StanceSaveBlob& stance) {
    stance.stanceCount = 16;
    for (uint8_t i = 0; i < 16; ++i) {
        stance.cells[i][i] = 0;
    }
}

void writeVersion8SessionTail(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session,
    bool truncateSession) {
    writeVersion7InventoryTail(fileName, player, discovery, standing, actors, world,
        inventories, false);
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::ofstream file(fullPath, std::ios::binary | std::ios::in | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(0, std::ios::end);
    const std::streampos dataStart = static_cast<std::streamoff>(sizeof(SaveGameHeader));
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeString(session.worldId));
    if (truncateSession) {
        stampSaveHeader(file, 8, dataStart);
        return;
    }
    BOOST_REQUIRE(writer.write(session.blockVersion));
    BOOST_REQUIRE(writer.write(session.hour));
    BOOST_REQUIRE(writer.write(session.day));
    BOOST_REQUIRE(writer.write(session.totalGameSeconds));
    BOOST_REQUIRE(writer.write(session.season));
    BOOST_REQUIRE(writer.write(session.weather));
    stampSaveHeader(file, 8, dataStart);
}

void writeVersion8CompleteSlot(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session) {
    writeVersion8SessionTail(fileName, player, discovery, standing, actors, world,
        inventories, session, false);
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    std::ofstream file(fullPath, std::ios::binary | std::ios::in | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(0, std::ios::end);
    const std::streampos dataStart = static_cast<std::streamoff>(sizeof(SaveGameHeader));
    BinarySerial::Writer writer(file);
    const std::string emptyWorldId;
    BOOST_REQUIRE(writer.writeString(emptyWorldId));
    const uint32_t healthBlockVersion = 1;
    const uint8_t healthHasPlayer = 0;
    BOOST_REQUIRE(writer.write(healthBlockVersion));
    BOOST_REQUIRE(writer.write(healthHasPlayer));
    const uint32_t healthRecordCount = 0;
    BOOST_REQUIRE(writer.write(healthRecordCount));
    BOOST_REQUIRE(writer.writeString(emptyWorldId));
    const uint32_t stanceBlockVersion = 1;
    const uint8_t stanceCount = 16;
    BOOST_REQUIRE(writer.write(stanceBlockVersion));
    BOOST_REQUIRE(writer.write(stanceCount));
    for (uint8_t fromFaction = 0; fromFaction < 16; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < 16; ++towardFaction) {
            const uint8_t cell = 0;
            BOOST_REQUIRE(writer.write(cell));
        }
    }
    for (uint8_t fromFaction = 0; fromFaction < 16; ++fromFaction) {
        for (uint8_t towardFaction = 0; towardFaction < 16; ++towardFaction) {
            const float lastDisturb = 0.0f;
            const uint8_t peaceActs = 0;
            const uint8_t armed = 0;
            BOOST_REQUIRE(writer.write(lastDisturb));
            BOOST_REQUIRE(writer.write(peaceActs));
            BOOST_REQUIRE(writer.write(armed));
        }
    }
    stampSaveHeader(file, 8, dataStart);
}

BOOST_AUTO_TEST_CASE(TestVersion8SaveLoadRoundTripsSessionHealthStance) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 1;
    inventories.hasPlayer = 1;
    fillEmptyInventorySlots(inventories.playerSlots, 20);
    inventories.playerSlots[0].resourceId = "gold_coins";
    inventories.playerSlots[0].quantity = 40;

    SessionSaveBlob session;
    session.worldId = "generated_99";
    session.blockVersion = 1;
    session.hour = 22.0f;
    session.day = 1;
    session.totalGameSeconds = 79200.0f;
    session.season = 0;
    session.weather = 2;

    HealthSaveBlob health;
    health.worldId = "generated_99";
    health.blockVersion = 1;
    health.hasPlayer = 1;
    health.playerHealth = 50.0f;
    HealthActorSaveRecord wolf{};
    wolf.actorId = 7;
    wolf.health = 30.0f;
    health.records.push_back(wolf);

    StanceSaveBlob stance;
    stance.worldId = "generated_99";
    stance.blockVersion = 1;
    fillDefaultStanceBlob(stance);
    stance.cells[2][3] = 2;
    stance.recovery[2][3].lastDisturbGameTime = 79200.0f;
    stance.recovery[2][3].armed = 1;

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice29_session.dat", player, discovery, standing, actors,
        world, inventories, session, health, stance));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_REQUIRE(saves.load("slice29_session.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance));
    BOOST_CHECK_EQUAL(loadedSession.worldId, "generated_99");
    BOOST_CHECK_CLOSE(loadedSession.hour, 22.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedSession.day, 1);
    BOOST_CHECK_CLOSE(loadedSession.totalGameSeconds, 79200.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedSession.season, 0);
    BOOST_CHECK_EQUAL(loadedSession.weather, 2);
    BOOST_CHECK_EQUAL(loadedHealth.hasPlayer, 1);
    BOOST_CHECK_CLOSE(loadedHealth.playerHealth, 50.0f, 0.001f);
    BOOST_REQUIRE_EQUAL(loadedHealth.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedHealth.records[0].actorId, 7u);
    BOOST_CHECK_CLOSE(loadedHealth.records[0].health, 30.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedStance.cells[2][3], 2);
    BOOST_CHECK_CLOSE(loadedStance.recovery[2][3].lastDisturbGameTime, 79200.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedStance.recovery[2][3].armed, 1);

    Player discarded;
    DiscoverySaveBlob discardedDiscovery;
    PlayerStandingSaveBlob discardedStanding;
    TrackedActorSaveBlob discardedActors;
    WorldSaveBlob discardedWorld;
    InventorySaveBlob discardedInventories;
    BOOST_REQUIRE(saves.load("slice29_session.dat", discarded, discardedDiscovery,
        discardedStanding, discardedActors, discardedWorld, discardedInventories));
    BOOST_CHECK_EQUAL(discardedInventories.worldId, "generated_99");
    BOOST_CHECK_EQUAL(discardedInventories.hasPlayer, 1);

    Player twoArgPlayer;
    twoArgPlayer.setPosition(Vector2D(9.0f, 8.0f));
    BOOST_REQUIRE(saves.save("slice29_twoarg.dat", twoArgPlayer));
    Player twoArgLoaded;
    DiscoverySaveBlob twoArgDiscovery;
    PlayerStandingSaveBlob twoArgStanding;
    TrackedActorSaveBlob twoArgActors;
    WorldSaveBlob twoArgWorld;
    InventorySaveBlob twoArgInventories;
    SessionSaveBlob twoArgSession;
    HealthSaveBlob twoArgHealth;
    StanceSaveBlob twoArgStance;
    BOOST_REQUIRE(saves.load("slice29_twoarg.dat", twoArgLoaded, twoArgDiscovery,
        twoArgStanding, twoArgActors, twoArgWorld, twoArgInventories, twoArgSession,
        twoArgHealth, twoArgStance));
    BOOST_CHECK(twoArgSession.worldId.empty());
    BOOST_CHECK(twoArgHealth.worldId.empty());
    BOOST_CHECK_EQUAL(twoArgHealth.hasPlayer, 0);
    BOOST_CHECK(twoArgStance.worldId.empty());
}

BOOST_AUTO_TEST_CASE(TestVersion7SaveLoadsPlayerInventoryWithoutSession) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 1;
    inventories.hasPlayer = 1;
    fillEmptyInventorySlots(inventories.playerSlots, 20);
    inventories.playerSlots[0].resourceId = "gold_coins";
    inventories.playerSlots[0].quantity = 40;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion7InventoryTail("slice29_v7.dat", source, discovery, standing, actors, world,
        inventories, false);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_REQUIRE(saves.load("slice29_v7.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance));
    BOOST_CHECK_EQUAL(loadedInventories.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedInventories.hasPlayer, 1);
    BOOST_CHECK(loadedSession.worldId.empty());
    BOOST_CHECK(loadedHealth.worldId.empty());
    BOOST_CHECK_EQUAL(loadedHealth.hasPlayer, 0);
    BOOST_CHECK(loadedStance.worldId.empty());
    BOOST_CHECK_EQUAL(loadedStance.recovery[2][3].armed, 0);
}

BOOST_AUTO_TEST_CASE(TestVersion8TruncatedSessionTailFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    SessionSaveBlob session;
    session.worldId = "generated_99";

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion8SessionTail("slice29_trunc.dat", source, discovery, standing, actors, world,
        inventories, session, true);

    Player truncated;
    truncated.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob truncatedDiscovery;
    PlayerStandingSaveBlob truncatedStanding;
    TrackedActorSaveBlob truncatedActors;
    WorldSaveBlob truncatedWorld;
    InventorySaveBlob truncatedInventories;
    SessionSaveBlob truncatedSession;
    HealthSaveBlob truncatedHealth;
    StanceSaveBlob truncatedStance;
    BOOST_CHECK(!saves.load("slice29_trunc.dat", truncated, truncatedDiscovery,
        truncatedStanding, truncatedActors, truncatedWorld, truncatedInventories,
        truncatedSession, truncatedHealth, truncatedStance));
    BOOST_CHECK_CLOSE(truncated.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(truncated.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion8BadSessionBlockVersionFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    SessionSaveBlob session;
    session.worldId = "generated_99";
    session.blockVersion = 2;
    session.hour = 22.0f;
    session.day = 1;
    session.totalGameSeconds = 79200.0f;
    session.season = 0;
    session.weather = 2;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion8SessionTail("slice29_badblock.dat", source, discovery, standing, actors,
        world, inventories, session, false);

    Player loaded;
    loaded.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_CHECK(!saves.load("slice29_badblock.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion8BadWeatherFailsLoad) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    SessionSaveBlob session;
    session.worldId = "generated_99";
    session.blockVersion = 1;
    session.hour = 22.0f;
    session.day = 1;
    session.totalGameSeconds = 79200.0f;
    session.season = 0;
    session.weather = 7;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion8SessionTail("slice29_badweather.dat", source, discovery, standing, actors,
        world, inventories, session, false);

    Player loaded;
    loaded.setPosition(Vector2D(4.0f, 5.0f));
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_CHECK(!saves.load("slice29_badweather.dat", loaded, loadedDiscovery,
        loadedStanding, loadedActors, loadedWorld, loadedInventories, loadedSession,
        loadedHealth, loadedStance));
    BOOST_CHECK_CLOSE(loaded.getPosition().getX(), 4.0f, 0.001f);
    BOOST_CHECK_CLOSE(loaded.getPosition().getY(), 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestCurrentPlaySlotIsOne) {
    BOOST_CHECK_EQUAL(SaveGameManager::kCurrentPlaySlot, 1);
}

BOOST_AUTO_TEST_CASE(TestWriterVersionIsTen) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice36_v10.dat", player));

    std::ifstream file("tests/test_data/game_saves/slice36_v10.dat", std::ios::binary);
    BOOST_REQUIRE(file.is_open());
    SaveGameHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
    BOOST_CHECK_EQUAL(header.version, 10u);
}

BOOST_AUTO_TEST_CASE(TestVersion8SlotLoadsWithCooldownZero) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    TrackedActorSaveRecord wolf{};
    wolf.id = 7;
    wolf.category = static_cast<uint8_t>(CreatureCategory::Animal);
    wolf.breedingCooldown = 42.5f;
    actors.records.push_back(wolf);
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    InventorySaveBlob inventories;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 1;
    SessionSaveBlob session;
    session.worldId = "generated_99";
    session.blockVersion = 1;
    session.hour = 8.0f;
    session.day = 1;
    session.totalGameSeconds = 0.0f;
    session.season = 0;
    session.weather = 0;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion8CompleteSlot("slice34_v8.dat", source, discovery, standing, actors, world,
        inventories, session);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    BOOST_REQUIRE(saves.load("slice34_v8.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession));
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 1u);
    BOOST_CHECK_CLOSE(loadedActors.records[0].breedingCooldown, 0.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestTrackedActorCooldownRoundTrips) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    TrackedActorSaveRecord wolf{};
    wolf.id = 7;
    wolf.category = static_cast<uint8_t>(CreatureCategory::Animal);
    wolf.breedingCooldown = 42.5f;
    actors.records.push_back(wolf);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice34_cooldown.dat", player, discovery, standing, actors));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    BOOST_REQUIRE(saves.load("slice34_cooldown.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors));
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 1u);
    BOOST_CHECK_CLOSE(loadedActors.records[0].breedingCooldown, 42.5f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestAnonymousHerdReservedCooldownRoundTrips) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    discovery.worldId = "generated_99";
    PlayerStandingSaveBlob standing;
    standing.worldId = "generated_99";
    TrackedActorSaveBlob actors;
    actors.worldId = "generated_99";
    WorldSaveBlob world;
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    AnonymousHerdSaveRecord herd{};
    herd.typeId = 2;
    herd.subtypeId = 1;
    herd.posX = 64.0f;
    herd.posY = 96.0f;
    const uint32_t bits = std::bit_cast<uint32_t>(12.0f);
    herd.reserved[0] = static_cast<uint8_t>(bits & 0xFFu);
    herd.reserved[1] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
    herd.reserved[2] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
    herd.reserved[3] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
    world.herds.push_back(herd);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice34_herd.dat", player, discovery, standing, actors, world));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    BOOST_REQUIRE(saves.load("slice34_herd.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld));
    BOOST_REQUIRE_EQUAL(loadedWorld.herds.size(), 1u);
    const uint32_t loadedBits = static_cast<uint32_t>(loadedWorld.herds[0].reserved[0]) |
        (static_cast<uint32_t>(loadedWorld.herds[0].reserved[1]) << 8) |
        (static_cast<uint32_t>(loadedWorld.herds[0].reserved[2]) << 16) |
        (static_cast<uint32_t>(loadedWorld.herds[0].reserved[3]) << 24);
    BOOST_CHECK_CLOSE(std::bit_cast<float>(loadedBits), 12.0f, 0.001f);
    for (size_t i = 4; i < loadedWorld.herds[0].reserved.size(); ++i) {
        BOOST_CHECK_EQUAL(loadedWorld.herds[0].reserved[i], 0);
    }
}

void fillSlice36PrefixBlobs(DiscoverySaveBlob& discovery, PlayerStandingSaveBlob& standing,
    TrackedActorSaveBlob& actors, WorldSaveBlob& world, InventorySaveBlob& inventories,
    SessionSaveBlob& session, HealthSaveBlob& health, StanceSaveBlob& stance) {
    discovery.worldId = "generated_99";
    standing.worldId = "generated_99";
    actors.worldId = "generated_99";
    world.worldId = "generated_99";
    world.blockVersion = 1;
    world.config.width = 32;
    world.config.height = 32;
    world.config.seed = 99;
    world.herdRecordVersion = 1;
    inventories.worldId = "generated_99";
    inventories.blockVersion = 1;
    session.worldId = "generated_99";
    session.blockVersion = 1;
    session.hour = 8.0f;
    session.day = 1;
    session.totalGameSeconds = 0.0f;
    session.season = 0;
    session.weather = 0;
    health.worldId = "generated_99";
    health.blockVersion = 1;
    stance.worldId = "generated_99";
    stance.blockVersion = 1;
    fillDefaultStanceBlob(stance);
}

void fillGiftMemoryRecord(TrackedMemorySaveRecord& record) {
    record.actorId = 7;
    record.aggression = 0.10f;
    record.fear = 0.20f;
    record.curiosity = 0.30f;
    record.suspicion = 0.40f;
    record.bravery = 0.55f;
    record.personalityAggression = 0.55f;
    record.composure = 0.55f;
    record.loyalty = 0.55f;
    record.memoryCount = 1;
    record.nextInlineSlot = 1;
    record.memories[0].subject.kind = static_cast<uint8_t>(MemorySubjectKind::Player);
    record.memories[0].type = 4;
    record.memories[0].value = 0.10f;
    record.memories[0].flags = 0x01;
}

void fillGiftMemoryBlob(TrackedMemorySaveBlob& memories) {
    memories.worldId = "generated_99";
    memories.blockVersion = 1;
    TrackedMemorySaveRecord record{};
    fillGiftMemoryRecord(record);
    memories.records.push_back(record);
}

size_t memoryEntryByteSize() {
    return sizeof(uint8_t) + sizeof(uint32_t) + sizeof(float) * 4 + sizeof(uint8_t) * 3;
}

size_t memoryTailByteSize(const TrackedMemorySaveBlob& memories) {
    size_t size = sizeof(uint32_t) + memories.worldId.size() + sizeof(uint32_t) +
        sizeof(uint32_t);
    for (const TrackedMemorySaveRecord& record : memories.records) {
        size += sizeof(uint32_t) + sizeof(float) * 8 +
            (sizeof(uint8_t) + sizeof(uint32_t)) * 2 + sizeof(float) * 3 +
            sizeof(uint8_t) + sizeof(uint16_t) + sizeof(uint8_t) +
            memoryEntryByteSize() * 6 + sizeof(uint16_t) + sizeof(float) * 8 +
            sizeof(uint32_t) + memoryEntryByteSize() * record.overflow.size();
    }
    return size;
}

void writeTestMemorySubjectKey(BinarySerial::Writer& writer, const MemorySubjectSaveKey& key) {
    BOOST_REQUIRE(writer.write(key.kind));
    BOOST_REQUIRE(writer.write(key.actorId));
}

void writeTestMemoryEntryRecord(BinarySerial::Writer& writer, const MemoryEntrySaveRecord& entry) {
    writeTestMemorySubjectKey(writer, entry.subject);
    BOOST_REQUIRE(writer.writeSerializable(entry.location));
    BOOST_REQUIRE(writer.write(entry.timestamp));
    BOOST_REQUIRE(writer.write(entry.value));
    BOOST_REQUIRE(writer.write(entry.type));
    BOOST_REQUIRE(writer.write(entry.importance));
    BOOST_REQUIRE(writer.write(entry.flags));
}

void rewriteMemoryTail(const std::string& fileName, const TrackedMemorySaveBlob& previous,
    const TrackedMemorySaveBlob& next) {
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    const auto fileSize = std::filesystem::file_size(fullPath);
    const size_t previousTail = memoryTailByteSize(previous);
    BOOST_REQUIRE_GE(fileSize, previousTail);
    std::filesystem::resize_file(fullPath, fileSize - previousTail);

    std::ofstream file(fullPath, std::ios::binary | std::ios::in | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(0, std::ios::end);
    const std::streampos dataStart = static_cast<std::streamoff>(sizeof(SaveGameHeader));
    BinarySerial::Writer writer(file);
    BOOST_REQUIRE(writer.writeString(next.worldId));
    BOOST_REQUIRE(writer.write(next.blockVersion));
    const uint32_t recordCount = static_cast<uint32_t>(next.records.size());
    BOOST_REQUIRE(writer.write(recordCount));
    for (const TrackedMemorySaveRecord& record : next.records) {
        BOOST_REQUIRE(writer.write(record.actorId));
        BOOST_REQUIRE(writer.write(record.aggression));
        BOOST_REQUIRE(writer.write(record.fear));
        BOOST_REQUIRE(writer.write(record.curiosity));
        BOOST_REQUIRE(writer.write(record.suspicion));
        BOOST_REQUIRE(writer.write(record.bravery));
        BOOST_REQUIRE(writer.write(record.personalityAggression));
        BOOST_REQUIRE(writer.write(record.composure));
        BOOST_REQUIRE(writer.write(record.loyalty));
        writeTestMemorySubjectKey(writer, record.lastAttacker);
        writeTestMemorySubjectKey(writer, record.lastTarget);
        BOOST_REQUIRE(writer.write(record.lastCombatTime));
        BOOST_REQUIRE(writer.write(record.totalDamageReceived));
        BOOST_REQUIRE(writer.write(record.totalDamageDealt));
        BOOST_REQUIRE(writer.write(record.combatEncounters));
        BOOST_REQUIRE(writer.write(record.memoryCount));
        BOOST_REQUIRE(writer.write(record.nextInlineSlot));
        for (const MemoryEntrySaveRecord& entry : record.memories) {
            writeTestMemoryEntryRecord(writer, entry);
        }
        BOOST_REQUIRE(writer.write(record.locationCount));
        for (const Vector2D& location : record.locationHistory) {
            BOOST_REQUIRE(writer.writeSerializable(location));
        }
        const uint32_t overflowCount = static_cast<uint32_t>(record.overflow.size());
        BOOST_REQUIRE(writer.write(overflowCount));
        for (const MemoryEntrySaveRecord& entry : record.overflow) {
            writeTestMemoryEntryRecord(writer, entry);
        }
    }
    stampSaveHeader(file, 10, dataStart);
}

void writeVersion9CompleteSlot(const std::string& fileName, const Player& player,
    const DiscoverySaveBlob& discovery, const PlayerStandingSaveBlob& standing,
    const TrackedActorSaveBlob& actors, const WorldSaveBlob& world,
    const InventorySaveBlob& inventories, const SessionSaveBlob& session,
    const HealthSaveBlob& health, const StanceSaveBlob& stance) {
    auto& saves = SaveGameManager::Instance();
    BOOST_REQUIRE(saves.save(fileName, player, discovery, standing, actors, world,
        inventories, session, health, stance));
    const std::string fullPath = "tests/test_data/game_saves/" + fileName;
    TrackedMemorySaveBlob emptyMemory;
    const auto fileSize = std::filesystem::file_size(fullPath);
    const size_t emptyTail = memoryTailByteSize(emptyMemory);
    BOOST_REQUIRE_GE(fileSize, emptyTail);
    std::filesystem::resize_file(fullPath, fileSize - emptyTail);
    std::ofstream file(fullPath, std::ios::binary | std::ios::in | std::ios::out);
    BOOST_REQUIRE(file.is_open());
    file.seekp(0, std::ios::end);
    const std::streampos dataStart = static_cast<std::streamoff>(sizeof(SaveGameHeader));
    stampSaveHeader(file, 9, dataStart);
}

BOOST_AUTO_TEST_CASE(TestMemoryTailRoundTripsGiftRecord) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    WorldSaveBlob world;
    InventorySaveBlob inventories;
    SessionSaveBlob session;
    HealthSaveBlob health;
    StanceSaveBlob stance;
    fillSlice36PrefixBlobs(discovery, standing, actors, world, inventories, session, health,
        stance);
    TrackedMemorySaveBlob memories;
    fillGiftMemoryBlob(memories);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice36_gift.dat", player, discovery, standing, actors, world,
        inventories, session, health, stance, memories));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    TrackedMemorySaveBlob loadedMemory;
    BOOST_REQUIRE(saves.load("slice36_gift.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance, loadedMemory));
    BOOST_CHECK_EQUAL(loadedMemory.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedMemory.blockVersion, 1u);
    BOOST_REQUIRE_EQUAL(loadedMemory.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedMemory.records[0].actorId, 7u);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].aggression, 0.10f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].fear, 0.20f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].curiosity, 0.30f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].suspicion, 0.40f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].bravery, 0.55f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].personalityAggression, 0.55f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].composure, 0.55f, 0.001f);
    BOOST_CHECK_CLOSE(loadedMemory.records[0].loyalty, 0.55f, 0.001f);
    BOOST_CHECK_EQUAL(loadedMemory.records[0].memories[0].type, 4);
    BOOST_CHECK_EQUAL(loadedMemory.records[0].memories[0].subject.kind,
        static_cast<uint8_t>(MemorySubjectKind::Player));
    BOOST_CHECK_CLOSE(loadedMemory.records[0].memories[0].value, 0.10f, 0.001f);
}

BOOST_AUTO_TEST_CASE(TestVersion9SlotLoadsWithEmptyMemory) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    WorldSaveBlob world;
    InventorySaveBlob inventories;
    SessionSaveBlob session;
    HealthSaveBlob health;
    StanceSaveBlob stance;
    fillSlice36PrefixBlobs(discovery, standing, actors, world, inventories, session, health,
        stance);
    TrackedActorSaveRecord merchant{};
    merchant.id = 7;
    merchant.category = 0;
    merchant.breedingCooldown = 4.5f;
    actors.records.push_back(merchant);
    health.hasPlayer = 1;
    health.playerHealth = 50.0f;
    stance.cells[2][3] = 2;

    Player source;
    source.setPosition(Vector2D(15.0f, 25.0f));
    writeVersion9CompleteSlot("slice36_v9.dat", source, discovery, standing, actors, world,
        inventories, session, health, stance);

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    TrackedMemorySaveBlob loadedMemory;
    BOOST_REQUIRE(saves.load("slice36_v9.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance, loadedMemory));
    BOOST_CHECK(loadedMemory.worldId.empty());
    BOOST_CHECK(loadedMemory.records.empty());
    BOOST_REQUIRE_EQUAL(loadedActors.records.size(), 1u);
    BOOST_CHECK_EQUAL(loadedActors.records[0].id, 7u);
    BOOST_CHECK_CLOSE(loadedActors.records[0].breedingCooldown, 4.5f, 0.001f);
    BOOST_CHECK_EQUAL(loadedWorld.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedSession.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedHealth.hasPlayer, 1);
    BOOST_CHECK_CLOSE(loadedHealth.playerHealth, 50.0f, 0.001f);
    BOOST_CHECK_EQUAL(loadedStance.cells[2][3], 2);
}

BOOST_AUTO_TEST_CASE(TestTenArgLoadDiscardsMemoryTail) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    DiscoverySaveBlob discovery;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    WorldSaveBlob world;
    InventorySaveBlob inventories;
    SessionSaveBlob session;
    HealthSaveBlob health;
    StanceSaveBlob stance;
    fillSlice36PrefixBlobs(discovery, standing, actors, world, inventories, session, health,
        stance);
    stance.cells[1][4] = 1;
    TrackedMemorySaveBlob memories;
    fillGiftMemoryBlob(memories);

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice36_discard.dat", player, discovery, standing, actors,
        world, inventories, session, health, stance, memories));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    BOOST_REQUIRE(saves.load("slice36_discard.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance));
    BOOST_CHECK_EQUAL(loadedStance.worldId, "generated_99");
    BOOST_CHECK_EQUAL(loadedStance.cells[1][4], 1);
}

BOOST_AUTO_TEST_CASE(TestShorterSaveWritesEmptyMemoryTail) {
    prepareSlice8SaveManager();
    auto& saves = SaveGameManager::Instance();

    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(saves.save("slice36_short.dat", player));

    Player loaded;
    DiscoverySaveBlob loadedDiscovery;
    PlayerStandingSaveBlob loadedStanding;
    TrackedActorSaveBlob loadedActors;
    WorldSaveBlob loadedWorld;
    InventorySaveBlob loadedInventories;
    SessionSaveBlob loadedSession;
    HealthSaveBlob loadedHealth;
    StanceSaveBlob loadedStance;
    TrackedMemorySaveBlob loadedMemory;
    BOOST_REQUIRE(saves.load("slice36_short.dat", loaded, loadedDiscovery, loadedStanding,
        loadedActors, loadedWorld, loadedInventories, loadedSession, loadedHealth,
        loadedStance, loadedMemory));
    BOOST_CHECK(loadedMemory.worldId.empty());
    BOOST_CHECK(loadedMemory.records.empty());

    std::ifstream file("tests/test_data/game_saves/slice36_short.dat", std::ios::binary);
    BOOST_REQUIRE(file.is_open());
    SaveGameHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(SaveGameHeader));
    BOOST_REQUIRE(file.good());
    BOOST_CHECK_EQUAL(header.version, 10u);
}

void saveGiftSlotForReject(const std::string& fileName, TrackedMemorySaveBlob& memories) {
    prepareSlice8SaveManager();
    DiscoverySaveBlob discovery;
    PlayerStandingSaveBlob standing;
    TrackedActorSaveBlob actors;
    WorldSaveBlob world;
    InventorySaveBlob inventories;
    SessionSaveBlob session;
    HealthSaveBlob health;
    StanceSaveBlob stance;
    fillSlice36PrefixBlobs(discovery, standing, actors, world, inventories, session, health,
        stance);
    fillGiftMemoryBlob(memories);
    Player player;
    player.setPosition(Vector2D(40.0f, 72.0f));
    BOOST_REQUIRE(SaveGameManager::Instance().save(fileName, player, discovery, standing,
        actors, world, inventories, session, health, stance, memories));
}

bool loadSlice36Slot(const std::string& fileName) {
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
    return SaveGameManager::Instance().load(fileName, loaded, discovery, standing, actors,
        world, inventories, session, health, stance, memories);
}

BOOST_AUTO_TEST_CASE(TestMemoryTailRejectsInvalidRecords) {
    TrackedMemorySaveBlob valid;
    saveGiftSlotForReject("slice36_badblock.dat", valid);
    TrackedMemorySaveBlob badBlock = valid;
    badBlock.blockVersion = 2;
    rewriteMemoryTail("slice36_badblock.dat", valid, badBlock);
    BOOST_CHECK(!loadSlice36Slot("slice36_badblock.dat"));

    TrackedMemorySaveBlob duplicateSource;
    saveGiftSlotForReject("slice36_dupid.dat", duplicateSource);
    TrackedMemorySaveBlob duplicate = duplicateSource;
    TrackedMemorySaveRecord second = duplicate.records[0];
    duplicate.records.push_back(second);
    rewriteMemoryTail("slice36_dupid.dat", duplicateSource, duplicate);
    BOOST_CHECK(!loadSlice36Slot("slice36_dupid.dat"));

    TrackedMemorySaveBlob zeroSource;
    saveGiftSlotForReject("slice36_zeroid.dat", zeroSource);
    TrackedMemorySaveBlob zeroId = zeroSource;
    zeroId.records[0].actorId = 0;
    rewriteMemoryTail("slice36_zeroid.dat", zeroSource, zeroId);
    BOOST_CHECK(!loadSlice36Slot("slice36_zeroid.dat"));

    TrackedMemorySaveBlob overflowSource;
    saveGiftSlotForReject("slice36_overflow.dat", overflowSource);
    TrackedMemorySaveBlob overflow = overflowSource;
    overflow.records[0].overflow.resize(51);
    rewriteMemoryTail("slice36_overflow.dat", overflowSource, overflow);
    BOOST_CHECK(!loadSlice36Slot("slice36_overflow.dat"));

    TrackedMemorySaveBlob emotionSource;
    saveGiftSlotForReject("slice36_nan.dat", emotionSource);
    TrackedMemorySaveBlob nanEmotion = emotionSource;
    nanEmotion.records[0].aggression = std::numeric_limits<float>::infinity();
    rewriteMemoryTail("slice36_nan.dat", emotionSource, nanEmotion);
    BOOST_CHECK(!loadSlice36Slot("slice36_nan.dat"));

    TrackedMemorySaveBlob kindSource;
    saveGiftSlotForReject("slice36_kind.dat", kindSource);
    TrackedMemorySaveBlob badKind = kindSource;
    badKind.records[0].memories[0].subject.kind = 3;
    rewriteMemoryTail("slice36_kind.dat", kindSource, badKind);
    BOOST_CHECK(!loadSlice36Slot("slice36_kind.dat"));

    TrackedMemorySaveBlob trackedSource;
    saveGiftSlotForReject("slice36_tracked0.dat", trackedSource);
    TrackedMemorySaveBlob trackedZero = trackedSource;
    trackedZero.records[0].memories[0].subject.kind =
        static_cast<uint8_t>(MemorySubjectKind::TrackedActor);
    trackedZero.records[0].memories[0].subject.actorId = 0;
    rewriteMemoryTail("slice36_tracked0.dat", trackedSource, trackedZero);
    BOOST_CHECK(!loadSlice36Slot("slice36_tracked0.dat"));
}
