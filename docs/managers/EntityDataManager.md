# EntityDataManager

**Code:** `include/managers/EntityDataManager.hpp`, `src/managers/EntityDataManager.cpp`

**Singleton Access:** Use `EntityDataManager::Instance()` to access the manager.

## Overview

EntityDataManager is the **central data authority** for all entity data in VoidLight-Framework. It implements a Data-Oriented Design (DoD) using Structure-of-Arrays (SoA) storage for cache-optimal performance.

### Key Features

- **Single Source of Truth**: Eliminates 4x position duplication across managers
- **Cache-Optimal Storage**: 64-byte `EntityHotData` structs fit exactly one cache line
- **Simulation Tier System**: Active/Background/Hibernated for 100K+ entity support
- **Type-Specific Data Blocks**: CharacterData, ItemData, ProjectileData, etc.
- **Lock-Free Index Access**: Safe for parallel batch processing

### Design Philosophy

EntityDataManager is a **DATA STORE**, not a processor. It owns:
- All entity transform data (position, velocity, acceleration)
- Type-specific data blocks
- Simulation tier tracking

Processing systems read from and write to EntityDataManager:
- AIManager processes Active tier behaviors
- CollisionManager processes collision detection
- BackgroundSimulationManager runs the coarse step for Background-tier creatures and far tracked individuals

## Threading Contract

One structural owner at a time (create, drain, register, getIndex, slot reuse):

- **Gameplay:** the main thread is the owner.
- **Load:** the load worker is the owner only inside LoadingState's exclusive window (`GameEngine::setGlobalPause(true)`). EventManager remains the gameplay and lifecycle bus; deferred drain stays on for `WorldLoaded`. Gameplay producers are paused so they do not enqueue onto that bus.
- **Tests** that call `WorldManager::loadNewWorld` on the test thread are the owner.
- **Workers during gameplay:** index-based hot data, non-overlapping batches, and `destroyEntity` enqueue only. Do not create, drain, or compact.
- `create*` and `processDestructionQueue` share `m_structuralMutex` so a missed pause is a lock, not a data race.
- Index-based accessors (`getHotDataByIndex`, `getTransformByIndex`) are lock-free for parallel batches with non-overlapping ranges.

Legal `processDestructionQueue` callers: `GameEngine::processBackgroundTasks` (skipped when globally paused), public `WorldManager::unloadWorld`, and `prepareForStateTransition`. `unloadWorldLocked` does not drain.

## Data Structures

### EntityHotData (64 bytes, cache-aligned)

Accessed every frame during collision detection and AI processing:

```cpp
struct EntityHotData {
    TransformData transform;        // 32 bytes: position, velocity, etc.
    float halfWidth;                // 4 bytes: Collision half-width
    float halfHeight;               // 4 bytes: Collision half-height
    EntityKind kind;                // 1 byte: Entity type
    SimulationTier tier;            // 1 byte: Active/Background/Hibernated
    uint8_t flags;                  // 1 byte: alive, dirty, pending destroy
    uint8_t reserved;               // 1 byte: padding; generation lives in m_generations
    uint32_t typeLocalIndex;        // 4 bytes: Index into type-specific array
    uint16_t collisionLayers;       // 2 bytes: Collision layer mask
    uint16_t collisionMask;         // 2 bytes: What layers to collide with
    uint8_t collisionFlags;         // 1 byte: COLLISION_ENABLED, IS_TRIGGER
    uint8_t triggerTag;             // 1 byte: TriggerTag for trigger entities
    uint8_t triggerType;            // 1 byte: TriggerType
    uint8_t _knockbackPad[9];       // 9 bytes: reserved; knockback moved to sidecar
};
static_assert(sizeof(EntityHotData) == 64, "One cache line");
```

Handle generation is tracked in `m_generations`, not in the hot cache line. Transient knockback is stored in `SparseSidecar<KnockbackData>` so only entities currently under knockback occupy dense state. Player-only faction standing is `SparseSidecar<PlayerFactionStanding>` (16 B, 16 int8 scores). Per-creature wildlife player score is `SparseSidecar<PlayerCreatureRelation>` (1 B, one `int8_t`). Breeding cooldown is `SparseSidecar<BreedingCooldownData>` (`float remaining`). `NPCMemoryData` stays 448 B. Standing dies with the player slot and is not cleared by `AIManager::resetFactionStances()`. Creature scores die with the creature slot.

### TransformData (32 bytes)

```cpp
struct TransformData {
    Vector2D position;         // Current position
    Vector2D previousPosition; // For interpolation
    Vector2D velocity;         // Current velocity
    Vector2D acceleration;     // Current acceleration
};
```

### Type-Specific Data Blocks

| Type | Data Struct | Purpose |
|------|-------------|---------|
| Player/NPC | `CharacterData` | Health, stamina, faction, AI priority |
| DroppedItem | `ItemData` | ResourceHandle, quantity, pickup timer |
| Projectile | `ProjectileData` | Owner, damage, lifetime, speed |
| Container | `ContainerData` | Inventory ID, lock level |
| Harvestable | `HarvestableData` | Yield resource, respawn time |
| AreaEffect | `AreaEffectData` | Radius, damage/tick, duration |

### PathData

Stores pathfinding state for AI entities:

```cpp
struct PathData {
    uint16_t pathLength;            // Number of waypoints (max 32)
    uint16_t navIndex;              // Current waypoint index
    float pathUpdateTimer;          // Time since last path update
    Vector2D currentWaypoint;       // Cached for fast access
    bool hasPath;                   // Quick validity check
    std::atomic<uint8_t> pathRequestPending; // Path request in flight
};
```

### BehaviorData (shared header)

Slimmed, per-entity shared state. Behavior type lives in `BehaviorConfigRef`; variant-specific state lives in per-variant archetype pools (see below):

```cpp
struct BehaviorData {
    uint8_t flags;                  // Valid, initialized
    float moveSpeed;                // Cached from CharacterData
    float separationTimer;
    Vector2D lastSepVelocity;
    float lastCrowdAnalysis;
    int cachedNearbyCount;
    Vector2D cachedClusterCenter;
    uint8_t pendingMessages[8];     // 4 {id, param} pairs
    uint8_t pendingMessageCount;
};
```

### Behavior archetype pools

Config and state for each variant live in dense per-variant vectors. A per-entity `BehaviorConfigRef` (8 bytes) names the active variant and the pool index:

```cpp
struct BehaviorConfigRef {
    BehaviorType type;              // which variant pool
    uint32_t index;                 // slot index in that pool
};

// EDM holds one pair per variant (Idle, Wander, Chase, Patrol, Flee, Follow, Guard, Attack, Forage).
// Config and state pools share the same index by invariant (AIManager commit
// uses reassignBehaviorConfig / clearBehaviorConfig as storage primitives).
std::vector<WanderBehaviorConfig> m_wanderConfigs;
std::vector<WanderStateData>      m_wanderStates;
std::vector<size_t>               m_wanderOwners;   // owner edmIndex per slot
// ... repeated for each of the 9 variants.
```

Access:
```cpp
auto ref = edm.getBehaviorConfigRef(edmIdx);
if (ref.type == BehaviorType::Wander) {
    const auto& cfg   = edm.getWanderConfig(ref.index);
    auto&       state = edm.getWanderState(ref.index);
}
```

## Simulation Tiers

| Tier | Processing | Distance | Use Case |
|------|------------|----------|----------|
| **Active** | Full AI, collision, render | Near camera | Visible entities |
| **Background** | Coarse step @ 10 Hz: need, decay, selector, straight-line move | Off-screen | Maintain world consistency |
| **Hibernated** | Tracked individuals: same coarse step ~1 Hz, staggered. Anonymous: 0 Hz, data stored | Far away | Individuals keep living; anonymous stay stored |

Tiers stay distance-only. The player stays Active. A tier cross does not re-init behavior.

```cpp
// Update tiers based on distance from player
EntityDataManager::Instance().updateSimulationTiers(playerPosition, 1500.0f, 10000.0f);

// Get indices for processing
auto activeIndices = edm.getActiveIndices();           // For AIManager
auto backgroundIndices = edm.getBackgroundIndices();   // For BackgroundSimManager
```

## Public API Reference

### Lifecycle

```cpp
static EntityDataManager& Instance();
bool init();
void clean();
void prepareForStateTransition();
[[nodiscard]] bool isInitialized() const noexcept;
```

### Entity Creation

```cpp
// Create new entities (returns handle)
// NPC factories (createNPC() is private; these auto-register JSON suggestedBehavior)
EntityHandle createNPCWithRaceClass(const Vector2D& position, const std::string& race, const std::string& charClass, Sex sex = Sex::Unknown, uint8_t factionOverride = 0xFF, const std::optional<ActorIdentitySpec>& identity = std::nullopt);
EntityHandle createMonster(const Vector2D& position, const std::string& monsterType, const std::string& variant, Sex sex = Sex::Unknown, uint8_t factionOverride = 0xFF, const std::optional<ActorIdentitySpec>& identity = std::nullopt);
EntityHandle createAnimal(const Vector2D& position, const std::string& species, const std::string& role, Sex sex = Sex::Unknown, uint8_t factionOverride = 0xFF, const std::optional<ActorIdentitySpec>& identity = std::nullopt);
EntityHandle createDroppedItem(const Vector2D& position, ResourceHandle handle, int quantity = 1, const std::string& worldId = "");
EntityHandle createContainer(const Vector2D& position, ContainerType type, uint16_t maxSlots = 20, uint8_t lockLevel = 0, const std::string& worldId = "");
EntityHandle createHarvestable(const Vector2D& position, ResourceHandle yieldResource, int yieldMin = 1, int yieldMax = 3, float respawnTime = 60.0f, const std::string& worldId = "", HarvestType harvestType = HarvestType::Gathering);
EntityHandle createProjectile(const Vector2D& position, const Vector2D& velocity, EntityHandle owner, float damage, float lifetime = 5.0f);
EntityHandle createAreaEffect(const Vector2D& position, float radius, EntityHandle owner, float damage, float duration);
EntityHandle createStaticBody(const Vector2D& position, float halfWidth, float halfHeight);
EntityHandle createTrigger(const Vector2D& position, float halfWidth, float halfHeight, TriggerTag tag, TriggerType type);
```

`createMonster` stores `monster_types.json` `defaultFaction` (`kMonsterFactionId`, 14) unless `factionOverride != 0xFF` (`src/managers/EntityDataManager.cpp:1113`). `createAnimal` stores `animal_roles.json` `defaultFaction` (`kAnimalFactionId`, 15) the same way (`:1223`). `MonsterTypeInfo::defaultFaction` and `AnimalRoleInfo::defaultFaction` initialize to those constants (`include/managers/EntityDataTypes.hpp:810`, `:907`). A missing key uses the same constant (`src/managers/EntityDataManager.cpp:5480`, `:5705`). If `monster_types.json` fails to load, the hardcoded Goblin, Skeleton, Slime, and Dragon rows use `kMonsterFactionId` (`:5500-5514`). If `animal_roles.json` fails to load, Pup, Adult, and Alpha use `kAnimalFactionId` (`:5722-5732`). The factories do not force the id. Kind stays `EntityKind::NPC`; `CreatureCategory` is `Monster` or `Animal`. `MonsterTypeInfo::hostileToPlayer` defaults true; a missing JSON key loads as true (`:5481`). `SpeciesInfo::predator` defaults false; a missing JSON key loads as false (`:5640`). `MonsterTypeInfo::hunts` defaults false; a missing JSON key loads as false (`:5482`). Fallback monster rows pass `true` (`:5500-5514`) and omit `hunts`. The factories auto-register JSON `suggestedBehavior` and store identity only when the caller passes one (`:1046-1048`, `:1156-1158`, `:1266-1268`). They do not seed the player score, inspect `predator` or `hunts`, or decide significance.

```cpp
// Entity destruction
void destroyEntity(EntityHandle handle);
void processDestructionQueue();  // GameEngine frame-end, public unloadWorld, prepareForStateTransition
```

### Entity Registration (Legacy Support)

For entities created via legacy `Entity` subclass constructors:

```cpp
EntityHandle registerPlayer(EntityID entityId, const Vector2D& position, float halfWidth = 32.0f, float halfHeight = 32.0f);
EntityHandle registerDroppedItem(EntityID entityId, const Vector2D& position, ResourceHandle handle, int quantity = 1);
void unregisterEntity(EntityID entityId);
```

### Handle Validation

```cpp
[[nodiscard]] bool isValidHandle(EntityHandle handle) const;
[[nodiscard]] size_t getIndex(EntityHandle handle) const;
[[nodiscard]] size_t findIndexByEntityId(EntityID entityId) const;
```

### Transform Access

```cpp
// By handle
TransformData& getTransform(EntityHandle handle);
const TransformData& getTransform(EntityHandle handle) const;

// By index (for batch processing - no map lookup)
TransformData& getTransformByIndex(size_t index);
const TransformData& getTransformByIndex(size_t index) const;
```

### Hot Data Access

```cpp
// By handle
EntityHotData& getHotData(EntityHandle handle);
const EntityHotData& getHotData(EntityHandle handle) const;

// By index (inlined for zero-overhead access)
EntityHotData& getHotDataByIndex(size_t index);
const EntityHotData& getHotDataByIndex(size_t index) const;

// Bulk access
std::span<const EntityHotData> getHotDataArray() const;
```

### Type-Specific Data Access

```cpp
CharacterData& getCharacterData(EntityHandle handle);
ItemData& getItemData(EntityHandle handle);
ProjectileData& getProjectileData(EntityHandle handle);
ContainerData& getContainerData(EntityHandle handle);
HarvestableData& getHarvestableData(EntityHandle handle);
AreaEffectData& getAreaEffectData(EntityHandle handle);

// By index (for batch processing)
CharacterData& getCharacterDataByIndex(size_t index);
void setCharacterHealth(EntityHandle handle, float health);
// Finite health > 0 clamps to maxHealth. Invalid handle, non-finite, or
// health <= 0 is a no-op.

// Storage write: isDepleted = true, currentRespawn = respawnTime.
// Main thread only; HarvestCommit owns validation, WRM version bump, and events.
void markHarvestableDepleted(uint32_t typeLocalIndex);

// Storage write: isDepleted = false, currentRespawn = 0.
// Main thread only; HarvestRespawn owns the timer, tile restore, and version bump.
void markHarvestableRestored(uint32_t typeLocalIndex);
```

Harvestable depletion goes through `HarvestCommit::commit` (world layer) for
both the player and AI foragers; do not write `isDepleted` from controllers or
behaviors. `HarvestRespawn` owns the respawn timer and calls
`markHarvestableRestored` when it elapses. That call is a storage write only.

### Path Data Access

```cpp
PathData& getPathData(size_t index);
const PathData& getPathData(size_t index) const;
bool hasPathData(size_t index) const noexcept;
void ensurePathData(size_t index);
void clearPathData(size_t index);

// Waypoint access (lock-free, per-entity slots)
Vector2D* getWaypointSlot(size_t index) noexcept;
void finalizePath(size_t index, uint16_t length) noexcept;
Vector2D getWaypoint(size_t entityIdx, size_t waypointIdx) const;
Vector2D getCurrentWaypoint(size_t entityIdx) const;
Vector2D getPathGoal(size_t entityIdx) const;
```

### Behavior Data Access

```cpp
BehaviorData& getBehaviorData(size_t index);
const BehaviorData& getBehaviorData(size_t index) const;
bool hasBehaviorData(size_t index) const noexcept;
void initBehaviorData(size_t index, BehaviorType type);
void clearBehaviorData(size_t index);
```

Variant-specific behavior config and state live in per-type dense pools. Use `getBehaviorConfigRef(index)` to read the active `BehaviorType` and pool index. Gameplay assignment is `AIManager::assignBehavior` / `Behaviors::switchBehavior`; `reassignBehaviorConfig` / `clearBehaviorConfig` are EDM storage primitives used on the AIManager commit path, not a public switch API. `BehaviorData` is shared cross-behavior state only.

### Knockback Sidecar

```cpp
KnockbackData& applyKnockback(size_t edmIdx);
KnockbackData* getKnockback(size_t edmIdx) noexcept;
bool hasKnockback(size_t edmIdx) const noexcept;
void clearKnockback(size_t edmIdx) noexcept;
size_t knockbackActiveCount() const noexcept;
SparseSidecar<KnockbackData>& knockbackSidecar() noexcept;
```

`EventManager` applies knockback when processing `DamageEvent`. `AIManager` and player movement consume and decay it during update. Expired entries are cleared on the main thread after worker batches join.

### NPC Need Sidecar

```cpp
NpcNeedData& ensureNpcNeed(size_t edmIndex);          // main thread; lazy apply()
void removeNpcNeed(size_t edmIndex);                  // main thread, outside AI batches
bool hasNpcNeed(size_t edmIndex) const noexcept;
float getNpcNeedPressure(size_t edmIndex) const noexcept;  // 0 when absent
void setNpcNeedPressure(size_t edmIndex, float pressure);  // clamps to [0, 1]
SparseSidecar<NpcNeedData>& npcNeedSidecar() noexcept;
```

### Breeding Cooldown Sidecar

```cpp
BreedingCooldownData& ensureBreedingCooldown(size_t edmIndex);
void removeBreedingCooldown(size_t edmIndex);
bool hasBreedingCooldown(size_t edmIndex) const noexcept;
float getBreedingCooldownRemaining(size_t edmIndex) const noexcept;  // 0 when absent
SparseSidecar<BreedingCooldownData>& breedingCooldownSidecar() noexcept;
```

Storage only. `BreedingCooldownData` is one `float remaining` (`include/managers/EntityDataTypes.hpp:128-130`). Present means this entity is cooling. Absent means clear. Eligibility, duration, tick, and restore policy live in `Behaviors::` (`docs/ai/Breeding.md`). The sidecar grows with `m_hotData`, `removeAllFor` on slot free, and resets on `prepareForStateTransition()` / `clean()` through `clearAllEntityStorage` (`src/managers/EntityDataManager.cpp:483-488`, `:588`, `:640`, `:679`, `:720`, `:746`). Slot reuse starts with no entry.

### Actor Identity Sidecar

```cpp
void storeActorIdentity(size_t edmIndex, const ActorIdentitySpec& spec);
void removeActorIdentity(size_t edmIndex);
bool hasActorIdentity(size_t edmIndex) const noexcept;
const ActorIdentity* getActorIdentity(size_t edmIndex) const noexcept;
SparseSidecar<ActorIdentity>& actorIdentitySidecar() noexcept;
bool isTrackedActor(size_t edmIndex) const noexcept;
std::span<const size_t> getHibernatedIndices() const;
```

`ActorIdentity` is an EDM sparse sidecar (`SparseSidecar<ActorIdentity>`), 40
bytes: `id`, `significance`, `nameLength`, pad, and a 32-byte name. Present
sidecar entry means the creature is an individual. Absent means anonymous.
`id` is independent of the slot index and of `EntityHandle.id`. `id` 0 on
store assigns `m_nextActorId` (starts at 1). A nonzero id is stored for
restore paths. Significance `1` is tracked (`isTrackedActor`). Significance
other than 1 and a live duplicate id are rejected. A nonzero restore id is
stored and advances `m_nextActorId` to at least `assignedId + 1`
(`src/managers/EntityDataManager.cpp:3987-4002`). Slice 20 saves tracked
identity in the version-5 and later actor tail; capture reads this sidecar, and
restore passes the saved spec into the factories
([World Population](../world/WorldPopulation.md),
[SaveGameManager](SaveGameManager.md)). `createNPCWithRaceClass`,
`createMonster`, and `createAnimal` store a record only when the caller
passes `std::optional<ActorIdentitySpec>`. `spawnNpc` writes tracked
identity after create. `spawnMonster` writes tracked identity for every
monster. `spawnAnimal` writes tracked identity only for predators. The
sidecar drops on `freeSlot`, `prepareForStateTransition()`, and `clean()`.
Slot reuse does not inherit the previous actor id. `getHibernatedIndices()`
mirrors `getBackgroundIndices()`.

Id-to-name lookups are storage only. Each returns the registry name, or an
empty `string_view` when the id is out of range or the slot is empty
(`src/managers/EntityDataManager.cpp:1261-1300`):

```cpp
std::string_view getRaceName(uint32_t id) const;
std::string_view getClassName(uint32_t id) const;
std::string_view getMonsterTypeName(uint32_t id) const;
std::string_view getMonsterVariantName(uint32_t id) const;
std::string_view getSpeciesName(uint32_t id) const;
std::string_view getAnimalRoleName(uint32_t id) const;
```

Restore uses those names to call the factories. EDM does not apply restore.

### Death facts

EDM stores two death facts and decides neither hunger nor restore policy.
`DeathRecord` is the short-lived hunt/read fact. `DeadTrackedActor` is the
session skip snapshot for a tracked id. Neither is an entity, a harvestable,
or a field on `EntityHotData`.

```cpp
inline constexpr float DEATH_RECORD_LIFETIME_SECONDS = 30.0f;

struct DeathRecord {
    uint32_t id{0};          // ActorIdentity::id, or 0 if anonymous
    uint8_t category{0};
    uint8_t typeId{0};
    uint8_t consumed{0};
    float posX{0.0f};
    float posY{0.0f};
    float time{0.0f};        // GameTimeManager::getTotalGameTimeSeconds()
};

struct DeadTrackedActor {
    uint32_t id{0};
    uint8_t nameLength{0};
    std::array<char, 32> name{};
    uint8_t category{0};
    uint8_t typeId{0};
    uint8_t subtypeId{0};
    uint8_t faction{0};
    float posX{0.0f};
    float posY{0.0f};
};
```

```cpp
void recordNpcDeath(size_t edmIndex, float gameTime);
void tickDeathRecords(float gameTime);
void clearDeathRecords();
void consumeDeathRecord(size_t recordIndex);
[[nodiscard]] std::span<const DeathRecord> deathRecords() const noexcept;
[[nodiscard]] bool isTrackedActorDead(uint32_t id) const noexcept;
[[nodiscard]] std::span<const DeadTrackedActor> deadTrackedActors() const noexcept;
void clearDeadTrackedActors();
```

`recordNpcDeath` is main thread. It reads identity, category, type, subtype,
faction, name, and position from the live NPC slot, writes one `DeathRecord`,
and, when that slot is a tracked actor with a nonzero id that is not already
in the dead-id list, appends a `DeadTrackedActor` snapshot. An anonymous
victim writes `id == 0` and does not gain a dead-id entry. A non-NPC index
is a no-op. `EventManager::commitPreparedCombatEvent` is the writer, on
lethal NPC combat after `FLAG_ALIVE` is cleared and before queued destroy
([EventManager](../events/EventManager.md)). Player death writes no record.
Unload destroy and `clearPopulatedNpcs` write no death.

Hunt records expire when `gameTime - record.time >= 30`. `tickDeathRecords`
is main thread and idempotent. `AIManager::update` and
`BackgroundSimulationManager::update` call it at entry
([AIManager](../ai/AIManager.md),
[BackgroundSimulationManager](BackgroundSimulationManager.md)). Consume
sets `consumed = 1` and erases that record. Public
`WorldManager::unloadWorld` calls `clearDeathRecords()` after
`processDestructionQueue` ([WorldManager](WorldManager.md)).
`prepareForStateTransition()` and `clean()` clear hunt records with entity
storage.

`DeadTrackedActor` survives hunt-record expiry and `unloadWorld`, so restore
can still skip a living save after the hunt record is gone. Lookup by id is
a linear scan; `id == 0` is not dead. Dead-id facts clear with actor-id
reset in `clearAllEntityStorage` (`m_nextActorId = 1`) and in `clean()`.
`WorldManager::loadNewWorld` with `populate = true` calls
`clearDeadTrackedActors()` after the world is current. Restore tests use
`populate = false` and keep the set. EDM does not drop hunger, skip restore,
or spawn loot.

### Restock facts

EDM stores short-lived restock pending records and the play-session
recording gate. It does not match a merchant, read restock rows, or move
inventory. `RestockController` drains and applies that policy
([RestockController](../controllers/RestockController.md)).

```cpp
struct RestockPending {
    EntityHandle forager{};
    VoidLight::ResourceHandle resource{};
    int quantity{0};
};
```

```cpp
void setRestockRecordingEnabled(bool enabled);
[[nodiscard]] bool restockRecordingEnabled() const noexcept;
void appendRestockPending(EntityHandle forager,
    VoidLight::ResourceHandle resource,
    int quantity);
void copyRestockPending(std::vector<RestockPending>& out) const;
void clearRestockPending();
```

`init()` `reserve(64)`s `m_restockPending` and leaves recording disabled.
`appendRestockPending` is a no-op when recording is off, the forager handle
is invalid, or quantity is not positive. Otherwise it `push_back`s one
record. `copyRestockPending` clears `out` and copies. `clearRestockPending`
`clear()`s and keeps capacity. All of these APIs are main thread.

`AIManager::commitQueuedHarvests` appends after a successful `addToInventory`
([AIManager](../ai/AIManager.md)). `GamePlayState::enter` enables recording;
both `exit` paths disable it and clear leftovers
([GamePlayState](../gameStates/GamePlayState.md)). `clearAllEntityStorage`
clears the queue and disables recording, so `prepareForStateTransition()`
and `clean()` drop leftover facts with entity storage.
`AIManager::prepareForStateTransition()` and `clean()` also call
`clearRestockPending()`.

### Creature composition registries

`init()` loads the race, class, monster type, monster variant, species, and animal-role registries. Each `initialize*` clears that registry and its name/id maps before it loads JSON or writes fallbacks. `clean()` clears the same registries and maps. `prepareForStateTransition()` clears entity storage and keeps the registries, so populate and restore still resolve type names after a state change. Re-init without that clear would append names and wrap `uint8_t` ids.

`NpcNeedData` (36 bytes: `pressure`, `retryCooldown`, `home`, `leashRadius`,
`failCount`, `returnBehavior`, `scarcityGoal`, `scarcityGoalActive`,
`scarcityGoalHeld`) is survival-need storage for eligible creatures.
Storage only: eligibility, seed, growth, threshold, forage vs hunt motive,
prey test, pressure reset, and scarcity relocation live in the need module
(`Behaviors::` in `include/ai/CreatureNeed.hpp`). `seedNeed` writes
`home`/`leashRadius` once when the entry is created and zeros the scarcity
goal fields. `scarcityGoal`, `scarcityGoalActive`, and `scarcityGoalHeld`
are runtime only: not saved, written by the need module. `restoreNeedPressure`
still writes `pressure` only. Entries are created on the main thread by
`Behaviors::syncNeedForRole` (civilian Idle/Wander default-config roles,
predator animals, and `hunts` monsters) and `initForage`. A missing JSON `hunts` key loads as false. An opted-in `hunts` monster gains an entry on assign. Civilian entries are removed on the
main thread when a civilian is reassigned to a role that has no need (preset,
explicit config, or non-civilian role). Hunter entries survive later role
assigns. `createMonster` and `createAnimal` still only create and call
`registerEntity`; they do not inspect `predator` or `hunts`. Workers never
create or remove entries. A worker may mutate only its own entity's entry via
`SparseSidecar::get()` (passed as `BehaviorContext::needs`). The sidecar's
reset hooks clear it on slot reuse, destroy, `prepareForStateTransition()`,
and `clean()`.

### Player Faction Standing Sidecar

```cpp
int8_t getPlayerFactionStanding(size_t edmIndex, uint8_t faction) const; // 0 if missing/oob
void addPlayerFactionStanding(size_t edmIndex, uint8_t faction, int8_t delta); // clamp; lazy apply()
void replacePlayerFactionStanding(size_t edmIndex,
    const std::array<int8_t, PlayerFactionStanding::FACTION_COUNT>& scores);
```

Storage only; the source of truth for humanoid NPC-faction relations toward the player. `replacePlayerFactionStanding` bounds-checks the index, `apply()`s the sidecar, and copies 16 scores. It does not clamp and does not apply relation policy (`src/managers/EntityDataManager.cpp:3779`). Incident deltas, clamp, worldId match, and the derived Hostile/Neutral/Allied relation live on `AIManager` (main thread), including `restorePlayerFactionStanding`. Types header does not include AIManager. Cleared on slot destroy, reuse, `prepareForStateTransition()`, and `clean()`.

The player has no faction: `registerPlayer` sets `CharacterData::faction = CharacterData::NO_FACTION` (0xFF), and `setFaction` rejects `EntityKind::Player` with a warning. (The factory `factionOverride = 0xFF` "no override" parameter is unrelated.)

### Player Creature Relation Sidecar

```cpp
bool hasPlayerCreatureRelation(size_t edmIndex) const noexcept;
const PlayerCreatureRelation* getPlayerCreatureRelation(size_t edmIndex) const noexcept;
PlayerCreatureRelation& applyPlayerCreatureRelation(size_t edmIndex);
SparseSidecar<PlayerCreatureRelation>& playerCreatureRelationSidecar() noexcept;
```

Storage only. `PlayerCreatureRelation` is one `int8_t score` (`include/managers/EntityDataTypes.hpp:237-239`). Present means this Monster or Animal has a live player score. Humanoids have no entry. Named and anonymous wildlife use the same sidecar, keyed by the creature EDM index. Seed, clamp, thresholds, and incident deltas are `AIManager` policy. The sidecar grows with `m_hotData`, `removeAllFor` on slot free, and resets on `prepareForStateTransition()` / `clean()` (`src/managers/EntityDataManager.cpp:371-375`, `:497`, `:536`). Slot reuse starts with no entry until the next seed.

### Behavior Role Fields (Slice 7)

`CharacterData::behaviorType` and `CharacterData::homeRole` are written by `AIManager` only: both on every `assignBehavior` path, and `behaviorType` again on each transition commit. Production dispatch still reads the current type from `BehaviorConfig.type`. `homeRole` is the assign-time role (not the live type). The assign-time home config snapshot lives on `AIManager::EntityStorage::homeConfigs` (`AIManager::getHomeConfig`); the snapshot is written on both `assignBehavior` overloads and is not cleared by transition commit. `Behaviors::selectBehaviorIfNeeded` and `Behaviors::restoreHomeRole` ask `RoleSchedule` for the period bias. That owner returns assign-time `homeRole` when no table applies.

### Class schedule storage (Slice 23)

`ClassInfo` stores authored `hasSchedule`, `scheduleByPeriod[4]`, `hasWeatherColumn`, and `scheduleByWeather[8]`. Missing table leaves `hasSchedule` false. Missing weather keys leave `hasWeatherColumn` false. The class JSON loader writes those slots. EDM does not pick a bias. Schedule and shelter policy live in `Behaviors::` (`docs/ai/BehaviorModes.md`).

### Animal-role season storage (Slice 32)

`AnimalRoleInfo` stores authored `hasSeasonRow` and `seasonHomeOffset[4]` (Spring=0 .. Winter=3). A missing `"seasonHome"` object leaves `hasSeasonRow` false. A present object sets `hasSeasonRow`. Missing season keys leave that slot `(0,0)`. The animal-role JSON loader writes those slots (`src/managers/EntityDataManager.cpp:201-226`, `:5729`). Fallback Pup, Adult, and Alpha rows leave `hasSeasonRow` false (`:5745-5755`). EDM does not pick a herd home. Herd home and wander bias live in `Behaviors::` (`docs/ai/SeasonHerd.md`).

### Species breeding storage (Slice 34)

`SpeciesInfo` stores authored `hasBreedingRow`, parent role names, pup role, pair radius, cooldown seconds, pups-per-birth, optional season mask, and optional fed max (`include/managers/EntityDataTypes.hpp:873-884`). A missing `"breeding"` object leaves `hasBreedingRow` false. The species JSON loader writes those fields (`src/managers/EntityDataManager.cpp:128-198`, `:5664`). It uses `VoidLight::isFiniteFloat` on authored breeding numbers: `pairRadius` finite and `> 0` else `512`; `cooldownSeconds` finite and `>= 0` else `180`; `pupsPerBirth` in `1..255` else `1`; `fedPressureMax` finite then clamped to `[0, 1]`, with a missing or non-finite key leaving `hasBreedingFedMax` false. Fallback species rows leave `hasBreedingRow` false (`:5677-5696`). EDM does not decide eligibility, fed, cooldown, or birth. Breeding policy lives in `Behaviors::` (`docs/ai/Breeding.md`).

### NPC Collision Grouping

```cpp
void setNpcCollisionAsEnemy(size_t index, bool asEnemy);
```

Storage setter. Does not consult faction id. `asEnemy` uses the existing Enemy vs Default layer/mask branches. Out-of-range index is a no-op. Create NPC/monster/animal defaults to not-Enemy. `setFaction` writes the id only. `AIManager` then syncs collision: humanoid `Layer_Enemy` follows the faction's standing-derived relation toward the player; Monster and Animal `Layer_Enemy` follows that creature's `PlayerCreatureRelation` score.

### Inventory Data

```cpp
uint32_t createInventory(uint16_t maxSlots, bool worldTracked = false);
bool initNPCAsMerchant(EntityHandle handle, uint16_t maxSlots = 20);
uint32_t getNPCInventoryIndex(EntityHandle handle) const;
bool addToInventory(uint32_t inventoryIndex, ResourceHandle handle, int quantity);
bool canAddToInventory(uint32_t inventoryIndex, ResourceHandle handle, int quantity) const;
bool removeFromInventory(uint32_t inventoryIndex, ResourceHandle handle, int quantity);
int getInventoryQuantity(uint32_t inventoryIndex, ResourceHandle handle) const;
std::unordered_map<ResourceHandle, int> getInventoryResources(uint32_t inventoryIndex) const;
InventorySlotData getInventorySlot(uint32_t inventoryIndex, size_t slotIndex) const;
size_t getInventorySlots(uint32_t inventoryIndex, std::span<InventorySlotData> outSlots) const;
bool swapInventorySlots(uint32_t inventoryIndex, size_t sourceSlot, size_t targetSlot);
bool replaceInventorySlots(uint32_t inventoryIndex, std::span<const InventorySlotData> slots);
```

Inventories are EDM-backed data, not legacy entity-owned inventory components. Containers auto-create inventories, merchants use EDM inventory indices, and world-tracked inventories register aggregate data with `WorldResourceManager`.

Inventory APIs are split by use case:

- `getInventoryResources(...)` returns aggregate quantities by `ResourceHandle` for world/resource/social systems that do not care about layout.
- `getInventorySlot(...)` and `getInventorySlots(...)` expose ordered physical slot contents. Prefer the span-based bulk read for UI refreshes so callers take one inventory lock and reuse caller-owned storage.
- `canAddToInventory(...)` is a non-mutating query that returns exactly what `addToInventory(...)` would return now. Both share the private `inventoryAddCapacityLocked` capacity rule: all inline slots count regardless of `maxSlots` (see `docs/review-non-issues.md`), overflow slots are read with `find()`. AI harvest commits use it as the capacity oracle before depletion. Inventory consumption (`Behaviors::consumeForHarvest`) calls the existing add, remove, quantity, slot, and `swapInventorySlots` APIs on the main thread; EDM does not choose what to shed and does not grow `NpcNeedData`.
- `swapInventorySlots(...)` is a storage primitive only. It validates the inventory and slot indices, works across inline and overflow slots, preserves `usedSlots`, and marks the inventory dirty only when slot contents actually change.
- `replaceInventorySlots(...)` is the ordered restore write. Main thread. It fails on an invalid index, an empty span, or `slots.size() > maxSlots`. It clears every physical slot, writes `slots[i]` into physical slot `i`, leaves the remaining slots empty when the span is shorter than `maxSlots`, recomputes `usedSlots`, and marks the inventory dirty. It does not stack, does not call `addToInventory`, and does not change `maxSlots` or world-tracked registration. Occupied slots keep the given handle and quantity. Restore writes saved slots through this API after the actor exists ([World Population](../world/WorldPopulation.md)). The version-7 inventory tail is in [SaveGameManager](SaveGameManager.md).

Drag/drop, player policy, hotbar assignment, and UI feedback belong in `InventoryController`, not EDM.

### Simulation Tier Management

```cpp
void setSimulationTier(EntityHandle handle, SimulationTier tier);
void updateSimulationTiers(const Vector2D& referencePoint, float activeRadius = 1500.0f, float backgroundRadius = 10000.0f);

// Get indices by tier
std::span<const size_t> getActiveIndices() const;
std::span<const size_t> getBackgroundIndices() const;
std::span<const size_t> getHibernatedIndices() const;
std::span<const size_t> getActiveIndicesWithCollision() const;
std::span<const size_t> getTriggerDetectionIndices() const;
std::span<const size_t> getIndicesByKind(EntityKind kind) const;
```

### Active Indices API

The `getActiveIndices()` family of methods returns pre-computed lists of entity indices filtered by simulation tier and other criteria. These lists are updated by `updateSimulationTiers()` and enable efficient batch processing.

#### Why Use Active Indices?

Instead of iterating all entities and checking tier/kind per-entity:

```cpp
// SLOW: Check every entity, filter at runtime
for (size_t i = 0; i < edm.getEntityCount(); ++i) {
    const auto& hot = edm.getHotDataByIndex(i);
    if (hot.tier != SimulationTier::Active) continue;  // Branching per entity
    if (hot.kind != EntityKind::NPC) continue;
    processEntity(i);
}

// FAST: Use pre-filtered index list
for (size_t edmIndex : edm.getActiveIndices()) {
    // All indices are guaranteed Active tier
    processEntity(edmIndex);
}
```

#### Available Index Lists

| Method | Returns | Use Case |
|--------|---------|----------|
| `getActiveIndices()` | All Active tier entities | AIManager batch processing |
| `getBackgroundIndices()` | All Background tier entities | BackgroundSimulationManager |
| `getHibernatedIndices()` | All Hibernated tier entities | BackgroundSimulationManager far band |
| `getActiveIndicesWithCollision()` | Active entities with collision enabled | CollisionManager |
| `getTriggerDetectionIndices()` | Entities that detect triggers | Trigger overlap checks |
| `getIndicesByKind(kind)` | All entities of specific EntityKind | Type-specific processing |

#### Tier Update Frequency

Tier assignments are recalculated periodically (not every frame) for performance:

```cpp
// In BackgroundSimulationManager::update() (the only production caller)
// TIER_UPDATE_INTERVAL = 120 frames (~2 seconds at 60Hz), or sooner when invalidateTiers() marks tiers dirty
if (m_framesSinceTierUpdate++ >= TIER_UPDATE_INTERVAL) {
    edm.updateSimulationTiers(playerPosition, activeRadius, backgroundRadius);
    m_framesSinceTierUpdate = 0;
}
```

#### Batch Processing Pattern

```cpp
void AIManager::update(float dt)
{
    auto& edm = EntityDataManager::Instance();

    m_activeIndicesBuffer.assign(
        edm.getActiveIndices().begin(), edm.getActiveIndices().end());

    auto decision = WorkerBudgetManager::Instance().shouldUseThreading(
        SystemType::AI, m_activeIndicesBuffer.size());

    auto [batchCount, batchSize] = WorkerBudgetManager::Instance()
        .getBatchStrategy(SystemType::AI, m_activeIndicesBuffer.size(), workers);

    for (size_t batch = 0; batch < batchCount; ++batch)
    {
        size_t start = batch * batchSize;
        size_t end = std::min(start + batchSize, m_activeIndicesBuffer.size());

        threadSystem.enqueueTask([this, start, end, dt] {
            processBatch(dt, start, end);
        });
    }
}
```

`AIManager::processBatch(...)` reads EDM indices from `m_activeIndicesBuffer`.
The fused per-entity loop then builds a `BehaviorContext`, switches on the
entity's `BehaviorConfigRef::type`, calls the typed behavior executor with the
matching dense config/state pool entries, accumulates movement, and consumes
knockback sidecar state. Structural outputs such as behavior transitions,
ranged attacks, and equipment fallback requests go through `AICommandBus` and
are committed after worker batches join.

### Queries

```cpp
void queryEntitiesInRadius(const Vector2D& center, float radius, std::vector<EntityHandle>& outHandles, EntityKind kindFilter = EntityKind::COUNT) const;
size_t getEntityCount() const noexcept;
size_t getEntityCount(EntityKind kind) const noexcept;
size_t getEntityCount(SimulationTier tier) const noexcept;
EntityID getEntityId(size_t index) const;
EntityHandle getHandle(size_t index) const;
```

## Usage Examples

### Creating Entities

```cpp
auto& edm = EntityDataManager::Instance();

// Create NPC (race/class factory; auto-registers JSON suggestedBehavior)
EntityHandle npc = edm.createNPCWithRaceClass(Vector2D(100, 200), "Human", "Guard");

// Access data
auto& transform = edm.getTransform(npc);
transform.velocity = Vector2D(50, 0);

auto& character = edm.getCharacterData(npc);
character.health = 80.0f;
character.faction = 1;  // Faction id; agro is AIManager stance; collision grouping follows player relation
```

### Batch Processing (AI/Collision)

```cpp
void AIManager::processBatch(float dt, size_t start, size_t end)
{
    auto& edm = EntityDataManager::Instance();

    for (size_t i = start; i < end; ++i)
    {
        size_t edmIndex = m_activeIndicesBuffer[i];

        // Direct index access - no map lookups
        EntityHotData& hot = edm.getHotDataByIndex(edmIndex);
        if (!hot.isAlive() || hot.kind != EntityKind::NPC) continue;

        BehaviorData& behavior = edm.getBehaviorData(edmIndex);
        BehaviorConfigRef ref = edm.getBehaviorConfigRef(edmIndex);

        switch (ref.type) {
        case BehaviorType::Wander:
            Behaviors::executeWander(ctx,
                edm.getWanderConfig(ref.index),
                edm.getWanderState(ref.index));
            break;
        default:
            break;
        }
    }
}
```

### Tier-Based Processing

```cpp
// GameEngine::update() manager slots (main thread, sequential)
mp_aiManager->update(deltaTime);         // Active tier
mp_collisionManager->update(deltaTime);  // Active tier with collision

// BackgroundSimulationManager runs the 10 Hz middle-band coarse step, the
// ~1 Hz far tracked band, and the periodic tier recalculation: it calls
// edm.updateSimulationTiers(referencePoint, activeRadius, backgroundRadius)
mp_backgroundSimManager->update(mp_aiManager->getPlayerPosition(), deltaTime);
```

## Performance Characteristics

| Operation | Complexity | Notes |
|-----------|------------|-------|
| `getHotDataByIndex()` | O(1) | Inlined, zero overhead |
| `getTransformByIndex()` | O(1) | Inlined, zero overhead |
| `getIndex(handle)` | O(1) | Map lookup (main thread only) |
| `createNPCWithRaceClass()` | O(1) amortized | May grow vectors |
| `destroyEntity()` | O(1) | Queued, processed end of frame |
| `updateSimulationTiers()` | O(n) | Called periodically, not every frame |

### Memory Layout

- **Dynamic entities**: Contiguous in `m_hotData` (~5MB for 10K entities)
- **Static entities**: Separate `m_staticHotData` (never tiered)
- **Type-specific data**: Indexed by `typeLocalIndex` in hot data

## Related Documentation

- **[EntityHandle](../entities/EntityHandle.md)** - Lightweight entity references
- **[BackgroundSimulationManager](BackgroundSimulationManager.md)** - Off-screen entity processing
- **[AIManager](../ai/AIManager.md)** - AI behavior processing
- **[CollisionManager](CollisionManager.md)** - Collision detection
