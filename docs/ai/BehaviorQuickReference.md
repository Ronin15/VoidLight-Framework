# Behavior Quick Reference

## Model

- configs live in per-variant dense pools on EDM, addressed via `BehaviorConfigRef { type, index }`
- state lives in per-variant dense pools on EDM, sharing the same index as the config (`get<Variant>State(ref.index)`)
- `BehaviorData` on EDM holds only shared/cross-behavior fields (no tagged union)
- the batched hot path iterates `m_activeIndicesBuffer` in a single fused pass (emotional decay + need tick + autonomous selector + behavior dispatch + SIMD movement), switching on per-entity `ref.type` to call typed executors (`Behaviors::executeWander`, etc.) directly
- transitions/messages are mediated by `AICommandBus`
- the fused pass ticks survival need (`Behaviors::tickNeed`) for entities with an `NpcNeedData` entry, then `tickSelectorCooldown` every entity and staggered `selectBehaviorIfNeeded` (`edmIndex % 8 == frameCounter % 8`); the selector refreshes the scarcity goal and does not add a scarcity or shelter behavior type; `executeIdle` / `executeWander` still call `Behaviors::shouldStartForage(ctx, type)` after their preamble to enter `Forage`, then `Behaviors::tryActiveScarcityTravel` when hunger does not own the motive, then `Behaviors::tryActiveShelterTravel`, then SeasonHerd wander/home helpers
- Forage episodic exits and successful harvest commit restore home via `Behaviors::restoreHomeRole` (`scheduledHomeConfig` for the published period), not `returnBehavior` + default config. The selector home target is `scheduledHomeRole`
- `BehaviorContext` carries `needs` (EDM `SparseSidecar<NpcNeedData>&`), `harvestables` (read-only, grid-bucketed `HarvestableSnapshotView` of AIManager's harvestable snapshot), the published scarcity views (`scarceAreas`, `settlementCenters`, `scarcityClusters`), `publishedWeather`, `publishedSeason`, and `shelterWalkables`; workers never query `WorldResourceManager`, `HarvestRespawn`, `WorldManager`, or `GameTimeManager`
- Forage harvests go through `AICommandBus::enqueueHarvest` and are committed on the main thread by `AIManager::commitQueuedHarvests()` via `HarvestCommit::commit`

## AIManager Calls

```cpp
registerDefaultBehaviors();
hasBehavior(name);
assignBehavior(handle, name);   // also snapshots homeConfigs + homeRole
assignBehavior(handle, config); // same
getHomeConfig(edmIndex);        // assign-time snapshot; restore uses it when the schedule bias equals homeRole
homeWasDefaultConfig(edmIndex);
unassignBehavior(handle);
hasBehavior(handle);
```

## Query Helpers

```cpp
scanActiveHandlesInRadius(...)
scanActiveIndicesInRadius(...)
scanGuardsInRadius(...)
scanAlliedInRadius(...)   // Allied cells of the caller's stance row
scanHostileInRadius(...)  // Hostile cells; empty when the row has no Hostile cell
```

## Behavior Messages

```cpp
BehaviorMessage::ATTACK_TARGET
BehaviorMessage::RETREAT
BehaviorMessage::RANGED_ATTACK_FAILED
BehaviorMessage::PANIC
BehaviorMessage::CALM_DOWN
BehaviorMessage::DISTRESS
BehaviorMessage::RAISE_ALERT
```

## Unsupported Patterns

- worker-thread `WorldResourceManager` queries or EDM harvestable depletion (use the snapshot view and `enqueueHarvest`)
- clone-based behavior ownership
- registration flows built around `registerBehavior(...)`
- string broadcast helpers outside `AICommandBus`
