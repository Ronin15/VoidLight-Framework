/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef BREEDING_HPP
#define BREEDING_HPP

#include "utils/Vector2D.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace Behaviors {

inline constexpr float BREEDING_FED_PRESSURE_MAX = 0.7f;
inline constexpr float BREEDING_DEFAULT_PAIR_RADIUS = 512.0f;
inline constexpr float BREEDING_DEFAULT_COOLDOWN_SECONDS = 180.0f;
inline constexpr uint8_t BREEDING_DEFAULT_PUPS_PER_BIRTH = 1;

/**
 * @brief Compact species breeding row copied from EDM SpeciesInfo at AI init.
 *
 * present is false when the species ships no "breeding" object. Missing season
 * mask means any season. Spring=1, Summer=2, Fall=4, Winter=8.
 */
struct BreedingSpeciesRow {
    bool present{false};
    std::array<uint8_t, 8> parentRoleIds{};
    uint8_t parentRoleCount{0};
    std::string pupRole{"Pup"};
    float pairRadius{BREEDING_DEFAULT_PAIR_RADIUS};
    float cooldownSeconds{BREEDING_DEFAULT_COOLDOWN_SECONDS};
    uint8_t pupsPerBirth{BREEDING_DEFAULT_PUPS_PER_BIRTH};
    bool hasSeasonMask{false};
    uint8_t seasonMask{0};
    float fedPressureMax{BREEDING_FED_PRESSURE_MAX};
};

/**
 * @brief First eligible pair found by tryCommitBirth.
 *
 * WorldPopulation creates pupsPerBirth pups from these fields. Breeding does
 * not spawn.
 */
struct BirthRequest {
    std::string species;
    std::string pupRole;
    Vector2D pose{};
    bool tracked{false};
    size_t parentA{static_cast<size_t>(-1)};
    size_t parentB{static_cast<size_t>(-1)};
    float cooldownSeconds{BREEDING_DEFAULT_COOLDOWN_SECONDS};
    uint8_t pupsPerBirth{BREEDING_DEFAULT_PUPS_PER_BIRTH};
};

/**
 * @brief Rebuild the dense species-id breeding table (main thread, AI init).
 *
 * Walks the EDM species registry. After this returns the table is immutable
 * until the next rebuild.
 */
void rebuildBreedingSpeciesTables();

/**
 * @brief Decrement sparse cooldown remaining and drop entries at or below 0.
 *
 * Main thread. Absent sidecar means clear.
 */
void tickBreedingCooldowns(float deltaSeconds);

/**
 * @brief Find the first eligible pair and fill a birth request.
 *
 * Walks live animals in stable EDM index order. Does not spawn. False when
 * no pair qualifies.
 */
[[nodiscard]] bool tryCommitBirth(BirthRequest& out);

[[nodiscard]] float breedingCooldownRemaining(size_t edmIndex);

/**
 * @brief Restore remaining cooldown. Writes a sidecar only when remaining > 0.
 */
void restoreBreedingCooldown(size_t edmIndex, float remaining);

void writeAnonymousBreedingCooldown(std::array<uint8_t, 16>& reserved, float remaining);
[[nodiscard]] float readAnonymousBreedingCooldown(const std::array<uint8_t, 16>& reserved);

} // namespace Behaviors

#endif // BREEDING_HPP
