# EventManager Quick Reference

## Core Calls

```cpp
auto& eventMgr = EventManager::Instance();

eventMgr.init();
eventMgr.update();
eventMgr.drainAllDeferredEvents();
eventMgr.prepareForStateTransition();
eventMgr.clean();
```

## Handler API

```cpp
struct HandlerToken { EventTypeId typeId; uint64_t id; };

HandlerToken registerHandlerWithToken(EventTypeId, FastEventHandler);           // transient
HandlerToken registerPersistentHandlerWithToken(EventTypeId, FastEventHandler); // init()
void registerHandler(EventTypeId, FastEventHandler);                            // fire-and-forget
void registerPersistentHandler(EventTypeId, FastEventHandler);
bool removeHandler(const HandlerToken& token);
void clearTransientHandlers();   // state transition
void clearAllHandlers();         // shutdown only
```

Use tokens for GameStates, controllers, and any subscription with explicit teardown. Managers that must survive transitions use the persistent APIs in `init()`.

## Deferred Queue API

```cpp
struct EventManager::DeferredEvent {
    EventTypeId typeId;
    EventData data;
};

void enqueueBatch(std::vector<DeferredEvent>&& events);
void update();
void drainAllDeferredEvents();
```

Runtime notes:

- combat deferred events are internally queued separately from other event types
- enqueue order is preserved across both queues with sequence numbers
- overflow drops the oldest pending events first
- oversized incoming batches keep only the newest tail that fits

## EventTypeId

```cpp
Weather, SceneChange, NPCSpawn, ParticleEffect,
ResourceChange, World, Camera, Harvest, Collision,
WorldTrigger, CollisionObstacleChanged, Custom,
Time, Combat, Entity, BehaviorMessage, MerchantSpawn, StanceChanged,
Scarcity
```

## Current Usage Rules

- Do not use removed `EventManager` APIs such as `registerEvent`, `createSceneChangeEvent`, `getEventsByType`, or compaction helpers (`EventFactory::createSceneChangeEvent` still exists).
- Use deferred dispatch for worker-thread producers and cross-system frame coordination.
- Use immediate dispatch only when the caller owns timing and thread-safety.
- `EventTypeId::Combat` / `DamageEvent` applies damage results inside `EventManager` before subscribed handlers run.
- `EventTypeId::Collision` is reserved and has no `CollisionEvent` payload.
- Use `CollisionObstacleChanged` for world obstacle changes and the projectile
  hit sink for projectile collisions.
- Use `EventManager::spawnMerchant(...)` for merchant-focused NPC spawning; it dispatches `EventTypeId::MerchantSpawn`.
- `EventTypeId::StanceChanged` / `StanceChangedEvent` is produced by `AIManager` (Immediate) after a real NPC-faction stance-cell mutation, or with `isTowardPlayer()` when a humanoid faction's standing-derived relation, or a Monster/Animal's creature-score relation, toward the player changes. `GamePlayState` logs only the toward-player form.
- `EventTypeId::Scarcity` / `ScarcityEvent` is produced by `HarvestCommit::commit` (main thread, Deferred) once per 512 px cell when a depletion leaves fewer than 2 available harvestables within 512 px, until that cell drops (`docs/events/EventManager.md`). `AIManager` publishes a copy of that scarce-cell record for workers and the coarse step. There is no recovery event. `GamePlayState` logs it when the harvester is the player or the center is within `radius` of the player.
- Use `drainAllDeferredEvents()` only in tests or controlled synchronization points.
