# BackgroundSimulationManager

**Code:** `include/managers/BackgroundSimulationManager.hpp`, `src/managers/BackgroundSimulationManager.cpp`

**Singleton Access:** Use `BackgroundSimulationManager::Instance()` to access the manager.

## Overview

BackgroundSimulationManager processes entities that are outside the active camera area but still need basic simulation to maintain world consistency. It handles **Background tier** entities with simplified updates at a reduced rate (10Hz by default).

### Processing by Tier

| Tier | Manager | Update Rate | Features |
|------|---------|-------------|----------|
| **Active** | AIManager, CollisionManager | 60 Hz | Full AI, collision, rendering |
| **Background** | BackgroundSimulationManager | 10 Hz | Patrol dwell/travel, Forage frozen, velocity decay otherwise, need growth; no collision |
| **Hibernated** | None | 0 Hz | Data stored only, no processing |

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
- **Forage**: Frozen. `ForageStateData` is left unchanged, velocity is cleared, and position is not integrated. Returning to Active does not restore the home role; the next Active `executeForage` revalidates the target.
- **Everyone else**: While speed squared is above 0.1, `position += velocity * dt` and then `velocity *= 0.98`. Otherwise velocity is cleared and position is not integrated. Then the clamp.
- **Need**: Every alive Background NPC with an `NpcNeedData` entry calls `Behaviors::tickNeed`. That grows pressure and counts the retry cooldown down. It does not switch behavior. Hibernated NPCs are not ticked.
- **Clamp**: Patrol travel and the velocity-decay path clamp to the pathfinder grid extents when `PathfinderManager` is initialized and the grid is positive, otherwise 32000×32000. A clamped axis zeroes that velocity component. The Forage freeze is not clamped.
- **No Collision**: Skipped to reduce CPU cost. No `Behaviors::execute*`, harvest enqueue, or path requests.
- **No Rendering**: Off-screen
- **Update Rate**: 10 Hz (configurable). One accumulator step advances an index at most once.
- **State Preservation**: Behavior pools stay with EDM. A tier change does not re-init behavior.

Scales and the world box are published on the main thread at the start of each background batch (`AIManager::getEnvironmentSnapshot()` when that manager is initialized, otherwise 1). Workers only read the published values. `prepareForStateTransition()` still waits, clears the index buffer, zeroes the accumulator, and resets the published values to 1, 1, 32000, 32000.

**When to use**: Entities outside the visible area but still in the "active world" zone. Maintains world consistency (NPCs continue a patrol route, need keeps growing) without full simulation cost.

**What Background Entities Do**:
```cpp
// Background tier update (simulateNPC), fixedDt = update interval (0.1 s at 10 Hz)
void BackgroundSimulationManager::simulateNPC(float fixedDt, size_t index);
// Forage: freeze. Patrol: dwell or direct travel. Else: velocity decay.
// Then Behaviors::tickNeed when an NpcNeedData entry exists. No AI executors.
```

### Hibernated Tier

Entities in the Hibernated tier receive no updates:
- **No Processing**: Completely dormant
- **Data Stored**: All EDM data preserved (position, state, inventory)
- **No CPU Cost**: Zero frame-to-frame overhead
- **Reactivation**: Instantly resume when transitioning to Background/Active

**When to use**: Entities far from the player that don't need any simulation. Their state is preserved for when the player returns.

### Tier Transitions

Entities automatically transition between tiers based on distance from the reference point (usually the player):

```
Distance from reference point:
├─ 0 to activeRadius                → Active (full AI, collision, render)
├─ activeRadius to backgroundRadius → Background (10 Hz: patrol dwell/travel, Forage frozen, decay otherwise, tickNeed)
└─ > backgroundRadius               → Hibernated (no updates)
```

**Transition Events**:
- **Active → Background**: Leaves the active radius. Patrol dwells or travels, Forage stays frozen, other behaviors keep velocity decay, and `tickNeed` runs when an `NpcNeedData` entry exists.
- **Background → Hibernated**: Far enough that processing stops.
- **Hibernated → Background**: Enters the background ring. The Background tick starts: patrol dwell/travel, Forage stays frozen, decay otherwise, and `tickNeed` when an entry exists.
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
    // Simplified processing
} else {
    // Hibernated - skip entirely
}
```

### Key Features

- **Power-Efficient**: Zero CPU when paused or no background entities
- **Accumulator-Based Timing**: Fixed 10Hz updates regardless of frame rate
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
            └─► Phase 2: Background entity processing (10 Hz)
                ├─► Publish scales and world box (main thread)
                └─► Patrol / Forage freeze / velocity decay + tickNeed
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
 * @param deltaTime Frame delta time (for accumulator)
 *
 * Power-efficient single entry point:
 * - Phase 1: Tier updates every 120 frames (~2 sec at 60Hz)
 * - Phase 2: Background entity processing at 10Hz (only if entities exist)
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

// Background tier (power-efficient, 10Hz)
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
is the authoritative threading decision; there is no manager-side entity-count
threshold.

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
├─ activeRadius to backgroundRadius → Background tier (10 Hz patrol / Forage freeze / decay + tickNeed)
└─ > backgroundRadius      → Hibernated tier (no processing)
```

## Power Efficiency

BackgroundSimulationManager is designed for minimal CPU usage:

1. **Zero CPU when paused**: Immediate return from `update()`
2. **No work detection**: Skips processing if no background entities
3. **Accumulator-based timing**: Only processes at target rate (10Hz)
4. **Tier caching**: Only recalculates tiers every 120 frames

### Typical CPU Usage

| Scenario | CPU Usage |
|----------|-----------|
| No background entities | ~0% |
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

## Related Documentation

- **[EntityDataManager](EntityDataManager.md)** - Central entity data authority
- **[AIManager](../ai/AIManager.md)** - Active tier AI processing
- **[CollisionManager](CollisionManager.md)** - Active tier collision
- **[ThreadSystem](../core/ThreadSystem.md)** - WorkerBudget integration
