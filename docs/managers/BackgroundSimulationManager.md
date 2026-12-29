# BackgroundSimulationManager

**Code:** `include/managers/BackgroundSimulationManager.hpp`, `src/managers/BackgroundSimulationManager.cpp`

**Singleton Access:** Use `BackgroundSimulationManager::Instance()` to access the manager.

## Overview

BackgroundSimulationManager owns one coarse step at two rates. The middle band runs every creature in the Background ring at 10 Hz, staggered across frames like far tracked. Each middle visit uses 0.1 s. A `dt=0.1` call still completes one wave. The far band runs tracked individuals at about 1 Hz, staggered. Anonymous hibernated creatures stay at 0 Hz. `update` calls `EntityDataManager::tickDeathRecords` with `GameTimeManager::getTotalGameTimeSeconds()` at entry, after the init/pause/shutdown guard.

### Processing by Tier

| Tier | Manager | Update Rate | Features |
|------|---------|-------------|----------|
| **Active** | AIManager, CollisionManager | 60 Hz | Full AI, collision, rendering |
| **Background** | BackgroundSimulationManager | 10 Hz | Coarse step: need, decay, selector, straight-line move, published village travel; encounters after joins; no execute*, collision, or path |
| **Hibernated** | BackgroundSimulationManager | ~1 Hz if tracked, else 0 Hz | Same coarse step for significance 1; anonymous stay stored |

## Simulation Tier Details

### Active Tier

Entities in the Active tier receive full simulation:
- **AI Processing**: Full behavior execution via AIManager
- **Collision Detection**: Participates in CollisionManager narrowphase
- **Rendering**: Visible on screen
- **Update Rate**: Every frame (60 Hz)

**When to use**: Entities near the player/camera that need full gameplay interaction.

### Background Tier

Entities in the Background tier receive reduced simulation:
- **Previous position**: Every alive Background NPC stores `previousPosition` before the branch.
- **Patrol**: Only when `BehaviorConfigRef::type` is `Patrol`. Dwell uses `applyCautionScale(waypointCooldown, cautionScale)` (default 0.75 s). Travel is direct toward `patrolTargets[currentPatrolIndex % 4]` at `moveSpeed * moveSpeedScale`, where `moveSpeed` is `behaviorData.moveSpeed`, or `CharacterData::moveSpeed` when behavior move speed is 0. No pathfinding, no teleport, and travel does not apply the 0.98 velocity decay.
- **Decay**: Every coarse-stepped NPC with valid memory calls `edm.updateEmotionalDecay`.
- **Fear contagion**: When AI caches are ready, the main thread publishes `publishFearContagionSnapshot` and `publishCoarseVisitSources` before each `processIndexList`. After decay, a registered NPC with valid memory pulls allied fear with `Behaviors::applyFearContagion` using that step's `dt`. Pull uses `walkAlliedInRadius` and does not require faction-index emit order. Workers read the snapshot and write only their own fear. After each join, `Behaviors::pushFearContagionToHibernated` may thread gather through `ThreadSystem`. Gather does not learn, reset, or hill-climb `SystemType::BackgroundSim`; BSM visits keep exclusive ownership of that budget state. The main thread then writes in source order, skips tracked actors and this step's stamped sources, and still writes anonymous Hibernated receivers in radius without waking them. Far visits use `FAR_INTERVAL_SECONDS`.
- **Selector**: When AIManager is initialized, caches are published, the entity is registered, and memory is valid, each coarse step runs `tickSelectorCooldown` and `selectBehaviorIfNeeded` (no 8-way stagger). The home target is the scheduled bias for the published snapshot period. Scarcity travel still sits above that bias.
- **Forage**: `Behaviors::advanceCoarseForage` searches, walks straight-line, harvests, and enqueues. No path request. Finished forage commits on the main thread at the end of `update` through `AIManager::commitQueuedHarvests()` and `HarvestCommit`. A capacity miss on that commit calls `Behaviors::consumeForHarvest` on the main thread, same as Active. After a successful add, that same commit appends the EDM restock fact when play recording is enabled ([AIManager](../ai/AIManager.md)). Far and near forage share that write. BSM does not include `RestockController` and does not move restock inventory. Workers enqueue only. Far tracked Hibernated uses this commit; anonymous far stays 0 Hz.
- **Other behaviors**: Straight-line toward the behavior goal (patrol point, guard post, idle origin, wander home, chase/attack last known target, flee away from a valid threat). Chase, Attack, and Flee hold velocity at zero when that last known or threat is missing. Follow calls `Behaviors::tryCoarseKinFollowGoal`. An eligible pup walks the follow-distance offset from the live leader and does not request a path. No leader, or a non-eligible Follow, holds velocity at zero. After hunt close, scarcity, and shelter, coarse Guard, Idle, and Wander ask `Behaviors::tryCoarseSeasonHerdGoal`. On true the visit `integrateToward`s that live seasonal home with `SEASON_HERD_ARRIVAL_RADIUS` and does not request a path. On false, Guard keeps `assignedPosition`, Idle keeps `originalPosition`, and Wander keeps the civilian `need.home` path or coast. Civilian Wander with a need entry walks to `need.home` only when `Behaviors::coarseWanderUsesNeedHome` is true. That helper is false while `need.home` is in a published scarce area, including after arrival. A hunter Wander coasts unless hunt close is live. None coasts at 0.98. SeasonHerd policy: [SeasonHerd](../ai/SeasonHerd.md).
- **Need**: Every coarse-stepped NPC with an `NpcNeedData` entry calls `Behaviors::tickNeed`. After the coarse selector, `Behaviors::tryCoarseHuntClose` walks a hunt-ready visitor toward published live prey, or toward a fresh prey death when no live prey won, only while hunger owns the motive: the creature is still on its assign-time home role, or already Attack. Flee and Chase keep their own movement. Live Hostile combat and flee scores that tie or beat hunt `1.0` also skip the close. If already Attack and hunger still owns, the visit binds `hasTarget` / `lastTargetPosition` so the existing Attack move can close. Workers may read death records during that visit. They do not tick, clear, or consume those records. After hunt close, `Behaviors::tryCoarseScarcityTravel` refreshes the scarcity goal and, when scarcity owns the motive, `integrateToward` that goal. When scarcity travel returns false, `Behaviors::tryCoarseShelterTravel` may write the nearest published settlement center; the visit `integrateToward`s that goal. No path request. Combat, flee, and hunger still win. Scarcity travel still sits above the scheduled home bias, including shelter. After that switch, Idle asks SeasonHerd, then walks `originalPosition` when SeasonHerd does not own. After `processIndexList` joins, the main thread walks the same visit indices and calls `Behaviors::tryConsumeFreshPreyDeath` for each `huntReady` visitor with a need entry, when hunt records exist. Middle visits consume after `processMiddleBand`; far visits consume after `processFarTracked`.

- **Clamp**: Any integrated move, including forage travel, clamps to the pathfinder grid extents when `PathfinderManager` is initialized and the grid is positive, otherwise 32000×32000.
- **Encounters**: After both middle and far joins, the main thread resolves encounters from this update's visit lists using live post-move positions. Collect runs only when AI caches were published this update. A living NPC visitor initiates when `Behaviors::visitorMayCoarseEncounter` is true: Hostile row, or a non-hunter creature-hostile vs player, or `huntReady`. Collect walks `AIManager::walkLiveNpcInRadius` at `HOSTILE_ENGAGE_RANGE` (250 px, inclusive, not detection-scaled). The partner is the nearest other living `EntityKind::NPC` in that range that is not Active, when either directed faction cell is Hostile, or when `Behaviors::isCoarseNeedEncounter` is true (initiator hunt-ready and partner prey), or when the initiator is not a hunter, the creature-hostile bit is true, and the partner is `CreatureCategory::Animal`. A sated wolf does not fight a deer through the player-score branch. The player is never a partner. A 0 Hz prey animal in range is included for this resolution only and stays 0 Hz. Commit re-asks the same pair helpers and does not drop hunger; the Combat handler drops hunter pressure on that hit. The main thread decides Flee vs Fight with `Behaviors::coarseFleeBeatsAttack`, using the same selector terms as `selectBehaviorIfNeeded`, including published `cautionScale`. If the victim is on the coarse clock, has valid memory, and flee score beats attack score, the pair resolves Flee with no damage; otherwise Fight. The main thread dedupes unordered pairs and commits at most one result per pair in `BackgroundSimulationManager::update`. Fight dispatches Immediate `DamageEvent` with attacker `attackDamage` and zero knockback, which runs `commitPreparedCombatEvent`, then clears the victim knockback sidecar so Active AI does not consume a coarse episode. Flee enqueues `switchBehavior(Flee)` and writes the Flee threat after `commitQueuedBehaviorTransitions`. Workers do not read neighbor memory or live neighbor positions. A tracked visitor with `factionRowHasHostile` walks straight toward `AIManager::findNearestHostileIndex` when that visit did not already close a Chase or Attack goal and the published distance to that Hostile is greater than 250 px, using positions published by `publishCoarseFrameCaches`. An anonymous visitor never takes that distant goal. The coarse selector still uses detection-scaled 250 px for Attack switches; the encounter commit uses unscaled 250 px.
- **No Collision**: Skipped. No `Behaviors::execute*`, collision query, or path request. Off-screen harm is the main-thread encounter commit above.
- **No Rendering**: Off-screen
- **Update Rate**: 10 Hz (configurable), staggered across frames. Each visit uses 0.1 s. Over 0.1 s of summed `deltaTime`, every current middle creature is visited once. A `dt=0.1` call still completes one wave. The Debug time bar at mixed counts 100, 256, 500, 1000, 2500, 5000, 7500, and 10000 keeps production `dt=1/60` at avg ≤ 10.0 ms and max ≤ 20.0 ms, and forced `dt=0.1` at max ≤ 20.0 ms.
- **State Preservation**: Behavior pools stay with EDM. A tier change does not re-init behavior.

The main thread publishes AI caches with `AIManager::publishCoarseFrameCaches()` when that manager is initialized. That publish rebuilds the NPC spatial grid, stamps published NPC positions, copies scarce areas, settlement centers, and stocked clusters, writes `EnvironmentSnapshot` including `period`, copies live weather into the published weather value, copies live season into the published season value, and refreshes shelter walkables. Then BSM publishes move-speed scale, caution scale, and the world box once per `update` before batches (`AIManager::getEnvironmentSnapshot()` when that manager is initialized, otherwise 1). Workers read the published scales and, after that publish, may read `getEnvironmentSnapshot()`, `getPublishedWeather()`, `getPublishedSeason()`, `getPublishedShelterWalkables()`, the harvestable snapshot view, and the published scarcity spans. The coarse selector reads `period` from that snapshot. Coarse shelter reads published weather and settlement centers. Coarse seasonal herd goals read published season. Workers do not call `GameTimeManager` or `WorldManager`. `prepareForStateTransition()` still waits, clears the index buffers and encounter scratch, zeroes the middle and far cursor/carry, and resets the published values to 1, 1, 32000, 32000.

**When to use**: Entities outside the visible area but still in the "active world" zone. Maintains world consistency (NPCs continue a patrol route, need keeps growing) without full simulation cost.

**What Background Entities Do**:
```cpp
// Coarse step used by the 10 Hz middle band and the ~1 Hz far tracked band
void BackgroundSimulationManager::simulateCoarseNPC(float dt, size_t index);
// Need, decay, selector, straight-line move / advanceCoarseForage, published village travel. No execute*.
```

### Hibernated Tier

Far membership reads `ActorIdentity` significance, not `CreatureCategory`.
- **Tracked (`significance == 1`)**: Same coarse step as Background, about 1 Hz, staggered. Over 1.0 s of summed `deltaTime`, every far tracked individual is visited once with `dt = 1.0`.
- **Anonymous**: 0 Hz. Data stored only.
- **Reactivation**: Crossing into Active does not call `Behaviors::init`. The coarse step's position, need, and behavior resume.

### Tier Transitions

Entities automatically transition between tiers based on distance from the reference point (usually the player):

```
Distance from reference point:
├─ 0 to activeRadius                → Active (full AI, collision, render)
├─ activeRadius to backgroundRadius → Background (10 Hz coarse step)
└─ > backgroundRadius               → Hibernated (tracked ~1 Hz, anonymous 0 Hz)
```

**Transition Events**:
- **Active → Background**: Leaves the active radius. The coarse step starts.
- **Background → Hibernated**: Tracked individuals keep the coarse step at ~1 Hz. Anonymous creatures drop to 0 Hz.
- **Hibernated → Background**: Enters the background ring. The 10 Hz coarse step starts.
- **Background → Active**: Enters the active radius. The index list changes and behavior is not re-inited. Full AI and collision resume.

### Tier Configuration

```cpp
auto& bsm = BackgroundSimulationManager::Instance();

// Configure tier radii based on screen size
bsm.configureForScreenSize(1920, 1080);
// Results in:
//   activeRadius ≈ 1650 (1.5x half-diagonal)
//   backgroundRadius ≈ 2200 (2x half-diagonal)

// Or set manually
bsm.setActiveRadius(1500.0f);
bsm.setBackgroundRadius(5000.0f);

// Adjust Background tier update rate
bsm.setUpdateRate(10.0f);  // 10 Hz (default)
bsm.setUpdateRate(5.0f);   // 5 Hz (power saving)
bsm.setUpdateRate(30.0f);  // 30 Hz (more responsive)
```

### Tier State in EDM

Entity tier is stored in `EntityHotData`:

```cpp
struct EntityHotData {
    // ...
    SimulationTier tier;  // Active, Background, or Hibernated
    // ...
};

// Check entity tier
const auto& hot = edm.getHotDataByIndex(edmIndex);
if (hot.tier == SimulationTier::Active) {
    // Full processing
} else if (hot.tier == SimulationTier::Background) {
    // 10 Hz coarse step for every creature in the ring
} else if (edm.isTrackedActor(edmIndex)) {
    // ~1 Hz staggered coarse step for tracked individuals
} else {
    // Anonymous Hibernated - 0 Hz, data stored
}
```

### Key Features

- **Power-Efficient**: Zero CPU when paused, or when the middle band is empty and no far tracked individuals exist
- **Staggered Timing**: Middle band at 10 Hz regardless of frame rate, sliced across frames. Far tracked visits run every `update` with `deltaTime > 0`.
- **Tier Management**: Updates simulation tiers every 120 frames (~2 seconds)
- **WorkerBudget Integration**: Adaptive batch sizing for parallel processing
- **Screen-Size Aware**: Configurable radii based on display dimensions

## Architecture

```
GameEngine::update()
    │
    ├─► AIManager::update()           // Active tier (60 Hz)
    ├─► CollisionManager::update()    // Active tier (60 Hz)
    │
    └─► BackgroundSimulationManager::update()
            │
            ├─► Phase 1: Tier updates (every 120 frames)
            │   └─► EntityDataManager::updateSimulationTiers()
            │
            └─► Phase 2: Coarse step (10 Hz middle, ~1 Hz far tracked)
                ├─► Publish AI caches, scales, and world box (main thread)
                ├─► publishFearContagionSnapshot and publishCoarseVisitSources (before each index-list)
                ├─► simulateCoarseNPC (decay, contagion pull, selector, move, published village travel)
                ├─► pushFearContagionToHibernated (after each index-list join)
                └─► collectCoarseEncounters, then commitCoarseEncounters (Immediate DamageEvent or Flee switch), then commitQueuedHarvests (HarvestCommit), then commitQueuedBehaviorTransitions, then Flee threat writes
```

## Public API Reference

### Lifecycle

```cpp
static BackgroundSimulationManager& Instance();
bool init();
void clean();
void prepareForStateTransition();
[[nodiscard]] bool isInitialized() const noexcept;
[[nodiscard]] bool isShutdown() const noexcept;
```

### Main Update

```cpp
/**
 * @brief Main update - handles tier recalc AND background entity processing
 * @param referencePoint Player/camera position for tier distance calculation
 * @param deltaTime Frame delta time (for middle and far visit carry)
 *
 * Power-efficient single entry point:
 * - Phase 1: Tier updates every 120 frames (~2 sec at 60Hz)
 * - Phase 2: Coarse step at 10 Hz for Background, staggered across frames,
 *   and ~1 Hz staggered for far tracked individuals. Each middle visit uses
 *   0.1 s. A dt=0.1 call still completes one middle wave. Returns when the
 *   middle band is empty and no far tracked individuals exist.
 */
void update(const Vector2D& referencePoint, float deltaTime);
```

### Global Pause

```cpp
void setGlobalPause(bool paused);
[[nodiscard]] bool isGloballyPaused() const noexcept;
```

### Tier Management

```cpp
void setReferencePoint(const Vector2D& position);
[[nodiscard]] Vector2D getReferencePoint() const;
void updateTiers();
void invalidateTiers();  // Force tier update on next frame
[[nodiscard]] bool hasWork() const noexcept;
```

### Configuration

```cpp
// Tier radii
void setActiveRadius(float radius);
void setBackgroundRadius(float radius);
[[nodiscard]] float getActiveRadius() const;
[[nodiscard]] float getBackgroundRadius() const;

// Screen-size aware configuration
void configureForScreenSize(int screenWidth, int screenHeight);

// Update rate
void setUpdateRate(float hz);  // Default: 10 Hz
[[nodiscard]] float getUpdateRate() const;
```

### Synchronization

```cpp
void waitForAsyncCompletion();  // Call before state transitions
```

### Performance Metrics

```cpp
struct PerfStats {
    double lastUpdateMs;
    double avgUpdateMs;
    size_t lastEntitiesProcessed;
    size_t lastBatchCount;
    size_t lastTierChanges;
    uint64_t totalUpdates;
    bool lastWasThreaded;
};

[[nodiscard]] const PerfStats& getPerfStats() const;
void resetPerfStats();
```

## Usage Examples

### Basic Integration

```cpp
// In GameEngine::update() (sequential manager slots, main thread)
mp_aiManager->update(deltaTime);          // Active tier
// ... projectiles, particles, pathfinder ...
mp_collisionManager->update(deltaTime);   // Active tier

// Coarse step: 10 Hz middle band, ~1 Hz far tracked
mp_backgroundSimManager->update(mp_aiManager->getPlayerPosition(), deltaTime);
```

### Screen-Size Configuration

```cpp
// GameEngine calls this at init and again on window resize
BackgroundSimulationManager::Instance().configureForScreenSize(1920, 1080);
// Results in:
// - Active radius: ~1650 pixels (1.5x half-diagonal)
// - Background radius: ~2200 pixels (2x half-diagonal)
```

### State Transitions

```cpp
bool GamePlayState::exit() {
    // prepareForStateTransition() waits for in-flight batches
    // (waitForAsyncCompletion()) before clearing transient state
    BackgroundSimulationManager::Instance().prepareForStateTransition();
    // ...
}
```

### Custom Update Rate

```cpp
// For a more responsive background simulation
BackgroundSimulationManager::Instance().setUpdateRate(30.0f);  // 30 Hz

// For power-saving mode
BackgroundSimulationManager::Instance().setUpdateRate(5.0f);   // 5 Hz
```

## Threading Model

BackgroundSimulationManager follows the AIManager threading pattern:

`WorkerBudgetManager::shouldUseThreading(SystemType::BackgroundSim, backgroundCount)`
is the authoritative threading decision for BSM visits; there is no manager-side
entity-count threshold. Hibernated gather may thread through `ThreadSystem` and
does not learn, reset, or hill-climb `SystemType::BackgroundSim`.

### Single-Threaded Path
- Direct processing on main thread when WorkerBudget declines threading

### Multi-Threaded Path
- `getOptimalWorkers` / `getBatchStrategy` size the batches
- Submits batches to ThreadSystem
- Per-batch output buffers (zero contention)

### Constants

| Constant | Value | Purpose |
|----------|-------|---------|
| `TIER_UPDATE_INTERVAL` | 120 | Frames between tier recalculation |

## Tier Radius Configuration

### Default Values (1920x1080)

```cpp
float m_activeRadius{1650.0f};      // ~1.5x window half-diagonal
float m_backgroundRadius{2200.0f};  // ~2x window half-diagonal
```

### configureForScreenSize() Formula

```cpp
float halfDiagonal = sqrt((width/2)^2 + (height/2)^2);
activeRadius = halfDiagonal * 1.5f;      // Visible + buffer
backgroundRadius = halfDiagonal * 2.0f;  // Pre-loading zone
```

### Tier Assignment

```
Distance from reference point:
├─ 0 to activeRadius       → Active tier (full processing)
├─ activeRadius to backgroundRadius → Background tier (10 Hz coarse step)
└─ > backgroundRadius      → Hibernated tier (tracked ~1 Hz, anonymous 0 Hz)
```

## Power Efficiency

BackgroundSimulationManager is designed for minimal CPU usage:

1. **Zero CPU when paused**: Immediate return from `update()`
2. **No work detection**: Skips processing if the middle band is empty and no far tracked individuals exist
3. **Staggered timing**: Middle band processes at the target rate (10 Hz), sliced across frames. Far tracked visits use the 1.0 s stagger.
4. **Tier caching**: Only recalculates tiers every 120 frames

### Typical CPU Usage

| Scenario | CPU Usage |
|----------|-----------|
| No middle-band entities and no far tracked individuals | ~0% |
| 100 background entities | < 0.1% |
| 1000 background entities | < 0.5% |
| 10K background entities | ~1-2% |

## Performance Stats

```cpp
auto& bsm = BackgroundSimulationManager::Instance();
const auto& stats = bsm.getPerfStats();

std::cout << "Last update: " << stats.lastUpdateMs << "ms\n";
std::cout << "Avg update: " << stats.avgUpdateMs << "ms\n";
std::cout << "Entities: " << stats.lastEntitiesProcessed << "\n";
std::cout << "Tier changes: " << stats.lastTierChanges << "\n";
```

## Benchmark

`tests/managers/BackgroundSimulationManagerBenchmark.cpp` times `BackgroundSimulationManager::update` only. The fixture inits ThreadSystem, EDM, Pathfinder, Collision, AI, and BackgroundSim. Production radii stay 1650 / 2200. The reference point is `(3200, 3200)`. There is no world load.

Each mixed total `T` places:

| Band | Count | Distance | Spawn |
|------|-------|----------|-------|
| Middle | `T / 2` | 1925 px | `spawnNpc` Human, even Guard / odd Villager |
| Far tracked | `T / 4` | 2800 px | `spawnNpc` Human, even Guard / odd Villager |
| Far anonymous | remainder | 2800 px, angle `+ π / count` | `createAnimal` Wolf Adult, no identity |

Forced-step cases use `dt = 0.1` and are not frames. Frame-scaling cases use production `dt = 1/60`. Mixed rows print middle, far tracked, far anonymous, and `lastEntitiesProcessed`. That last count is the most recent `processIndexList` visit, so a mixed update that runs middle then far leaves the far visit count. The Debug time bar at mixed counts 100, 256, 500, 1000, 2500, 5000, 7500, and 10000 is production `dt=1/60` avg ≤ 10.0 ms and max ≤ 20.0 ms, and forced `dt=0.1` max ≤ 20.0 ms.

`BackgroundMiddleBandProcessed` uses middle-only placement at 1000 and 5000 and requires the processed count to equal the middle-band population after one `dt=0.1` coarse step. `BackgroundMiddleCadence` uses middle-only 1000, offsets positions by 40 px, checks that one production frame visits fewer than the middle population, then runs six production `dt=1/60` frames and requires every middle creature to take exactly one 0.1 s step. `BackgroundFarCadence` offsets far tracked positions by 40 px, runs 60 production frames, then requires tracked Guards and Villagers to move toward post/home, Villager need pressure to rise, and anonymous far positions to stay put. A far visit uses `dt = 1.0`, so Guard speed 80 and Villager speed 100 overshoot the 40 px offset; the assert is advance toward the saved post or home.

Threading and adaptive cases use middle-only placement and read `SystemType::BackgroundSim`.

Runner: `tests/test_scripts/run_background_simulation_manager_benchmark.sh`. Result files stay `background_simulation_benchmark_<ts>.txt` and `background_simulation_benchmark_current.txt`.

## Related Documentation

- **[EntityDataManager](EntityDataManager.md)** - Central entity data authority
- **[AIManager](../ai/AIManager.md)** - Active tier AI processing
- **[SeasonHerd](../ai/SeasonHerd.md)** - Coarse Idle/Wander/Guard seasonal home; still no path
- **[CollisionManager](CollisionManager.md)** - Active tier collision
- **[ThreadSystem](../core/ThreadSystem.md)** - WorkerBudget integration
