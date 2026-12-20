# WorldPopulation and spawn helpers

**Code:** `include/world/WorldPopulation.hpp`, `src/world/WorldPopulation.cpp`,
`include/world/NpcSpawn.hpp`, `src/world/NpcSpawn.cpp`

## Ownership

`WorldManager` coordinates load/unload and keeps the `worldId` populate
registry plus current-world settlement queries. Spawn algorithm lives in
`WorldPopulation`. Humanoid factory+optional behavior override lives in
`VoidLight::spawnNpc`. Wildlife factory+identity lives in
`VoidLight::spawnMonster` and `VoidLight::spawnAnimal`.

`loadNewWorld` populates only when `WorldGenerationConfig::populate` is
`true` (the default). `false` loads the world (tiles, settlements,
harvestables) with no populated NPCs and no registry entry; AIDemo, EventDemo,
and NPC-free test fixtures use it.

`WorldHarvestInit` is the sibling harvest spawn helper. Do not put
environment, stance, forage, decision, discovery, or background-tick policy
on WorldManager.

## Populate order and caps

`WorldPopulation::populate` fills in this order: settlements, wilderness
Warriors, animals, then monsters. Every `trySpawn*` refuses once
`outHandles` reaches `MAX_POPULATED_NPCS_PER_WORLD` (256)
(`src/world/WorldPopulation.cpp:95`, `:117`, `:138`). Settlements take the
shared cap first (`:177-229`). Wilderness Warriors then take
`MAX_WILDERNESS_NPCS_PER_WORLD` (32) (`include/world/WorldPopulation.hpp:19`).
Wildlife uses whatever remains of the 256, with its own caps:
`MAX_WILDERNESS_ANIMALS_PER_WORLD` (32) and
`MAX_WILDERNESS_MONSTERS_PER_WORLD` (16) (`:20-21`).

Wildlife walks the same 64-tile blocks as Warriors (`WILDERNESS_BLOCK_TILES`,
`:22`), reuses `isWalkable` (`src/world/WorldPopulation.cpp:36-38`), skips
used tiles and `isInsideAnySettlement` (`:40-44`), and places one spawn per
block per category. Animals spawn on `PLAINS`, `FOREST`, and `SWAMP`
(`:152-154`). Monsters spawn on `FOREST` and `HAUNTED` (`:156-158`). No
wildlife on `OCEAN`, `MOUNTAIN`, `DESERT`, or `CELESTIAL`.

Animal kinds come from `getSpeciesIds()`, round-robin, role `"Adult"` only
(`:267`, `:299-301`). Monster kinds come from `getMonsterTypeIds()` with
`"Dragon"` and `"Boss"` dropped (`:160-164`, `:268-274`), round-robin, variant
`"Scout"` (`:339-341`). Scout already keeps the Boss variant out. Empty
registry skips that category. Populate does not override behavior, so
factory JSON `suggestedBehavior` stays: Adult Wander, Scout Chase.

Wildlife handles append to the same `outHandles` vector. `WorldManager`
stores that vector on `worldId`. Unload clears wildlife with that world's
other populated handles. `populateWorldEntities` returns when the `worldId`
is already registered. Pause/resume does not call `loadNewWorld`.
`GamePlayState` does not call `createMonster` or `createAnimal`.

## spawnNpc

```cpp
EntityHandle spawnNpc(const Vector2D& position,
                      const std::string& race,
                      const std::string& charClass,
                      Sex sex = Sex::Unknown,
                      uint8_t factionOverride = 0xFF,
                      const std::string& behaviorOverride = {});
```

`createNPCWithRaceClass` currently auto-registers `classes.json`
suggestedBehavior via `AIManager::registerEntity`. After a successful create,
`spawnNpc` writes a tracked `ActorIdentity` (empty name, significance 1,
assigned id). `spawnNpc` does not pass identity into the factory. Empty
`behaviorOverride` leaves the factory assignment. Non-empty override calls
`assignBehavior` after the identity write. Direct factory callers stay
anonymous unless they pass an identity spec. Identity is not saved this
slice. `.cursor/rules/managers.mdc` still says EDM is storage-only; spawn
assignment has not been peeled out of create yet.

Callers: `WorldPopulation` (wilderness Warriors pass faction 1 and empty
behavior override so `classes.json` Chase is home role; settlement merchants,
guards, and villagers pass `settlement.faction` — `0xFF` remains the
class-default sentinel on `spawnNpc`), GamePlayState debug `R` (faction 1, no
Attack override, then `AIManager::adjustPlayerStanding` drops player standing
with faction 1 to the minimum; the stance table is untouched; not in the
populate registry), and `NPCSpawnEvent::execute`.

`EventManager::spawnMerchant` stays event sugar; populate does not go through
deferred MerchantSpawn.

`WorldGenerator` writes `SettlementRecord::faction` 0
(`src/world/WorldGenerator.cpp:902`). Populate forwards `settlement.faction`
for merchants, guards, and villagers (`src/world/WorldPopulation.cpp:192`,
`:211`, `:225`). Wilderness Warriors pass faction 1 (`:252`). Generated
humanoid populated NPCs are therefore faction 0 or 1. Populated monsters keep
`kMonsterFactionId` (14) and populated animals keep `kAnimalFactionId` (15)
unless a caller overrides. After `resetFactionStances()`, `getStance(14, 0)`
and `getStance(14, 1)` are Hostile. Humanoid rows, including wilderness
Warriors, stay Neutral toward monsters and animals. Player relation for
wildlife is the per-creature score, not faction 14 or 15 standing; see
[AIManager Player Relations](../ai/AIManager.md#player-relations).

Settlement merchants (Idle, `FLAG_MERCHANT`) get a survival-need entry at
registration whose forage leash is anchored at their spawn position with
`Behaviors::MERCHANT_FORAGE_LEASH_RADIUS` (384 px), which is defined as
`VILLAGE_RADIUS * TILE_SIZE` (`VILLAGE_RADIUS` is shared from
`include/world/WorldData.hpp` with `WorldGenerator`), so merchants forage
within one settlement radius of home.

## spawnMonster and spawnAnimal

```cpp
EntityHandle spawnMonster(const Vector2D& position,
                          const std::string& monsterType,
                          const std::string& variant,
                          Sex sex = Sex::Unknown,
                          uint8_t factionOverride = 0xFF);

EntityHandle spawnAnimal(const Vector2D& position,
                         const std::string& species,
                         const std::string& role,
                         Sex sex = Sex::Unknown,
                         uint8_t factionOverride = 0xFF);
```

`createMonster` and `createAnimal` auto-register JSON `suggestedBehavior`.
Neither helper overrides behavior or seeds the player score.
`AIManager::assignBehavior` seeds the score when the sidecar is absent.

After a successful create, `spawnMonster` writes a tracked `ActorIdentity`
(empty name, significance 1, assigned id) for every monster
(`src/world/NpcSpawn.cpp:52-57`). `spawnAnimal` writes that identity only
when `getSpeciesInfo(species)->predator` is true (`:73-80`). Other animals
stay anonymous. Factories store identity only when the caller passes
`std::optional<ActorIdentitySpec>` (`src/managers/EntityDataManager.cpp:964-966`,
`:1074-1076`). Direct `createAnimal("Deer", "Adult")` stays anonymous.
Factories do not decide significance.

Far-band membership reads `isTrackedActor`
(`src/managers/BackgroundSimulationManager.cpp:330`). Anonymous far deer and
rabbit stay 0 Hz. A later caller may still pass an identity into
`createAnimal`.
