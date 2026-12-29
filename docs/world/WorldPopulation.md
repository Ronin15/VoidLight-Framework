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
harvestables) with no populated NPCs and no registry entry. AIDemo, EventDemo,
NPC-free test fixtures, saved load (`loadWorld`), and older-slot load use it.

`WorldHarvestInit` is the sibling harvest spawn helper. Do not put
environment, stance, forage, decision, discovery, or background-tick policy
on WorldManager.

## Populate order and caps

`WorldPopulation::populate` fills in this order: settlements, wilderness
Warriors, animals, then monsters. Every `trySpawn*` refuses once
`outHandles` reaches `MAX_POPULATED_NPCS_PER_WORLD` (256)
(`src/world/WorldPopulation.cpp:107`, `:129`, `:150`). Settlements take the
shared cap first (`:216-268`). Wilderness Warriors then take
`MAX_WILDERNESS_NPCS_PER_WORLD` (32) (`include/world/WorldPopulation.hpp:21`).
Wildlife uses whatever remains of the 256, with its own caps:
`MAX_WILDERNESS_ANIMALS_PER_WORLD` (32) and
`MAX_WILDERNESS_MONSTERS_PER_WORLD` (16) (`:22-23`).

Wildlife walks the same 64-tile blocks as Warriors (`WILDERNESS_BLOCK_TILES`,
`:24`), reuses `isWalkable` (`src/world/WorldPopulation.cpp:48-50`), skips
used tiles and `isInsideAnySettlement` (`:40-42`, `:52-55`), and places one spawn per
block per category. Animals spawn on `PLAINS`, `FOREST`, and `SWAMP`
(`:164-166`). Monsters spawn on `FOREST` and `HAUNTED` (`:168-170`). No
wildlife on `OCEAN`, `MOUNTAIN`, `DESERT`, or `CELESTIAL`.

Animal kinds come from `getSpeciesIds()`, round-robin, role `"Adult"` only
(`:306`, `:337-354`). Populate does not spawn Pups. Monster kinds come from `getMonsterTypeIds()` with
`"Dragon"` and `"Boss"` dropped (`:174-176`, `:306-313`), round-robin, variant
`"Scout"` (`:392`). Scout already keeps the Boss variant out. Empty
registry skips that category. Populate does not override behavior, so
factory JSON `suggestedBehavior` stays: Adult Wander, Scout Chase. Kin-follow
does not change that Adult-only spawn set. Play birth is a later
`tickBreeding` spawn of the breeding row's pup role.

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
Birth appends through `WorldManager::appendPopulatedNpc`. Unload still
destroys everyone in that registry.

## Birth tick

`VoidLight::tickBreeding(worldId, deltaSeconds)` is the main-thread birth
caller (`src/world/WorldPopulation.cpp:701-746`). It ticks
`Behaviors::tickBreedingCooldowns`, then returns when the world is not
populated. It asks `Behaviors::tryCommitBirth` for one request and does not
copy eligibility, fed check, cooldown, pup role, season mask, or
`pupsPerBirth` ([Breeding](../ai/Breeding.md)). After that request, it
refuses when `getPopulatedNpcCount(worldId) + pupsPerBirth` exceeds
`MAX_POPULATED_NPCS_PER_WORLD` (256).

Birth calls `createAnimal`, not `spawnAnimal`, once for each
`pupsPerBirth` on the request. A tracked parent passes
`ActorIdentitySpec` with `id = 0` and tracked significance, so EDM assigns
the id. An anonymous pair omits identity. Each pup pose is the first
parent's pose. `createAnimal` registers JSON `suggestedBehavior`; Pup
Follow then binds through the existing KinFollow assign path. Breeding
does not copy bind radius, leader test, or Wander fallback.

`WorldManager::appendPopulatedNpc` appends each kept handle
(`src/managers/WorldManager.cpp:664-677`). Append fails when the `worldId`
is missing, the handle is invalid, or the registry is already 256. A failed
create or append destroys that pup, keeps already-appended pups, and stops
the litter. After at least one pup is kept, both parents receive the
request cooldown. Cap refuse happens on the same main-thread tick after
`tryCommitBirth` and before create.

A 0 Hz anonymous herd may birth. The tick does not wake Hibernated
parents. The pup stays anonymous. Anonymous Hibernated pups stay unbound
until a KinFollow clock. Populate stays Adult-only. New-game populate stays
on the load worker. Play cadence is `GamePlayState::update`
([GamePlayState](../gameStates/GamePlayState.md)).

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
Tracked identity is saved in the version-5 and later actor tail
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
(`src/world/WorldGenerator.cpp:928`). Populate forwards `settlement.faction`
for merchants, guards, and villagers (`src/world/WorldPopulation.cpp:232`,
`:251`, `:265`). Wilderness Warriors pass faction 1 (`:291`). Generated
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
`std::optional<ActorIdentitySpec>` (`src/managers/EntityDataManager.cpp:1069-1070`,
`:1179-1180`, `:1289-1290`). Direct `createAnimal("Deer", "Adult")` stays anonymous.
Factories do not decide significance. Restore does not call `spawnMonster`
or `spawnAnimal`: those helpers assign a new id (`src/world/NpcSpawn.cpp:54-56`,
`:77-79`).

Far-band membership reads `isTrackedActor`
(`src/managers/BackgroundSimulationManager.cpp:341`). Anonymous far deer and
rabbit stay 0 Hz. Birth of a tracked parent passes identity into
`createAnimal`.

## Capture and restore

`VoidLight::captureTrackedActors(worldId, out)` walks live `ActorIdentity`
owners on the main thread, clears `out.records` while keeping capacity, and
fills a `TrackedActorSaveBlob` (`src/world/WorldPopulation.cpp:413-491`). For each live tracked actor it
copies id, name, category, type ids, faction, and position. `hasNeed` is 1
and `needPressure` is the need sidecar when an entry exists; otherwise
`hasNeed` is 0. Wildlife (`Monster` / `Animal`) store
`AIManager::getPlayerCreatureScore`. A humanoid stores
`AIManager::getPlayerStanding` for that faction when a live player exists,
otherwise 0. `dead` is 0 while that slot is alive, and 1 when the slot is
still present and `!isAlive()`. `breedingCooldown` is
`Behaviors::breedingCooldownRemaining`. After those live rows, capture appends a
`dead = 1` record from each `DeadTrackedActor` snapshot whose id is not
already in the blob. Those dead snapshots leave `breedingCooldown` at 0.
Anonymous creatures have no sidecar entry and are not
captured. Anonymous deaths are not captured. Follow targets, scarcity
goals, role-schedule bias, inventories, and behavior snapshots are not
captured on the actor record. `TrackedActorSaveRecord` has no Follow target
field. Living tracked health is captured on the version-8 health tail.

`VoidLight::restoreTrackedActors(blob, currentWorldId, outHandles)` runs on
the main thread, once, before populate (`:493-600`). `outHandles` is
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
`Behaviors::restoreNeedPressure` when `hasNeed == 1`. Restore then calls
`Behaviors::restoreBreedingCooldown` with the saved remaining. Versions
`<= 8` load that remaining as 0. Humanoid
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

`captureAnonymousHerds(worldId, out)` walks live `EntityKind::NPC` animals with no
`ActorIdentity`, clears `out.herds` while keeping capacity, and fills the herd
list of a `WorldSaveBlob` keyed by `worldId`
(`src/world/WorldPopulation.cpp:602-639`). `captureWorldSave(worldId, out)`
composes that herd capture with `WorldManager::copyGenerationConfig`,
`HarvestRespawn::copyDepletedSaveRecords`, and `copyScarceAreas`
(`src/world/WorldPopulation.cpp:641-663`). If no world is loaded,
`copyGenerationConfig` fails and capture leaves `out.config` at the
default `WorldGenerationConfig`. Dead animals are
absent. The record stores `typeId`, `subtypeId`, position, Slice 15
score, and 16 reserved bytes. Capture writes breeding cooldown remaining
onto reserved bytes `0..3`. Bytes `4..15` stay 0. `herdRecordVersion`
stays 1. `restoreAnonymousHerds` appends to
the caller handle buffer (`:665-699`), recreates with `createAnimal`
and no identity spec, then writes the saved score through
`AIManager::restorePlayerCreatureScore` and restores cooldown from those
reserved bytes. Older zeros restore clear. An empty or mismatched
`worldId` restores nothing. Anonymous herds still save no inventory.
A born anonymous pup is captured on the next save if it is alive and
anonymous. Restore recreates the saved subtype, so a saved Pup herd row
returns as Pup. Matching restore skips a second anonymous generation.

`captureInventories` runs on the main thread, reuses the caller
`InventorySaveBlob`, writes `worldId` and `blockVersion` 1, and copies
the player pack plus each living tracked inventory as ordered JSON-id
slots (`src/world/WorldPopulation.cpp:828-875`). Slot order is physical
order, including empty holes. Capture reads `getInventorySlots`, resolves
each occupied handle through `ResourceTemplateManager::getResourceTemplate`,
and stores `Resource::getId()`. A missing template writes that slot empty.
Capture copies at most 20 slots and 256 records. The player pack is
copied when `playerInventoryIndex` is a valid inventory. Tracked capture
walks live `ActorIdentity` owners the same way `captureTrackedActors`
does, skips dead slots and invalid inventory indices, and copies an empty
pack as a record. Anonymous creatures, dead tracked records, and
container inventories are omitted.

`restoreTrackedInventories` runs on the main thread after
`restoreTrackedActors` (`:877-904`). Empty `blob.worldId` or a mismatch
with `currentWorldId` restores nothing. A missing or dead tracked id is
skipped. Occupied ids resolve through `getHandleById`; an unknown id
leaves that slot empty. Restore writes the slot span through
`EntityDataManager::replaceInventorySlots` on
`CharacterData::inventoryIndex`.

`restorePlayerInventory` runs on the main thread after
`Player::initializeInventory` (`:906-922`). Empty `worldId`, a mismatch,
or `hasPlayer == 0` leaves the starter seed of 100 `gold_coins` and 3
`health_potion` (`src/entities/Player.cpp:454-477`). Otherwise restore
replaces the player pack. The player inventory index comes from
`Player::getInventoryIndex()`. `getNPCInventoryIndex` rejects
`EntityKind::Player`. A `worldId` mismatch drops the inventory blob,
including the player pack. An older slot without the inventory tail
returns an empty blob, so factory `startingItems` and the player starter
seed stay.

`VoidLight::captureHealth(worldId, out)` reuses the caller blob
(`src/world/WorldPopulation.cpp:924-970`). It writes player health from
`AIManager::getPlayerHandle()` when that handle is live and health is
greater than 0, then copies living tracked actors. Dead tracked records
and anonymous herds are omitted. `restoreTrackedHealth` runs after
`restoreTrackedActors` (`:972-989`) and writes
`EntityDataManager::setCharacterHealth` for matching `worldId`. Empty
`worldId` or a mismatch restores nothing. Missing or dead ids are
skipped. `restorePlayerHealth` runs after `Player` construct (`:991-996`),
writes when `hasPlayer == 1`, and still applies on a `worldId` mismatch.

`VoidLight::captureTrackedMemories(worldId, out)` reuses the caller
`TrackedMemorySaveBlob` (`src/world/WorldPopulation.cpp:1065-1138`). It
writes `worldId` and `blockVersion` 1, clears `records` while keeping
capacity, and walks live tracked identities. Capture keeps living
`CreatureCategory::NPC` slots that have memory, and skips invalid
handles, dead slots, Monster, Animal, and missing memory. Subject keys
are `None`, `Player`, or `TrackedActor` plus the Slice 13 id. Capture
maps the live player handle to `Player`, a live `ActorIdentity.id` to
`TrackedActor`, and anything else to `None`. Overflow copies from
`getMemoryOverflow` when present. Wildlife scores stay on the actor and
herd records.

`restoreTrackedMemories` runs on the main thread after the live player
handle exists (`:1141-1203`). Empty `blob.worldId`, a mismatch with
`currentWorldId`, or an invalid `playerHandle` restores nothing. A
missing, dead, or non-NPC id is skipped. Restore rebinds subject keys
to live handles, then calls `EntityDataManager::restoreMemoryData`.
Versions 1–9 return an empty memory blob, so factory memory stays.

Matching world restore in production `GamePlayState::enter` after a saved
load, and in `world_population_tests`
(`tests/world/WorldPopulationTests.cpp:1781-1791`, wolf restore
`:2770`):

1. `SaveGameManager::loadFromSlot` (11-arg) returns blobs on the main
   thread. The load worker does not apply them.
2. `WorldManager::loadWorld(savedConfig)` regenerates with
   `populate = false` and keeps dead tracked ids. An older slot with an
   empty world `worldId` uses `loadNewWorld` with `populate = false`.
3. If the world blob `worldId` is empty or does not match, skip world
   restore. Empty or mismatched inventory or health `worldId` skips that
   restore.
4. `WorldManager::restoreDiscovery`. The owner returns false for an empty
   `worldId` and leaves the bits, or clears the bits on a mismatch. A matching
   `worldId` that still returns false fails the saved load.
5. `HarvestRespawn::restoreWorldHarvest`.
6. `restoreTrackedActors` (clears then fills handles).
7. `restoreTrackedHealth` (after those actors exist; matching `worldId`).
8. `restoreTrackedInventories` (after those actors exist).
9. `restoreAnonymousHerds` (appends).
10. `populateWorldEntities(handles, matching)` where matching is true only
    when the world blob `worldId` equals the live `worldId`.
11. Session clock restore is `GameTimeManager::restoreSessionClock`, and
    weather fact restore is `AIManager::setCurrentWeather`, only when the
    session `worldId` matches. Animals restore at the saved live pose
    before that optional clock restore.
12. After animals exist, and after that optional clock restore,
    `GamePlayState::enter` calls `Behaviors::restoreSeasonHerdHome` with
    `GameTimeManager::getSeason()` for each restored handle. A matching
    session makes that season the restored clock. An absent or mismatched
    session tail keeps the live in-process clock, and un-offset uses that
    live season. Capture still stores live `posX`/`posY` only. There is no
    herd-home save tail ([SeasonHerd](../ai/SeasonHerd.md)).
13. Stance restore is `AIManager::restoreFactionStances` when the stance
    `worldId` matches.

`GamePlayState::enter` then creates the player, calls
`initializeInventory`, restores the player pack, applies the saved place
and state, spawns the starter chest, `setPlayerHandle`, restores player
health and standing, then `restoreTrackedMemories`, then writes
`WeatherController::setCurrentWeather` and re-emits Weather after
`registerEventHandlers`.

An older slot with no world block still uses `matchingWorldRestore = false`.
Anonymous animals generate. Prefix place still applies. A mismatched
inventory `worldId` leaves the starter pack.

`loadNewWorld` with the default `populate=true` then restore would
duplicate. New game keeps that default and does not restore actors.
`GamePlayState` is the production caller. `LoadingState` generates only.
