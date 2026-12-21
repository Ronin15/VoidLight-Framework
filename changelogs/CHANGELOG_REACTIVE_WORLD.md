/* Copyright (c) 2025 Hammer Forged Games, All rights reserved. Licensed under the MIT License - see LICENSE file for details */

# Reactive World — Slices 17–25 and the Slice 25 wrap-up

**Branch:** `reactive_world`
**Date:** 2026-12-19 → 2026-12-20
**Review Status:** Not reviewed
**Roadmap:** [`docs/framework-implementation-slices.md`](../docs/framework-implementation-slices.md) (Slices 17–25 complete; 26 already complete; 27–92 scheduled)

---

## Executive Summary

`reactive_world` continues the living-world work after `cursor/grok-native-tooling`. Same-kind witnesses take a smaller step of a creature's player-relation change. Coarse-clock creatures can resolve one fight or flee without collision or a path request. Predators hunt when hungry. Version-5 saves persist tracked actors and skip a dead tracked id. Quiet time or one peace act steps an armed faction pair back toward Allied. Civilians leave a scarce home toward food. Role schedules bias the home role by time of day. Pups follow the nearest same-species adult. A death is a short-lived EDM fact a hungry hunter can consume.

The Slice 25 wrap-up then closes the Branch/PR findings that were real. Collision `lastPairs` stays live in Release, so the scaling bench and WorkerBudget learning see pair counts. `GamePlayState` marks player discovery after the player update; the HUD copies bits. Social emotion deltas live in `Behaviors`. The SIMD performance bench now times the live 4-wide movement, AABB overlap, layer-mask, and particle kernels. Production `SIMDMath` stays SSE2 4-wide.

**Impact:**
- ✅ Same-kind witnesses within 250 px take half of the victim's applied score change
- ✅ Coarse pairing at 250 px commits one fight or flee; the player stays on Active combat
- ✅ Predators and opted-in `hunts` monsters gain hunger from kind data
- ✅ Version-5 slots restore tracked actors and skip a dead tracked id
- ✅ 3600 game seconds of quiet, or one peace act, steps an armed stance one cell toward Allied
- ✅ Scarce-home civilians relocate; role schedules and kin follow bind from data
- ✅ Death records expire on a data timer; a hungry hunter can consume a fresh prey death
- ✅ Release collision pair counts stay live; GamePlayState owns discovery marking
- ✅ SIMD bench kernels match the live AI, collision, and particle paths

---

## Changes Overview

### Scale

| Metric | Value |
|--------|-------|
| Commits | 25 |
| Files changed | 105 |
| Lines added | ~12,892 |
| Lines removed | ~1,306 |
| Net change | +11,586 |
| Date range | 2026-12-19 → 2026-12-20 |

### Systems Touched

| System | Change Type | Magnitude |
|--------|-------------|-----------|
| AI / behaviors | Hunger, scarcity, schedules, kin follow, social deltas | `CreatureNeed.cpp` +839, `KinFollow.cpp` +246, `RoleSchedule.cpp` +118, `AIManager.cpp` +440 |
| Background simulation | Coarse encounters, hunger tick, scarcity walk, kin offset | `BackgroundSimulationManager.cpp` +446 |
| World / population | Witness scores, tracked restore, pup bind, death skip | `WorldPopulation.cpp` +312 |
| EDM / save | Death records, version-5 actor tail | `EntityDataManager.cpp` +222, `SaveGameManager.cpp` +221 |
| GamePlayState / HUD | Discovery caller moved to play update | `GamePlayState.cpp`, `HudController.cpp` |
| Collision | Release `lastPairs` live | `CollisionManager.cpp` |
| Tests | Slice coverage, GamePlayState discovery, live SIMD bench | `tests/` several thousand lines |
| Docs / rules | Slice 17–25, controller-domain contract, slices 27–92 schedule | `docs/framework-implementation-slices.md` +2650 |
| README / changelog | Living-world, save, test-count, doc links, branch log | `README.md`, `changelogs/` |

---

## Detailed Changes

### 1. Slice 17 — Witnessed scores

A creature that sees an incident against its own kind takes half of the victim's applied player-relation change. The pass runs on the main thread beside `recordPlayerIncident`. Humanoid faction standing stays unchanged. A 0 Hz creature in radius receives the score write and is not woken.

**Files:** `src/managers/AIManager.cpp`, `docs/ai/AIManager.md`

### 2. Slice 18 — Coarse encounters

After the middle and far joins, the main thread pairs visitors from that update at 250 px. One Fight or Flee commit follows. A 0 Hz target in range is included for that resolution only. A tracked Hostile-row visitor walks toward the nearest Hostile creature. The player and the near band stay on Active combat. The coarse step issues no path request and no collision query.

**Files:** `src/managers/BackgroundSimulationManager.cpp`, `docs/managers/BackgroundSimulationManager.md`

### 3. Slice 19 — Creature hunger

`NpcNeedData` can live on any creature whose kind data opts in. Predators and `hunts` monsters raise Attack against prey when pressure is high. A hunt commit drops that pressure. Non-predator animals and civilian forage stay unchanged.

**Files:** `src/ai/CreatureNeed.cpp`, `src/ai/behaviors/AttackBehavior.cpp`, `res/data/classes.json`

### 4. Slice 20 — Persist tracked actors

Version-4 slots stored tracked actors keyed by `worldId`. Restore recreates the saved Slice 13 id before populate. Populate skips a restored id. Anonymous wildlife still generate inside the 256 cap. A worldId mismatch drops the actor block and populates fresh.

**Files:** `src/managers/SaveGameManager.cpp`, `src/world/WorldPopulation.cpp`, `docs/managers/SaveGameManager.md`

### 5. Slice 21 — Stance recovery

`AIManager` owns the step back on the main thread. 3600 game seconds of quiet, or one gift or completed trade between members of the two factions, moves an armed directed cell one step toward Allied. A fresh hit still forces Hostile. Recovery clocks are not saved. Unarmed defaults stay.

**Files:** `src/managers/AIManager.cpp`, `include/managers/AIManager.hpp`

### 6. Slice 22 — Scarcity relocation

`HarvestRespawn` keeps the scarce-cell record. `AIManager` publishes copies. `CreatureNeed` stores a runtime goal on `NpcNeedData` and relocates civilians whose home is scarce. The goal is not saved. Recovery or arrival clears it. Anonymous wildlife do not relocate.

**Files:** `src/ai/CreatureNeed.cpp`, `src/world/HarvestRespawn.cpp`, `src/managers/AIManager.cpp`

### 7. Slice 23 — Role schedules

`RoleSchedule` owns the time-period home bias. A missing table means no change. Combat, flee, hunger, and scarcity travel still preempt the schedule. The coarse step and the Active loop read the same table.

**Files:** `src/ai/RoleSchedule.cpp`, `include/ai/RoleSchedule.hpp`, `res/data/classes.json`

### 8. Slice 24 — Kin follow

`KinFollow` binds a Pup to the nearest living Adult or Alpha of the same species within 512 px. No leader leaves the Pup on Wander; `homeRole` stays Follow. The leader id is not saved. Humanoids never bind.

**Files:** `src/ai/KinFollow.cpp`, `src/ai/behaviors/FollowBehavior.cpp`, `src/world/WorldPopulation.cpp`

### 9. Slice 25 — Death facts

EDM stores a short-lived death record: id when the victim had an `ActorIdentity`, category, type id, position, and time. Version-5 actor records append a `dead` bit. Restore skips a dead tracked id. A hungry hunter can consume a fresh prey death in range. No item is created. Witness scores stay Slice 17.

**Files:** `src/managers/EntityDataManager.cpp`, `src/managers/SaveGameManager.cpp`, `src/ai/CreatureNeed.cpp`

### 10. Rules, reports, and the 27–92 schedule

Controller and rendering contracts moved into path-scoped rules. Agent reports and scratch logs moved from `.grok` to `.cursor`. The owning Debug bench moved from landing review to slice-complete. Slices 27–92 are scheduled against live owners. The controller-domain contract stays: a controller is a named gameplay domain that reads canonical state.

**Files:** `.cursor/rules/`, `AGENTS.md`, `docs/framework-implementation-slices.md`

### 11. Slice 25 wrap-up

`CollisionManager::update` always captures timestamps and always writes `lastPairs`, `lastCollisions`, `bodyCount`, and `frames`. Detailed timings stay inside `VOIDLIGHT_STATS_ONLY`. The CreatureNeed cluster-win path no longer writes `bestSettlementId`. `GamePlayState::update` marks the player tile after `mp_Player->update`. `HudController::applyMinimap` copies discovery bits. `Behaviors::rawSocialEmotionDeltas` owns Trade/Gift/Help/Theft/Greeting/Insult values. `AIManager::hostileTowardPlayer` is the shared player-hostility read for the AI batch and background simulation. `VoidLight::DISCOVERY_CHUNK_TILES` is 8.

`tests/performance/SIMDBenchmark.cpp` now times live kernels: AI movement integrate/clamp, Collision 4-wide AABB overlap, layer-mask filtering, and Particle physics with flags and previous positions. Production `include/utils/SIMDMath.hpp` is unchanged.

`game_play_state_tests` drives `GameStateManager::update` and never calls `WorldManager::markPlayerDiscovery`. Pause skip is covered.

**Files:** `src/managers/CollisionManager.cpp`, `src/gameStates/GamePlayState.cpp`, `src/controllers/ui/HudController.cpp`, `src/ai/BehaviorExecutors.cpp`, `tests/performance/SIMDBenchmark.cpp`, `tests/GamePlayStateTests.cpp`, `README.md`

---

## Performance Analysis

Measured Debug bars from the slice Status lines, and the wrap-up Release collision re-run:

| Component / Operation | Result |
|-----------------------|--------|
| Slice 21 Debug `ai_scaling_benchmark` `AIScalingTests/AIEntityScaling` | peak 9.46 ms at 25000 |
| Slice 22 Debug AI scaling median at 25000 | 9.73 ms |
| Slice 22 Debug background production-frame peak avg / max at 10000 | 4.595 ms / 11.720 ms |
| Slice 23 Debug AI scaling median at 25000 | 9.42 ms |
| Slice 23 Debug background production-frame peak avg / max at 10000 | 4.732 ms / 14.245 ms |
| Slice 24 Debug AI scaling median at 25000 | 9.79 ms |
| Slice 24 Debug background production-frame peak avg / max at 10000 | 4.810 ms / 13.104 ms |
| Slice 25 Debug AI scaling median at 25000 | 9.52 ms |
| Slice 25 Debug background production-frame peak avg / max at 10000 | 4.834 ms / 12.530 ms |
| Wrap-up Release `collision_scaling_benchmark` Dense MM 10000 | 0.92 ms, 3003 pairs |
| Wrap-up Release `adaptive_threading_analysis` Collision | learned 7203, active true |

The rewritten SIMD bench passed Debug correctness. Release speedup of those live kernels was not re-measured after the rewrite.

---

## Threading / Thread Safety

Coarse pairing stays on the main thread after the middle and far joins. Stance recovery is main-thread only. Scarce-area copies are published by `AIManager` before workers and the coarse step read them. Discovery marking runs on the main thread in `GamePlayState::update`. Collision WorkerBudget timing stays on the broadphase path. `LEARNING_TIME_THRESHOLD_MS` remains 0.9 ms.

---

## Architecture Coherence

| Owner | Contract |
|-------|----------|
| EDM | Facts: need sidecar, actor identity, death records, schedules |
| `Behaviors::` / `CreatureNeed` / `RoleSchedule` / `KinFollow` | NPC decision policy |
| `AIManager` | Batch, command commit, published caches, stance recovery, scarcity copies |
| `BackgroundSimulationManager` | Coarse step; calls the AI owner |
| `GamePlayState` | Play caller for discovery marking |
| `HudController` | Reads discovery bits; does not write them |
| `SocialController` | Forwards social interactions; emotion math stays in behavior code |
| Controllers | Named gameplay domains; they do not own global data |

---

## Integration Impact

- **Save / load:** Version-5 slots restore tracked actors and skip a dead tracked id. Anonymous wildlife still generate. `GamePlayState` save/load stays unwired.
- **HUD / minimap:** Discovery advances from play update, including when the HUD is hidden. Pause skips the mark.
- **Collision benches:** Release pair counts and WorkerBudget learning see live `lastPairs`.
- **SIMD bench:** Times production-shaped kernels. `SIMDMath` remains SSE2 4-wide.

---

## Migration Notes

**Breaking changes:** NONE for public game APIs. Save writer is version 5; versions 1–4 remain readable. Version 4 actor records load with `dead = 0`.

**API changes:** `AIManager::hostileTowardPlayer`; `Behaviors::rawSocialEmotionDeltas`; `VoidLight::DISCOVERY_CHUNK_TILES`; version-5 actor `dead` bit.

**Behavioral changes:** Witness scores; coarse fights; creature hunger; stance recovery; scarcity travel; role schedules; kin follow; death skip on restore; discovery marks from `GamePlayState` even when the HUD is hidden.

---

## Testing Summary

Not re-run for this changelog. Slice gates and the wrap-up Debug runs already passed.

Slice 25 gate: `ninja -C build`; `save_manager_tests` (20 cases); `world_population_tests` (26 cases); `entity_data_manager_tests` (103 cases); `behavior_functionality_tests` (183 cases); `background_simulation_manager_tests` (68 cases); Debug `ai_scaling_benchmark` and `background_simulation_manager_benchmark` met the bars above.

Wrap-up Debug, after the collision, discovery, and social landings (`--log_level=error`):

| Binary | Cases | Result |
| --- | ---: | --- |
| `collision_manager_edm_integration_tests` | 19 | `*** No errors detected` |
| `ai_collision_integration_tests` | 4 | `*** No errors detected` |
| `collision_system_tests` | 46 | `*** No errors detected` |
| `behavior_functionality_tests` | 183 | `*** No errors detected` |
| `hud_controller_tests` | 23 | `*** No errors detected` |
| `world_manager_tests` | 30 | `*** No errors detected` |
| `social_controller_tests` | 47 | `*** No errors detected` |
| `ai_manager_edm_integration_tests` | 75 | `*** No errors detected` |
| `background_simulation_manager_tests` | 68 | `*** No errors detected` |
| `simd_correctness_tests` | 36 | `*** No errors detected` |
| `harvest_controller_tests` | 26 | `*** No errors detected` |
| `game_play_state_tests` | 2 | `*** No errors detected` |

Focused clang-tidy after the CreatureNeed dead-store delete: CRITICAL 0, HIGH 0.

Earlier Branch/PR on this machine, before wrap-up: Debug build passed; `ctest --test-dir build --output-on-failure -LE benchmark` 82/82; cppcheck 0 errors/warnings. ASan/TSan were skipped by request. The game was not launched.

New test sources on the branch include `tests/GamePlayStateTests.cpp` and the expanded behavior, save, population, background, EDM, and SIMD bench coverage.

```bash
ninja -C build
./bin/debug/game_play_state_tests
./bin/debug/behavior_functionality_tests
./bin/debug/background_simulation_manager_tests
./bin/debug/save_manager_tests
```

---

## Future Enhancements (Optional)

1. **Slice 27 persist chain** — scheduled; not started on this branch.
2. **Wrap-up Low leftovers** — slice/minimap wording, per-frame discovery lock, unused Release collision clocks, and a direct `hostileTowardPlayer` test.
3. **Release SIMD of the rewritten bench** — Debug correctness passed; Release speedup of the live kernels was not re-measured.
4. **ASan/TSan** — still part of the documented Branch/PR gate; skipped on this wrap-up by request.

---

## Files Modified (High Signal)

```
src/ai/CreatureNeed.cpp
├─ hunger, scarcity goal, hunt consume     (need policy owner)

src/ai/KinFollow.cpp
├─ pup bind / retarget / Wander fallback

src/ai/RoleSchedule.cpp
├─ time-period home bias

src/managers/AIManager.cpp
├─ witnesses, stance recovery, scarcity publish, social apply

src/managers/BackgroundSimulationManager.cpp
├─ coarse pairing, hunger tick, scarcity walk, kin offset

src/managers/SaveGameManager.cpp
├─ version-5 tracked actors and dead bit

src/managers/EntityDataManager.cpp
├─ death records and session dead-id skip

src/gameStates/GamePlayState.cpp
├─ markPlayerDiscovery after player update

src/managers/CollisionManager.cpp
├─ lastPairs live in Release

tests/performance/SIMDBenchmark.cpp
├─ live 4-wide AI, collision, and particle kernels

tests/GamePlayStateTests.cpp
├─ play-update discovery mark and pause skip

README.md
├─ living-world, save, test count, minimap and GamePlayState links
```

---

## Commit History

```bash
5e8da12f Document the reactive_world branch in the changelog index and README-backed wrap-up notes.
14db5ef5 Close the Slice 25 wrap-up so Release collision counts, GamePlayState discovery, and the live SIMD bench match production.
87cf2602 Schedule slices 27-92 against live owners and lock the controller-domain contract.
db2be382 Record the Slice 25 commit on the slice Status line.
b2be5cff Implement Slice 25 death facts.
f1798943 Record the Slice 24 commit on the slice Status line.
2be5cc09 Implement Slice 24 kin follow.
e7a9dc40 Record the Slice 23 commit on the slice Status line.
301c68b4 Implement Slice 23 role schedules.
7f86083c Record the Slice 22 commit on the slice Status line.
cd21987e Implement Slice 22 scarcity relocation.
178e279d Record the Slice 21 commit on the slice Status line.
8aad7922 Implement Slice 21 stance recovery.
38b97ee2 Record the Slice 20 commit on the slice Status line.
28cd35d6 Implement Slice 20 persist tracked actors.
7c93dda9 Record the Slice 19 commit on the slice Status line.
daeab7f5 Implement Slice 19 creature hunger.
54515816 Record the Slice 18 commit on the slice Status line.
eabb46dc Implement Slice 18 coarse encounters.
24fd2ea1 Move agent reports and scratch logs from .grok to .cursor.
db6a4f19 Move the owning Debug bench from landing review to slice-complete.
863f89bb Record the Slice 17 commit on the slice Status line.
f6a304ef Move controller and rendering contracts into path-scoped rules.
2b0ae17e Implement Slice 17 witnessed scores.
```

### Suggested merge message

```bash
git commit -m "feat(world): land reactive-world slices 17-25 and the Slice 25 wrap-up

- Witnessed scores, coarse encounters, hunger, tracked-actor saves, stance recovery
- Scarcity relocation, role schedules, kin follow, death facts
- Release collision pair counts, GamePlayState discovery, live SIMD bench

Refs: Reactive World"
```

*(Do not commit unless requested — changelog only.)*

---

## References

**Related Documentation:** [`docs/framework-implementation-slices.md`](../docs/framework-implementation-slices.md), [`docs/ai/AIManager.md`](../docs/ai/AIManager.md), [`docs/ai/BehaviorModes.md`](../docs/ai/BehaviorModes.md), [`docs/managers/BackgroundSimulationManager.md`](../docs/managers/BackgroundSimulationManager.md), [`docs/managers/SaveGameManager.md`](../docs/managers/SaveGameManager.md), [`docs/managers/EntityDataManager.md`](../docs/managers/EntityDataManager.md), [`docs/ui/Minimap.md`](../docs/ui/Minimap.md), [`docs/gameStates/GamePlayState.md`](../docs/gameStates/GamePlayState.md), [`docs/world/WorldPopulation.md`](../docs/world/WorldPopulation.md), [`tests/TESTING.md`](../tests/TESTING.md)
**Related Changelogs:** [`changelogs/CHANGELOG_GROK_NATIVE_TOOLING.md`](CHANGELOG_GROK_NATIVE_TOOLING.md)

---

## Changelog Version

**Document Version:** 1.0
**Last Updated:** 2026-12-20
**Status:** Final

---

**END OF CHANGELOG**
