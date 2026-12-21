# EventManager

**Code:** `include/managers/EventManager.hpp`, `src/managers/EventManager.cpp`

## Overview

`EventManager` is the engine's event processing hub. It no longer owns a registry of named events or a persistent event store. Systems either:

- trigger an event immediately
- enqueue a deferred event for the main-thread drain pass
- register handlers for a specific `EventTypeId`

`EventManager` provides:

- type-indexed handler lookup
- deferred queue draining on the main thread
- batch enqueue for worker-thread producers
- built-in processing for selected engine-level events, especially combat
- token-based handler removal for state-scoped subscriptions
- deterministic queue draining for tests
- sequence-preserved ordering even though combat work is internally split from other deferred events

## Responsibility Boundary

`EventManager` is responsible for:

- handler registration and removal
- immediate dispatch
- deferred dispatch queue processing
- built-in combat result application for `DamageEvent` traffic on `EventTypeId::Combat`
- pooled helpers for frequently emitted event types

`EventManager` is not responsible for:

- storing long-lived named events
- scene-transition registration
- query APIs like `getEventsByType()`
- event compaction or persistent event activation flags

Combat-side emotion logic and behavior-message policy remain outside `EventManager`. Those stay in AI/behavior code; `EventManager` only applies the core damage result and then dispatches handlers.

`setGlobalPause(true)` skips deferred drain (`update()`); Immediate dispatch still runs. EventManager is one bus for **gameplay** (combat, weather, spawn, resource) and **engine/lifecycle** (world loaded/unloaded, static colliders ready). LoadingState pauses gameplay producers, then turns deferred drain back on so WorldManager's Deferred `WorldLoaded` can complete. GamePlayState unpause restores the gameplay bus.

## Core API

### Lifecycle

```cpp
auto& eventMgr = EventManager::Instance();
eventMgr.init();
eventMgr.update();                  // Drain deferred queue for this frame
eventMgr.drainAllDeferredEvents();  // Test helper
eventMgr.prepareForStateTransition();
eventMgr.clean();
```

### Handler Registration

Two lifetimes. Token overloads are the real teardown API (`HandlerToken { typeId, id }`). `removeHandler` takes the token only — not `(EventTypeId, uint64_t)`.

```cpp
// Manager infrastructure — register in init(), survives transitions.
auto persistent = eventMgr.registerPersistentHandlerWithToken(
    EventTypeId::World,
    [](const EventData& data) { /* ... */ });

// State / controller subscriptions — register in enter(), cleared on transition.
auto token = eventMgr.registerHandlerWithToken(
    EventTypeId::ResourceChange,
    [](const EventData& data) {
        // Inspect data.event here
    });

eventMgr.removeHandler(token);   // works for persistent and transient
```

| API | Lifetime | Who |
|-----|----------|-----|
| `registerPersistentHandler[WithToken]` | Survives `prepareForStateTransition()` / `clearTransientHandlers()` | Managers in `init()` (Collision/Pathfinder world events, AI combat, TileRenderer season, …) |
| `registerHandler[WithToken]` | Transient — `clearTransientHandlers()` | GameStates and controllers in `enter()` |
| `clearTransientHandlers()` | Called from `EventManager::prepareForStateTransition()` | State teardown |
| `clearAllHandlers()` | Persistent **and** transient | Shutdown only (`clean()`). Do not use on transitions. |
| `removeHandlers(EventTypeId)` | Wipes **both** lifetimes for that type | Shutdown-grade; not a transition API |

Do **not** unsubscribe and re-subscribe persistent manager handlers across transitions. Non-token `registerHandler` is fire-and-forget (tests/benchmarks).

### Deferred Batch Enqueue

Worker threads should accumulate local events and flush once:

```cpp
std::vector<EventManager::DeferredEvent> deferred;
deferred.push_back({EventTypeId::Combat, combatData});
deferred.push_back({EventTypeId::BehaviorMessage, behaviorMsgData});

EventManager::Instance().enqueueBatch(std::move(deferred));
```

This is the preferred path for AI/combat worker code because it reduces lock acquisitions to one per batch.

## Deferred Queue Behavior

Deferred events are drained on the main thread, but combat events are stored in a separate internal queue so the manager can prepare combat work efficiently. Ordering still follows original enqueue sequence across both queues.

Current queue behavior:

- non-combat and combat deferred events are merged by sequence during drain
- queue overflow drops the oldest pending events first
- if an incoming batch alone exceeds queue capacity, only the newest tail is kept
- pooled events dropped by overflow are released immediately back to their pools

## Dispatch Modes

- `DispatchMode::Immediate`: process now; combat events also apply their built-in damage result before handlers run
- `DispatchMode::Deferred`: enqueue and let `update()` drain later on the main thread

Use deferred mode when the producer is off-thread, when ordering should align with frame-end processing, or when multiple systems may mutate shared state in response.

## Event Types

Current `EventTypeId` values:

```cpp
Weather, SceneChange, NPCSpawn, ParticleEffect,
ResourceChange, World, Camera, Harvest, Collision,
WorldTrigger, CollisionObstacleChanged, Custom,
Time, Combat, Entity, BehaviorMessage, MerchantSpawn, StanceChanged,
Scarcity
```

Key event types:

- `BehaviorMessage` covers inter-entity AI signaling such as `RAISE_ALERT`
- `MerchantSpawn` covers merchant-focused NPC spawning through `MerchantSpawnEvent`
- `StanceChanged` (`StanceChangedEvent`) is produced by `AIManager` on the main thread, Immediate dispatch, in two forms. Faction ↔ faction (`isTowardPlayer() == false`): a real directed NPC-faction stance-cell mutation (`setStance` / `worsenStance` / `improveStance` / NPC-vs-NPC combat); fromFaction, towardFaction, old/new cell. Toward player (`isTowardPlayer() == true`): a humanoid faction's standing-derived relation, or a Monster/Animal's creature-score relation, toward the player crossed a threshold; fromFaction is the NPC faction, towardFaction is `CharacterData::NO_FACTION`, old/new relation. settlementId is supplied by the emitter (the incident's territory settlement, 0 for wilderness, `setStance`-family calls, and `adjustPlayerStanding`). `reset()` clears every field including `towardPlayer`. `resetFactionStances()` emits nothing. `GamePlayState` owns the transient event-log handler and logs only toward-player events.
- `Scarcity` (`ScarcityEvent`, header-only, not pooled) is produced by `HarvestCommit::commit` on the main thread (Deferred) when a depletion leaves fewer than `HarvestCommit::SCARCITY_THRESHOLD` (2) available harvestables within `SCARCITY_RADIUS` (512 px), from both the player and NPC foragers. Payload: center (depleted node position), radius, availableCount, resource (the depleted node's resource), harvester. `availableCount` covers harvestables of **any** resource kind, not only `resource`. Emission is an edge on a 512 px cell (`floor(position / SCARCITY_RADIUS)` on each axis), cached by `HarvestRespawn`: the first qualifying depletion in a cell emits, and further depletions in that cell do not. After a respawn, a cached cell whose available count is at least 2 is dropped, so the next drop below 2 emits again. There is no recovery event. `HarvestRespawn::copyScarceAreas` copies that cell record on the main thread. `AIManager::publishCoarseFrameCaches` publishes the copy with settlement centers and stocked clusters. Workers and the coarse step read those spans; relocation policy lives in `Behaviors::` in `CreatureNeed`. `GamePlayState` owns the transient event-log handler and logs only when the harvester is the player or the center is within `radius` of the player.
- `DamageEvent` under `EventTypeId::Combat` is the hot path for gameplay damage
- `Collision` is a reserved legacy ID. There is no `CollisionEvent` payload in
  the current event path.
- `CollisionObstacleChanged` is the supported world-obstacle collision update
  event. Projectile hits use the persistent projectile hit sink.
- theft/social flows emit normal event traffic instead of bespoke controller-only state
- `ResourceChangeEvent` is reused heavily by inventory, harvesting, and UI sync paths

`changeWeather(name)` always constructs or acquires a `WeatherEvent` then calls `setWeatherType(name)`. Pool-miss no longer uses the custom-string constructor, so `"Stormy"` hits `WeatherType::Stormy` rather than `Custom`. It then calls `applyDefaultParamsForType()`, which replaces the params with that type's defaults (the same values the constructors use; unknown names get the `Custom` defaults 0.5 intensity / 0.8 visibility), and finally overrides `transitionTime`. A fresh pooled event and a reused one (reset to `WeatherParams{}`) therefore dispatch identical params. `setWeatherType()` itself only sets the type. The `WeatherEvent(name, weatherTypeName)` string constructor parses canonical names the same way (`WeatherEvent::weatherTypeFromName()`), so `EventFactory` weather matches `changeWeather`. The weather particle variant is chosen by `ParticleManager::weatherEffectFor()` from the `WeatherType` (custom name for `Custom`), not from intensity.

Merchant spawning should use the event helper:

```cpp
EventManager::Instance().spawnMerchant(
    merchantClass, x, y, merchantRace, count, spawnRadius, worldWide);
```

## Combat Processing Path

`EventManager` now performs core damage resolution for `DamageEvent` traffic:

1. read source/target/damage/knockback from the queued event
2. resolve the target EDM index
3. apply health reduction to `CharacterData`
4. apply knockback through EDM `SparseSidecar<KnockbackData>`
5. record NPC combat memory data through `EntityDataManager::recordCombatEvent()`
6. mark lethal results and clear `FLAG_ALIVE`. On a lethal NPC target, `commitPreparedCombatEvent` calls `EntityDataManager::recordNpcDeath` with the current game time while the slot is still present, then destroys non-player targets when needed. Player death writes no death record.
7. update the `DamageEvent` with remaining health and lethality
8. dispatch subscribed combat handlers after the built-in processing step

Immediate combat events follow the same processing order synchronously. Deferred combat events may use WorkerBudget-guided parallel preparation before their main-thread commit step.

Production combat traffic uses `acquireDamageEvent()`, then `configure(...)`, then `dispatchEvent(...)`. There is no no-arg `triggerDamage` stub.

## Common Patterns

### State-scoped subscription

```cpp
void SomeState::registerEventHandlers() {
    auto& eventMgr = EventManager::Instance();
    m_resourceToken = eventMgr.registerHandlerWithToken(
        EventTypeId::ResourceChange,
        [this](const EventData& data) { onResourceChanged(data); });
}

void SomeState::unregisterEventHandlers() {
    auto& eventMgr = EventManager::Instance();
    eventMgr.removeHandler(m_resourceToken);
}
```

### AI worker event production

```cpp
// In worker batch code
threadLocalDeferredEvents.clear();
// fill threadLocalDeferredEvents...
EventManager::Instance().enqueueBatch(std::move(threadLocalDeferredEvents));
```

### Test draining

```cpp
eventMgr.triggerResourceChange(..., EventManager::DispatchMode::Deferred);
eventMgr.drainAllDeferredEvents();
```

Use this in tests when assertions depend on deferred handlers having run.

## State Transition Guidance

Before a GameState tears down AI-, world-, or UI-heavy systems:

1. remove state-owned handler tokens
2. call `prepareForStateTransition()`
3. continue manager cleanup in dependency order

This prevents stale handler callbacks from firing during shutdown.

## Related Docs

- [EventManager Quick Reference](EventManager_QuickReference.md)
- [EventManager Advanced](EventManager_Advanced.md)
- [AI Execution Pipeline](../ai/BehaviorExecutionPipeline.md)
