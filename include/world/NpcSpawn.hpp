/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef NPC_SPAWN_HPP
#define NPC_SPAWN_HPP

#include "entities/EntityHandle.hpp"
#include "entities/Sex.hpp"
#include "utils/Vector2D.hpp"
#include <cstdint>
#include <string>

namespace VoidLight {

/**
 * @brief Create an NPC and optionally override the factory suggestedBehavior.
 *
 * createNPCWithRaceClass always auto-registers classes.json suggestedBehavior.
 * After a successful create, spawnNpc writes a tracked ActorIdentity (empty
 * name, significance 1, assigned id) before any optional behavior override.
 * Restore does not use this helper: it assigns a new id.
 * Empty behaviorOverride leaves that assignment (no second assign).
 * Non-empty behaviorOverride calls assignBehavior after create, which writes
 * both homeRole and the current behaviorType.
 */
[[nodiscard]] EntityHandle spawnNpc(const Vector2D& position,
    const std::string& race,
    const std::string& charClass,
    Sex sex = Sex::Unknown,
    uint8_t factionOverride = 0xFF,
    const std::string& behaviorOverride = {});

/**
 * @brief Create a monster and write a tracked identity with an empty name.
 *
 * createMonster auto-registers JSON suggestedBehavior. This helper does not
 * override behavior and does not seed the player score; AIManager seeds when
 * the sidecar is absent. Restore does not use this helper: it assigns a new id.
 */
[[nodiscard]] EntityHandle spawnMonster(const Vector2D& position,
    const std::string& monsterType,
    const std::string& variant,
    Sex sex = Sex::Unknown,
    uint8_t factionOverride = 0xFF);

/**
 * @brief Create an animal. Predators receive a tracked identity with an empty
 *        name. Other animals stay anonymous.
 *
 * createAnimal auto-registers JSON suggestedBehavior. This helper does not
 * override behavior and does not seed the player score. Restore does not use
 * this helper: it assigns a new id.
 */
[[nodiscard]] EntityHandle spawnAnimal(const Vector2D& position,
    const std::string& species,
    const std::string& role,
    Sex sex = Sex::Unknown,
    uint8_t factionOverride = 0xFF);

}

#endif
