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
(`src/world/WorldPopulation.cpp:98`, `:120`, `:141`). Settlements take the
shared cap first (`:207-259`). Wilderness Warriors then take
`MAX_WILDERNESS_NPCS_PER_WORLD` (32) (`include/world/WorldPopulation.hpp:21`).
Wildlife uses whatever remains of the 256, with its own caps:
`MAX_WILDERNESS_ANIMALS_PER_WORLD` (32) and
`MAX_WILDERNESS_MONSTERS_PER_WORLD` (16) (`:22-23`).

Wildlife walks the same 64-tile blocks as Warriors (`WILDERNESS_BLOCK_TILES`,
`:24`), reuses `isWalkable` (`src/world/WorldPopulation.cpp:39-41`), skips
used tiles and `isInsideAnySettlement` (`:43-47`), and places one spawn per
block per category. Animals spawn on `PLAINS`, `FOREST`, and `SWAMP`
(`:155-157`). Monsters spawn on `FOREST` and `HAUNTED` (`:159-161`). No
wildlife on `OCEAN`, `MOUNTAIN`, `DESERT`, or `CELESTIAL`.

Animal kinds come from `getSpeciesIds()`, round-robin, role `"Adult"` only
(`:297`, `:328-341`). Populate does not spawn Pups. Monster kinds come from `getMonsterTypeIds()` with
`"Dragon"` and `"Boss"` dropped (`:165-167`, `:298-305`), round-robin, variant
`"Scout"` (`:383`). Scout already keeps the Boss variant out. Empty
registry skips that category. Populate does not override behavior, so
factory JSON `suggestedBehavior` stays: Adult Wander, Scout Chase. Kin-follow
does not change that Adult-only spawn set.

Wildlife handles append to the same `outHandles` vector. `WorldManager`
stores that vector on `worldId`. Unload clears wildlife with that world's
other populated handles. `populateWorldEntities` returns when the `worldId`
is already registered. Pause/resume does not call `loadNewWorld`.
`GamePlayState` does not call `createMonster` or `createAnimal`.

When `matchingWorldRestore` is false and `outHandles` is non-empty at
populate entry, restored handles are already in that vector. Populate
marks each live restored handle's tile used, counts restored Animals toward
`animalsSpawned` and restored Monsters toward `monstersSpawned`, skips
settlement NPCs, wilderness Warriors, monster generation, and predator
animal generation, and still spawns non-predator animals, one per eligible
block, while `animalsSpawned < 32` and `outHandles.size() < 256`. An empty
`outHandles` with `matchingWorldRestore = false` runs the full populate,
including tracked NPCs, monsters, and predators. The older-slot skip is
all-or-nothing: any restored handle skips tracked generation for the rest
of that populate, and anonymous animals still generate.

`matchingWorldRestore = true` skips tracked generation and anonymous
animal generation even when restored handles are empty. Matching restore
already placed the saved herds.

`WorldManager::populateWorldEntities()` is the `loadNewWorld` path.
`populateWorldEntities(std::span<const EntityHandle>, matchingWorldRestore)`
seeds live restored handles, then calls `populate`, then stores the
combined vector on `worldId`. Restore does not write the populate registry.
Unload still destroys everyone in that registry.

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
anonymous unless they pass an identity spec. Restore does not call
`spawnNpc`: that helper assigns a new id (`src/world/NpcSpawn.cpp:27-29`).
Tracked identity is saved in the version-5 and version-6 actor tail
([SaveGameManager](../managers/SaveGameManager.md)).
`.cursor/rules/managers.mdc` still says EDM is storage-only; spawn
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
(`src/world/WorldGenerator.cpp:903`). Populate forwards `settlement.faction`
for merchants, guards, and villagers (`src/world/WorldPopulation.cpp:223`,
`:242`, `:256`). Wilderness Warriors pass faction 1 (`:282`). Generated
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
`std::optional<ActorIdentitySpec>` (`src/managers/EntityDataManager.cpp:924-925`,
`:1034-1035`, `:1144-1145`). Direct `createAnimal("Deer", "Adult")` stays anonymous.
Factories do not decide significance. Restore does not call `spawnMonster`
or `spawnAnimal`: those helpers assign a new id (`src/world/NpcSpawn.cpp:54-56`,
`:77-79`).

Far-band membership reads `isTrackedActor`
(`src/managers/BackgroundSimulationManager.cpp:339`). Anonymous far deer and
rabbit stay 0 Hz. A later caller may still pass an identity into
`createAnimal`.

## Capture and restore

`VoidLight::captureTrackedActors(worldId)` walks live `ActorIdentity`
owners on the main thread and fills a `TrackedActorSaveBlob`
(`src/world/WorldPopulation.cpp:404-482`). For each live tracked actor it
copies id, name, category, type ids, faction, and position. `hasNeed` is 1
and `needPressure` is the need sidecar when an entry exists; otherwise
`hasNeed` is 0. Wildlife (`Monster` / `Animal`) store
`AIManager::getPlayerCreatureScore`. A humanoid stores
`AIManager::getPlayerStanding` for that faction when a live player exists,
otherwise 0. `dead` is 0 while that slot is alive, and 1 when the slot is
still present and `!isAlive()`. After those live rows, capture appends a
`dead = 1` record from each `DeadTrackedActor` snapshot whose id is not
already in the blob. Anonymous creatures have no sidecar entry and are not
captured. Anonymous deaths are not captured. Follow targets, scarcity
goals, role-schedule bias, inventories, health, and behavior snapshots are
not captured. `TrackedActorSaveRecord` has no Follow target field.

`VoidLight::restoreTrackedActors(blob, currentWorldId, outHandles)` runs on
the main thread, once, before populate (`:484-590`). `outHandles` is
cleared, then filled. Empty `blob.worldId`, or a mismatch with
`currentWorldId`, restores nothing. A record whose Slice 13 id is already
live is skipped. Restore also skips `record.dead == 1`,
`edm.isTrackedActorDead(record.id)`, and a live `DeathRecord` with that
nonzero id. A villager with `dead == 0` and no dead-id fact still restores.
A living save of someone who later dies stays skipped because the session
dead-id fact survives `unloadWorld`. Type names come from EDM id-to-name lookups
(`getRaceName` / `getClassName`, `getMonsterTypeName` /
`getMonsterVariantName`, `getSpeciesName` / `getAnimalRoleName`). An
unknown type or subtype skips that record. Recreate uses
`createNPCWithRaceClass`, `createMonster`, or `createAnimal` with a nonzero
`ActorIdentitySpec` (`id`, name, significance 1). After the factory seeds
need and wildlife score, restore replaces: wildlife
`AIManager::restorePlayerCreatureScore`, and
`Behaviors::restoreNeedPressure` when `hasNeed == 1`. Humanoid
`relationScore` is not written onto a creature sidecar; humanoid player
relation stays Slice 16 faction standing. Behavior comes back as factory
`suggestedBehavior`. Restore recreates a tracked Pup through `createAnimal`,
which auto-registers Follow; `AIManager::assignBehavior` then
`bindKinFollow(..., true)` walks the live herd on the main thread and
recomputes the nearest same-species Adult or Alpha within 512 px. The
leader id is not in the blob. A restored villager does not gain a Follow
`lastTarget` from that rule. The next selector tick after publish applies
the live period bias. Restore recreates a living saved record that is not
skipped by the dead bit, the session dead-id fact, or a live death record.

`captureAnonymousHerds` walks live `EntityKind::NPC` animals with no
`ActorIdentity` and fills the herd list of a `WorldSaveBlob` keyed by
`worldId` (`src/world/WorldPopulation.cpp:592-628`). Dead animals are
absent. The record stores `typeId`, `subtypeId`, position, Slice 15
score, and 16 reserved zero bytes. `restoreAnonymousHerds` appends to
the caller handle buffer (`:630-662`), recreates with `createAnimal`
and no identity spec, then writes the saved score through
`AIManager::restorePlayerCreatureScore`. An empty or mismatched
`worldId` restores nothing.

Matching save-load caller order (tests now; production later):

1. `SaveGameManager::load` (6-arg) returns blobs.
2. `WorldManager::loadWorld(savedConfig)` regenerates with
   `populate = false` and keeps dead tracked ids.
3. If the world blob `worldId` is empty or does not match, skip world
   restore.
4. `WorldManager::restoreDiscovery`.
5. `HarvestRespawn::restoreWorldHarvest`.
6. `restoreTrackedActors` (clears then fills handles).
7. `restoreAnonymousHerds` (appends).
8. `populateWorldEntities(handles, true)` when the world block matches.
9. Create the player. `restorePlayerFactionStanding`. `setPlayerHandle`.

An older slot with no world block still uses `loadNewWorld` with
`populate = false` or `loadWorld` of a caller config, then
`populateWorldEntities(handles)` with `matchingWorldRestore = false`.
Anonymous animals generate.

`loadNewWorld` with the default `populate=true` then restore would
duplicate. New game keeps that default and does not restore actors.
`GamePlayState` and `LoadingState` stay unwired.
