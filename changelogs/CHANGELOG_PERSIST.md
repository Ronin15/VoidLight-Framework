/* Copyright (c) 2025 Hammer Forged Games, All rights reserved. Licensed under the MIT License - see LICENSE file for details */

# Persist — Slices 27–33, shipping ISA, and SIMD standard

**Branch:** `persist`
**Date:** 2026-12-21 → 2026-12-26
**Review Status:** Not reviewed
**Roadmap:** [`docs/framework-implementation-slices.md`](../docs/framework-implementation-slices.md) (Slices 27–33 complete; Slice 39 scheduled next)

---

## Executive Summary

`persist` continues the living-world work after `reactive_world`. A matching save now restores the same map, harvest state, anonymous herds, inventories, clocks, health, and faction stance. Pause writes slot 1. Pause and Main Menu load that slot through `WorldManager::loadWorld` with `populate = false`. Storm and snow send scheduled Idle/Wander NPCs toward buildings. Season moves Adult and Alpha herd homes. Harvest refill is faster in Summer and slower in Winter.

After Slices 27–33, the branch also pinned the shipping ISA. Non-Apple x86 Release and ReleaseSafe compile first-party code for `x86-64-v3` (AVX2 + FMA). Apple Silicon Release uses `-mcpu=apple-m1`. `SIMDMath` stays 4-wide plus a scalar tail. Release defines `NDEBUG`. Finite checks on save and runtime paths use `VoidLight::isFiniteFloat`, because `-ffast-math` can make `std::isfinite` unreliable.

**Impact:**
- ✅ Version-8 slots restore world, inventories, session clock/weather, health, and stance
- ✅ Pause Save and Pause/Main Menu Load use slot 1 and the Slice 27 world path
- ✅ Stormy and Snowy send scheduled NPCs toward cover; hunger and scarcity still outrank shelter
- ✅ Season offsets Adult and Alpha herd homes; pups keep following
- ✅ Harvest refill scale is Spring 1, Summer 2, Fall 1, Winter 0.5
- ✅ First-party Release/ReleaseSafe share the ship ISA; tests and benches now receive those flags
- ✅ SIMD kernels stay 4-wide; bench labels name the ISA and the 4-wide width

---

## Changes Overview

### Scale

| Metric | Value |
|--------|-------|
| Commits | 19 |
| Files changed | 92 |
| Lines added | ~10,437 |
| Lines removed | ~997 |
| Net change | +9,440 |
| Date range | 2026-12-21 → 2026-12-26 |

### Systems Touched

| System | Change Type | Magnitude |
|--------|-------------|-----------|
| Save / load | Version-6 world, version-7 inventory, version-8 session/health/stance | `SaveGameManager.cpp` +1155 |
| World restore | `loadWorld`, harvest restore, herd capture/restore | `WorldPopulation.cpp` +375, `WorldManager.cpp` +129 |
| Play caller | Pause save/load, Loading saved-world path | `GamePlayState.cpp` +205, `PauseState.cpp` +197 |
| AI season / shelter | Weather shelter, SeasonHerd | `SeasonHerd.cpp` +264, `AIManager.cpp` +231 |
| Harvest | Season refill scale, finite scale check | `HarvestRespawn.cpp` +121 |
| SIMD / CMake | Ship ISA, 4-wide kernels, finite helper | `CMakeLists.txt`, `SIMDMath.hpp`, `AIManager`/`CollisionManager`/`ProjectileManager` |
| Tests | Save, world, play, season, SIMD | `tests/` +5079 |
| Docs | Slice 27–33, save layout, ship flags | `docs/` +988 |

---

## Detailed Changes

### 1. Slice 27 — Restore the saved world

Version 6 adds a world tail: generation config, harvestable depletion and remaining respawn, scarce cells, and anonymous herd records. `WorldManager::loadWorld` regenerates from that config with `populate = false` and does not clear dead tracked ids. A matching load restores harvest tiles, timers, scarce cells, and herds, then populate skips a second anonymous generation. An older slot with no world block still generates anonymous animals.

**Files:** `src/managers/SaveGameManager.cpp`, `src/managers/WorldManager.cpp`, `src/world/WorldPopulation.cpp`, `src/world/HarvestRespawn.cpp`

### 2. Slice 28 — Inventories

Version 7 adds an inventory tail keyed by player and Slice 13 actor id. Slot order is the saved physical order, including empty holes. A version-6 slot still loads and seeds starting inventories.

**Files:** `src/managers/SaveGameManager.cpp`, `src/world/WorldPopulation.cpp`, `src/managers/EntityDataManager.cpp`

### 3. Slice 29 — Clocks, health, and stance

Version 8 adds session (hour, day, total game seconds, season, weather), health for the player and living tracked actors, and the 16×16 stance table plus quiet timers. A version-7 slot still loads with empty session, health, and stance blobs.

**Files:** `src/managers/SaveGameManager.cpp`, `src/managers/GameTimeManager.cpp`, `src/managers/AIManager.cpp`

### 4. Slice 30 — Save and load in play

Pause Save writes `SaveGameManager::kCurrentPlaySlot` (1) and stays paused. A write failure opens `pause_save_failed_panel`. Pause Load and Main Menu Load exit play, unload, and enter `LoadingState` with `WorldLoadKind::SavedWorld`. Restore order is discovery, harvest, tracked actors, tracked health, tracked inventories, herds, populate, optional session clock/weather, season-herd un-offset, then stance. After `enter()`, play restores the saved player pack, place, health, standing, and weather.

**Files:** `src/gameStates/PauseState.cpp`, `src/gameStates/LoadingState.cpp`, `src/gameStates/GamePlayState.cpp`, `src/gameStates/MainMenuState.cpp`

### 5. Slice 31 — Weather shelter

`RoleSchedule` owns a weather column. Stormy and Snowy with an authored `Shelter` row move eligible Idle/Wander NPCs. Active NPCs path to a walkable neighbor of a `BUILDING` tile. The coarse step aims at the published settlement and does not request a path. Combat, hunger, and scarcity still outrank shelter. Guard and Villager stay unchanged when they have no Shelter row.

**Files:** `src/ai/RoleSchedule.cpp`, `src/managers/WorldManager.cpp`, `res/data/classes.json`

### 6. Slice 32 — Seasonal herds

`Behaviors::` in `SeasonHerd` owns herd home and wander bias. Adult and Alpha ship `seasonHome` offsets: Spring `(0,0)`, Summer `(256,0)`, Fall `(0,256)`, Winter `(-256,0)`. Pup has no row. Save stores the live pose. Restore recreates the animal at that pose, then `restoreSeasonHerdHome` un-offsets with the live season after animals exist.

**Files:** `include/ai/SeasonHerd.hpp`, `src/ai/SeasonHerd.cpp`, `res/data/animal_roles.json`, `src/gameStates/GamePlayState.cpp`

### 7. Slice 33 — Season and regrowth

`HarvestRespawn` owns a 4-slot refill-rate table. Scale `> 1` refills sooner. Missing or invalid scale is `1`. Tick reads `GameTimeManager::getSeason()` on the main thread. Slice 22 scarcity still reads the live reserve after the scaled refill.

**Files:** `src/world/HarvestRespawn.cpp`, `include/world/HarvestRespawn.hpp`

### 8. Persist review fixes

Older-slot load now un-offsets season-herd homes after animals exist, using the live clock when the session tail is absent. Version-6 world-tail load rejects non-finite generation, scarce-center, and herd-pose floats. `WorldManager::copyBuildingShelterWalkables` has an owner test. Shelter copy reuses `m_shelterSeen`. Wander and Idle call SeasonHerd instead of copying its math.

**Files:** `src/gameStates/GamePlayState.cpp`, `src/managers/SaveGameManager.cpp`, `src/managers/WorldManager.cpp`, `src/gameStates/PauseState.cpp`

### 9. Shipping ISA and Release asserts

`VoidLightProjectFlags` carries first-party flags to `VoidLightObjects`, `main()`, and every test/benchmark that links `VoidLightLib`. Non-Apple Release and ReleaseSafe use `-march=x86-64-v3 -mtune=generic`. Apple Silicon uses `-mcpu=apple-m1`. Apple Intel keeps the compiler default. SDL3 stays on the safe global Release flags. `--gc-sections` is a first-party ELF link option. Release defines `-DNDEBUG`. Debug and ReleaseSafe keep asserts. Profile stays SSE4.2 / `x86-64-v2`.

**Files:** `CMakeLists.txt`, `docs/performance/BuildSafetyControls.md`

### 10. SIMD 4-wide standard

`SIMDMath` remains one 4-wide API plus a scalar tail. AVX2 is the ship ISA; kernels stay 4-wide; `madd()` uses FMA when `__AVX2__` and `__FMA__` are set. Apple Silicon uses NEON via `__ARM_NEON`. Unused SSE4 detection is gone. AI and projectile movement gather four entities with `SIMDMath::set()`. Collision loads four AoS AABBs with `load4`, transposes to SoA, and tests overlap 4-wide. Bench strings are `AVX2 ISA, 4-wide kernels (x86-64)`, `SSE2 ISA, 4-wide kernels (x86-64)`, `NEON, 4-wide kernels (ARM64)`, and `Scalar (no SIMD)`.

**Files:** `include/utils/SIMDMath.hpp`, `src/managers/AIManager.cpp`, `src/managers/CollisionManager.cpp`, `src/managers/ProjectileManager.cpp`, `tests/performance/SIMDBenchmark.cpp`

### 11. Finite checks and capture default

`include/utils/FloatBits.hpp` adds `VoidLight::isFiniteFloat` for float and double by inspecting IEEE exponent bits. Save, settings, health, session clock, and harvest scale checks use that helper. `captureWorldSave` defaults `out.config` when no world is loaded.

**Files:** `include/utils/FloatBits.hpp`, `src/managers/SaveGameManager.cpp`, `src/world/WorldPopulation.cpp`

---

## Architecture Coherence

| Owner | Contract |
|-------|----------|
| `SaveGameManager` | Returns blobs. Writer version 8. Versions 1–8 load. |
| `WorldManager` | `loadWorld` regenerates with `populate = false`. `copyGenerationConfig` is false when no world is loaded. |
| `WorldPopulation` | Capture and restore of world, herds, actors, inventories, health. |
| `HarvestRespawn` | Depletion records, scarce cells, season refill scale. |
| `GamePlayState` | Production save/load caller and restore order. |
| `RoleSchedule` | Weather shelter eligibility and travel. |
| `SeasonHerd` | Seasonal herd home and wander bias. |
| `VoidLightProjectFlags` | First-party compile and link flags. |

---

## Integration Impact

- **LoadingState:** saved load calls `loadWorld`; a new game still calls `loadNewWorld`.
- **PauseState / MainMenuState:** save and load invoke `GamePlayState`. They do not copy restore rules.
- **AIManager / BackgroundSimulationManager:** shelter and season-herd goals publish on the existing Active and coarse paths.
- **WorldResourceManager:** still only schedules `HarvestRespawn::tick`.
- **Tests and benches:** header-only `SIMDMath` now instantiates the same ISA as the shipping library.

---

## Migration Notes

**Breaking changes:** Non-Apple x86 Release and ReleaseSafe binaries require AVX2 / `x86-64-v3`. Older CPUs can fail with `SIGILL`.

**API changes:**
- `WorldManager::loadWorld` takes `WorldGenerationConfig` and regenerates with `populate = false`.
- `SaveGameManager` writer version is 8.
- `Behaviors::` SeasonHerd names are public.
- `VoidLight::isFiniteFloat` is the finite-check helper for first-party code.

**Behavioral changes:**
- A matching save restores world, herds, inventories, clocks, health, and stance.
- Versions 1–7 still load. A version-6 slot seeds starting inventories. A version-7 slot loads with empty session, health, and stance blobs.
- Release strips `assert()`.
- Pause save failure shows a dialog instead of ignoring the write.

---

## Testing Summary

Not re-run for this changelog (user-confirmed already tested).

Earlier on this branch, at `8e7fa976`, the Branch/PR gate ran without ASan or TSan:

- Debug build and `VoidLight_Template` smoke test passed
- `ctest --test-dir build --output-on-failure -LE benchmark` — 83/83
- Focused clang-tidy: 0 critical, 0 high
- cppcheck: 0 errors, 1 warning on unused `copyGenerationConfig()` (later checked by `captureWorldSave`)
- Release benches other than SIMD AI movement passed
- Release SIMD `BenchmarkAIMovementIntegration` failed at 0.512x / 0.507x while the bench TU compiled without the ship ISA

After that gate, shipping flags, SIMD kernels, finite checks, and capture default landed. Targeted Release tests later passed, including `simd_correctness_tests` (36), `save_manager_tests` (38), and `world_population_tests` (44). The full Branch/PR gate, ASan, TSan, and the Release SIMD bench were not re-run after those later commits.

New or changed test sources include `tests/SaveManagerTests.cpp`, `tests/world/WorldPopulationTests.cpp`, `tests/GamePlayStateTests.cpp`, `tests/LoadingStateTests.cpp`, `tests/resources/WorldResourceManagerTests.cpp`, `tests/BehaviorFunctionalityTest.cpp`, and `tests/performance/SIMDBenchmark.cpp`.

```bash
ninja -C build
./bin/debug/save_manager_tests
./bin/debug/world_population_tests
./bin/debug/world_manager_tests
./bin/debug/world_resource_manager_tests
./bin/debug/game_play_state_tests
./bin/debug/loading_state_tests
./bin/debug/behavior_functionality_tests
./bin/debug/simd_correctness_tests
```

---

## Future Enhancements

1. **Re-run the Branch/PR gate** — ASan, TSan, and Release benches, including SIMD AI movement, after the ship-ISA and 4-wide kernel commits.
2. **Slice 30 interactive confirmation** — play-check Pause save/load in `VoidLight_Template`. The slice Status is Complete; the interactive box is still open.
3. **Slice 39 coarse forage shed** — next scheduled slice after this persist/season close.

---

## Files Modified (High Signal)

```
src/managers/SaveGameManager.cpp
├─ version-6 world, version-7 inventory, version-8 session/health/stance
├─ finite validation through isFiniteFloat

src/world/WorldPopulation.cpp
├─ capture/restore world, herds, inventories, health
├─ default generation config when no world is loaded

src/managers/WorldManager.cpp
├─ loadWorld with populate = false
├─ copyGenerationConfig, shelter walkable copy

src/gameStates/GamePlayState.cpp
├─ saved-load restore order and season-herd un-offset

src/gameStates/PauseState.cpp
├─ Save / Load slot 1 and save-failed dialog

src/ai/SeasonHerd.cpp
├─ seasonal herd home, wander bias, restore un-offset

src/ai/RoleSchedule.cpp
├─ Stormy/Snowy shelter eligibility and travel

src/world/HarvestRespawn.cpp
├─ season refill scale 1 / 2 / 1 / 0.5

CMakeLists.txt
├─ VoidLightProjectFlags, ship ISA, Release NDEBUG

include/utils/SIMDMath.hpp
├─ 4-wide API comments; unused SSE4 detection removed

include/utils/FloatBits.hpp
├─ bit-level isFiniteFloat
```

---

## Commit History

```bash
9948b5e1 Default captured world config when no world is loaded.
8632fce9 Keep finite checks valid under Release -ffast-math.
e31e10c3 Standardize SIMD on 4-wide kernels and the ship ISA.
c0b8e08b Pin shipping ISA flags and strip Release asserts.
8e7fa976 Fix persist review findings for restore, save validation, and shelter copy.
1bb8f0c8 Record the Slice 33 commit on the slice Status line.
7c8e39ea Implement Slice 33 season and regrowth.
960a89fd Record the Slice 32 commit on the slice Status line.
84850234 Implement Slice 32 seasonal herds.
70cc5f69 Record the Slice 31 commit on the slice Status line.
35e1c4e1 Implement Slice 31 weather shelter.
cfd65115 Record the Slice 30 commit on the slice Status line.
f2b407ba Implement Slice 30 save and load in play.
6c557e08 Record the Slice 29 commit on the slice Status line.
b440eee7 Implement Slice 29 clocks, health, and stance.
0a9af07f Record the Slice 28 commit on the slice Status line.
765e7ef7 Implement Slice 28 inventories.
a255ea76 Record the Slice 27 commit on the slice Status line.
30802d2c Implement Slice 27 restore the saved world.
```

### Suggested merge message

```bash
git commit -m "feat(persist): land slices 27-33, shipping ISA, and 4-wide SIMD

- Version-8 save/load restores world, inventories, clocks, health, and stance
- Weather shelter, seasonal herds, and season-scaled harvest refill
- AVX2 ship ISA, 4-wide SIMDMath, Release NDEBUG, bit-level finite checks

Refs: Persist"
```

*(Do not commit unless requested — changelog only.)*

---

## References

**Related Documentation:** [`docs/framework-implementation-slices.md`](../docs/framework-implementation-slices.md), [`docs/managers/SaveGameManager.md`](../docs/managers/SaveGameManager.md), [`docs/world/WorldPopulation.md`](../docs/world/WorldPopulation.md), [`docs/gameStates/GamePlayState.md`](../docs/gameStates/GamePlayState.md), [`docs/gameStates/PauseState.md`](../docs/gameStates/PauseState.md), [`docs/ai/SeasonHerd.md`](../docs/ai/SeasonHerd.md), [`docs/ai/BehaviorModes.md`](../docs/ai/BehaviorModes.md), [`docs/managers/WorldResourceManager.md`](../docs/managers/WorldResourceManager.md), [`docs/performance/BuildSafetyControls.md`](../docs/performance/BuildSafetyControls.md), [`docs/utils/SIMDMath.md`](../docs/utils/SIMDMath.md)
**Related Changelogs:** [`changelogs/CHANGELOG_REACTIVE_WORLD.md`](CHANGELOG_REACTIVE_WORLD.md)

---

## Changelog Version

**Document Version:** 1.0
**Last Updated:** 2026-12-26
**Status:** Final

---

**END OF CHANGELOG**
