/* Copyright (c) 2025 Hammer Forged Games, All rights reserved. Licensed under the MIT License - see LICENSE file for details */

# Grok Native Tooling — Core-Scale Slices and Gate Contract

**Branch:** `cursor/grok-native-tooling`
**Date:** 2026-12-17 → 2026-12-18
**Review Status:** Not reviewed
**Roadmap:** [`docs/framework-implementation-slices.md`](../docs/framework-implementation-slices.md) (Slices 6.1, 7–16, 26)

---

## Executive Summary

`cursor/grok-native-tooling` continues the living-world work after `emergent_play`. Harvestable nodes respawn, NPCs choose motives and return to a home role, GamePlayState shows a production minimap, Background-tier creatures keep living on a coarse clock, full forage packs shed Material, monsters and animals have their own faction ids and spawn on world load, weather intensity scales particle emission, and version-3 saves persist player faction standing.

The same branch retargets the repo to Grok-native rules, agents, and skills, then tightens the Branch/PR contract: CMake chooses Debug or Release, leftover runners launch an already-built binary, and the core suite is CTest with benchmark labels excluded. After that gate, inventory validity moved under the existing inventory mutex, Branch/PR cppcheck and clang-tidy warning/performance/critical/high findings were fixed, and a rejected harvest commit now restores a successful forage shed.

Wildlife and monsters now draw named atlas strips instead of the unmapped default slot. Travel speeds sit nearer the player and villagers, and the README Art section credits each bundled source.

**Impact:**
- ✅ Depleted harvestables respawn with tile, collision, and path-weight restore
- ✅ Staggered selector preempts Flee / Attack / Forage and restores the home role
- ✅ GamePlayState minimap with discovery save/load keyed by `worldId`
- ✅ Coarse simulation at 10 Hz in the middle band and about 1 Hz for far tracked individuals
- ✅ Full forage packs shed Material; a rejected commit restores that shed
- ✅ Wildlife populate on load; per-creature player relation for Monster and Animal
- ✅ Version-3 saves store 16 faction standing scores
- ✅ Leftover runners launch already-built binaries; Branch/PR core suite is `ctest --test-dir build --output-on-failure -LE benchmark`
- ✅ Animals and monsters use atlas `textureId` strips; README credits the art sources

---

## Changes Overview

### Scale

| Metric | Value |
|--------|-------|
| Commits | 28 |
| Files changed | 328 |
| Lines added | ~14,444 |
| Lines removed | ~6,865 |
| Net change | +7,579 |
| Date range | 2026-12-17 → 2026-12-18 |

### Systems Touched

| System | Change Type | Magnitude |
|--------|-------------|-----------|
| AI / behaviors | Selector, forage shed/restore, coarse harvest commit | `AIManager.cpp` +750, behaviors and executors |
| Background simulation | Coarse step, rates, emotion contagion | `BackgroundSimulationManager.cpp` +573 |
| World / population | Respawn, discovery, wildlife spawn | `src/world/` +481 |
| HUD / save | Minimap, discovery blob, standing blob | `HudController.cpp` +486, `SaveGameManager.cpp` +191 |
| EDM | Identity sidecar, inventory lock, wildlife scores | `EntityDataManager.cpp` +320 |
| Particles | Weather intensity scales emission | `ParticleManager.cpp` +64 |
| Tests | Slice coverage and concurrent inventory | `tests/` several thousand lines |
| Tooling | Grok-native agents/skills; runners; CTest labels | `.cursor/`, `tests/test_scripts/` |
| Atlas / wildlife art | Creature strips, speeds, credits | `res/img/atlas.png`, `res/data/atlas.json`, `species.json`, `monster_types.json` |

---

## Detailed Changes

### 1. Grok-native rules, agents, and skills

Claude and Copilot agent/rule files left the tree. Project skills moved into `.cursor/skills/`. The design → implement → review loop is read-only plan, one production writer, and a landing review before commit. Rule and code conflicts are decided by correctness, best practice, efficiency, and speed.

**Files:** `AGENTS.md`, `.cursor/agents/`, `.cursor/rules/`, `.cursor/skills/`, `.gitignore`

### 2. Slice 6.1 — Harvestable respawn

`HarvestRespawn` ticks on the main thread from `WorldResourceManager::update`. Restore writes the snapshotted obstacle through `WorldManager` and marks pathfinding dirt; `PathfinderManager::update()` rebuilds dirty rows on a copy, then publishes. `NPC_HARVEST_RESERVE` stays 1. `PathfinderManager::setAllowDiagonal` / `setMaxIterations` no longer write the published grid.

**Files:** `src/world/HarvestRespawn.cpp`, `src/managers/WorldResourceManager.cpp`, `src/managers/WorldManager.cpp`, `src/managers/PathfinderManager.cpp`

### 3. Slice 7 — Autonomous decision layer

`Behaviors::selectBehaviorIfNeeded` runs in the fused AI loop with stagger 8, hysteresis 0.15, and a 2 s cooldown. Motives are Flee, Attack, Forage, and Home. `assignBehavior` records `homeRole`; `restoreHomeRole` is the Forage-exit owner. A live Forage episode holds while its motive is above 0. Civilian NPCs skip unconditional player Attack; merchants return toward `need.home`.

**Files:** `src/ai/BehaviorExecutors.cpp`, `src/managers/AIManager.cpp`, `include/managers/AIManager.hpp`

### 4. Slice 8 — Production minimap

`HudController` owns a 9×9 chunk minimap. Discovery is a packed bit grid on `WorldData` (chunk edge 8). Pause hides the panel through `setVisible`. Save version 2 added a discovery tail keyed by `worldId`. Interactive visual confirmation was recorded in `VoidLight_Template`.

**Files:** `src/controllers/ui/HudController.cpp`, `src/world/WorldDiscovery.cpp`, `src/managers/SaveGameManager.cpp`

### 5. Slices 9, 13, 14, 26 — Background simulation and load

Slice 9 started Background-tier patrol and need. Slice 13 replaced that with one coarse step: need, emotional decay, and the selector, then a straight-line move. Middle band is 10 Hz. Far tracked individuals run about 1 Hz. Far anonymous creatures stay at 0 Hz. `ActorIdentity` names the individual; spawn policy writes tracked identity. Slice 14 scales social and contagion emotion deltas by personality and writes allied fear onto nearby receivers, including Hibernated ones, without waking them. Slice 26 reworked `background_simulation_manager_benchmark` to time mixed middle, far tracked, and far anonymous populations. The later coarse-step fix meets the Debug 10 ms average / 20 ms max bar at those mixed counts.

**Files:** `src/managers/BackgroundSimulationManager.cpp`, `include/managers/EntityDataTypes.hpp`, `src/world/NpcSpawn.cpp`, `tests/managers/BackgroundSimulationManagerBenchmark.cpp`

### 6. Slice 10 and harvest shed restore

A capacity miss on the main-thread harvest commit sheds `ResourceCategory::Material` through `Behaviors::consumeForHarvest`. Currency, equipment, consumables, ammunition, and quest items stay. After `26eaa68f`, a successful shed no longer clears need, `"consumed"` waits for a yield, and a `HarvestCommit::commit` reject restores the shed through `Behaviors::restoreHarvestShed`. Two full packs on one node, player harvest of the NPC target, and an NPC reserve reject are covered in `behavior_functionality_tests`.

**Files:** `src/ai/behaviors/ForageBehavior.cpp`, `src/managers/AIManager.cpp`, `include/ai/BehaviorExecutors.hpp`, `tests/BehaviorFunctionalityTest.cpp`

### 7. Slices 11 and 15 — Wildlife factions and population

Monster faction id is 14; animal faction id is 15. Monster rows are Hostile toward humanoid factions 0–13. `recordPlayerIncident` writes a per-creature score for Monster and Animal and does not move humanoid standing. World load places capped wildlife on the existing populate path inside the 256 cap. Monsters and predators get a tracked identity; other animals stay anonymous. A wolf starts Hostile and a deer starts Neutral from kind data.

**Files:** `src/world/WorldPopulation.cpp`, `src/managers/AIManager.cpp`, `res/data/monster_types.json`, `res/data/animal_roles.json`

### 8. Slice 12 — Weather particle intensity

Weather variant stays keyed by `WeatherType`. Emission scales by `clamp(intensity, 0, 2)`. Rainy (0.7) and Stormy (1.0) both stay HeavyRain. Windy particle names map; `WeatherEvent::forceWeatherChange` is gone.

**Files:** `src/managers/ParticleManager.cpp`, `src/events/ParticleEffectEvent.cpp`, `src/events/WeatherEvent.cpp`

### 9. Slice 16 — Persist player standing

Save version 3 writes discovery, then 16 faction standing scores, keyed by `worldId`. Versions 1 and 2 still load. Restore replaces the 16 scores. Wildlife scores stay unsaved. `SaveGameManager` returns blobs and does not call WorldManager or AI. There is still no production pause-menu save caller.

**Files:** `src/managers/SaveGameManager.cpp`, `src/managers/AIManager.cpp`, `tests/SaveManagerTests.cpp`

### 10. Already-built binaries and CTest

Leftover `run_*.sh` / `run_*.bat` and Valgrind runners no longer invoke cmake/ninja, read `CMakeCache.txt`, or take `--release` / `--debug`. They locate `bin/{debug,release,profile,releasesafe}` and pick the newest mtime. `tests/CMakeLists.txt` labels benchmark executables `benchmark`. Branch/PR core suite text is `ctest --test-dir build --output-on-failure -LE benchmark`.

**Files:** `tests/test_scripts/find_built_binary.sh`, `tests/test_scripts/find_built_binary.bat`, `tests/CMakeLists.txt`, `AGENTS.md`, `tests/TESTING.md`

### 11. Inventory flags race and static analysis

`InventoryData::isValid()` raced unlocked against `flags |= FLAG_DIRTY`. Validity now stays under `m_inventoryMutex`. Add and query still take that mutex once. cppcheck uninitialized `AISpatialGrid::Entry::edmIndex`, unused `selectBehaviorIfNeeded` return, and `getMonsterTypeIds()` / `getSpeciesIds()` const-ref returns are fixed. clang-tidy dead `next = current`, FontManager string append, and UIManager theme copies are fixed. Style and clang-tidy lows were left.

**Files:** `src/managers/EntityDataManager.cpp`, `include/managers/EntityDataManager.hpp`, `include/ai/internal/AISpatialGrid.hpp`, `src/managers/AIManager.cpp`, `src/managers/FontManager.cpp`, `src/managers/UIManager.cpp`

### 12. Branch-review tooling follow-up

Windows `find_built_binary.bat` now keeps the newest `LastWriteTimeUtc` across the four config dirs. README, TESTING.md, TROUBLESHOOTING.md, GPU bench catalog names, `.grok/tmp` scratch paths, the Windows test task, and memory-profiler binary discovery match the live commands.

**Files:** `tests/test_scripts/find_built_binary.bat`, `README.md`, `tests/TESTING.md`, `.cursor/skills/voidlight-benchmark-regression/references/benchmarks.md`

### 13. Wildlife and monster atlas sprites

`atlas.json` now has `wolf`, `bear`, `deer`, `rabbit`, `goblin`, `skeleton`, `slime`, and `dragon`. Each strip is two frames so the hardcoded idle-1 / move-2 loader can slice `atlasW / 2`. Animal frames face right, matching `NPCRenderController` (`FLIP_NONE` when `vx > 0`). Bear is 50×26, rabbit 30×24, and slime 42×18. Rabbit uses run frames that stay inside their cells. `species.json` and `monster_types.json` `baseMoveSpeed` values dropped toward the player (120) and villagers (100): rabbit 125, deer 115, wolf 105, goblin 80. Fallback registry speeds in `EntityDataManager` match. README Art lists each source, author, and license, including Pipoya's no-redistribute tileset terms.

**Files:** `res/img/atlas.png`, `res/data/atlas.json`, `res/data/species.json`, `res/data/monster_types.json`, `src/managers/EntityDataManager.cpp`, `README.md`

---

## Threading / Thread Safety

Inventory create, destroy, wipe, add, and query share `m_inventoryMutex`. Public `isValidInventoryIndex` takes that lock; locked helpers run only while it is already held. Harvest shed and restore stay on the main thread in `commitQueuedHarvests`. Coarse forage enqueues on workers and commits after the background batches join. Pathfinding dirty-row rebuilds still copy, join WorkerBudget batches, then publish.

---

## Migration Notes

**Breaking changes:** Save writers emit version 3. Versions 1 and 2 still load. Leftover test scripts no longer accept `--release`, `--debug`, `--clean`, or `--clean-all`.
**API changes:** `getMonsterTypeIds()` and `getSpeciesIds()` return `const std::vector<std::string>&`. Public `isValidInventoryIndex` is no longer an inline unlocked read. Pathfinder published-grid setters are gone.
**Behavioral changes:** Harvestables respawn. NPCs select motives. Full forage packs shed Material and restore that shed if the commit rejects. Worlds spawn wildlife. Weather intensity changes emission rate. Minimap discovery and faction standing persist in the save blob when a caller writes version 3. Animals and monsters draw their atlas strips and move at the lowered `baseMoveSpeed` values.

---

## Testing Summary

Not re-run for this changelog. Slice-complete gates on the branch ran `ninja -C build` and the named Boost.Test executables recorded on each slice status. The harvest restore landing ran:

```bash
ninja -C build
./bin/debug/behavior_functionality_tests --run_test=ForageBehaviorTests/ForageOreFullInventoryConsumesAndHarvests --run_test=ForageBehaviorTests/ForageGoldFilledInventoryDoesNotDepleteNode --run_test=ForageBehaviorTests/HarvestArbitrationPrefersLowestHarvesterIndex --run_test=ForageBehaviorTests/TwoFullPacksSameNodeRestoresLoserShed --run_test=ForageBehaviorTests/PlayerHarvestBeforeFullPackNpcCommitRestoresShed --run_test=ForageBehaviorTests/PlayerHarvestOfReserveRejectsFullPackNpcCommitRestoresShed
./bin/debug/ai_manager_edm_integration_tests --run_test=HarvestableSnapshotTests/ActiveFullInventoryConsumesThenHarvests --run_test=HarvestableSnapshotTests/BackgroundFullInventoryDoesNotConsume
./bin/debug/harvest_controller_tests --run_test=HarvestCommitTests/PlayerAndNpcHarvestSameNodeOnlyOnce
```

Those cases reported no errors. After the atlas landing:

```bash
ninja -C build
./bin/debug/entity_data_manager_tests
./bin/debug/resource_template_manager_json_tests
./bin/debug/world_population_tests
./bin/debug/ai_manager_edm_integration_tests
./bin/debug/behavior_functionality_tests
```

Those executables reported no errors. The Branch/PR gate (`ctest --test-dir build --output-on-failure -LE benchmark`, cppcheck, clang-tidy, ASan, TSan, Release benches) was not re-run after the later inventory, harvest, tooling, and atlas commits.

New or expanded test sources include `tests/BehaviorFunctionalityTest.cpp`, `tests/managers/BackgroundSimulationManagerTests.cpp`, `tests/managers/AIManagerEDMIntegrationTests.cpp`, `tests/SaveManagerTests.cpp`, `tests/controllers/HudControllerTests.cpp`, `tests/world/WorldPopulationTests.cpp`, and `tests/resources/WorldResourceManagerTests.cpp`.

---

## Future Enhancements (Optional)

1. **Slice 17 witnessed scores** — next scheduled slice; not started on this branch.
2. **Production save caller** — version-3 discovery and standing round-trip in tests; GamePlayState still has no save path.
3. **`.cursor/rules/managers.mdc` harvest sentence** — still describes the failed-shed abandon path only; rule edits stay with the owner.
4. **Branch/PR re-run** — inventory TSan, ASan leftovers, and Release benches after the later commits.

---

## Files Modified (High Signal)

```
src/managers/AIManager.cpp
├─ selectBehaviorIfNeeded / commitQueuedHarvests   (selector, shed, restore)
src/managers/BackgroundSimulationManager.cpp
├─ coarse step                                     (10 Hz / ~1 Hz, forage commit)
src/managers/EntityDataManager.cpp
├─ inventory mutex / ActorIdentity                 (validity under lock)
├─ fallback wildlife speeds                        (match species.json / monster_types.json)
res/img/atlas.png
├─ creature strips                                 (wolf, bear, deer, rabbit, goblin, skeleton, slime, dragon)
src/world/HarvestRespawn.cpp
├─ tick                                            (node and obstacle restore)
src/world/WorldPopulation.cpp
├─ wildlife                                        (capped spawn)
src/controllers/ui/HudController.cpp
├─ minimap                                         (9×9 discovery view)
src/managers/SaveGameManager.cpp
├─ version 3                                       (discovery + standing)
tests/test_scripts/find_built_binary.sh|.bat
├─ newest mtime                                    (already-built binary)
```

---

## Commit History

```bash
cd02b61a Pack wildlife and monster sprites into the atlas and slow their travel speeds.
8c6897be branch changelog
3a704a2e Align leftover runners and docs with the already-built binary contract.
26eaa68f Restore a forage shed when the harvest commit is rejected.
2c5c0496 Close the inventory flags race and the Branch/PR static-analysis findings.
d4874d18 Run already-built test binaries and make CTest the core suite.
36ead75e Implement Slice 16 persist player standing.
0fd2fa47 Implement Slice 15 wildlife population.
4d7cc612 Measure the coarse step and keep Debug frame times inside the hot-path bar.
99f6e9ae Implement Slice 14 emotion policy.
714d4191 Implement Slice 13 actor identity and distance rates.
31d1bfa6 roadmap update
c95612bf Record visual confirmation for the action HUD and minimap.
770729cf Implement Slice 12 weather particle intensity.
5b7cc38d Let review overlap the next slice's design, and drop leftover Claude and Copilot configs.
f212f972 Implement Slice 8 production minimap.
300ca75d Hold a live Forage episode against loyalty home-restore.
cc74055b Implement Slice 11 monster and animal faction ids.
c012d85b Implement Slice 10 NPC inventory consumption.
415089ef Implement Slice 9 background-tier simulation.
96d48066 Schedule core-scale slices ahead of the feature and controller pass.
81c2adc1 updated git ignore to remove claude ignore
f848bea4 Implement Slice 7 autonomous decision layer.
52b4348c Implement Slice 6.1 harvestable respawn.
69d15f58 Decide rule and code conflicts by correctness, best practice, efficiency, and speed.
3a0da30d Align the design, implement, and review loop with a read-only plan and landing review.
bdd6891d Add concise Grok-native rules and agents, and retarget references to them.
1c71cfa2 Move project skills into .cursor and remove the Claude agent and rule files.
```

### Suggested merge message

```bash
git commit -m "feat(world): land core-scale slices and the already-built test contract

- Harvest respawn, selector, minimap, coarse simulation, forage shed/restore
- Wildlife factions and population, weather intensity, version-3 standing saves
- Grok-native rules; leftover runners launch built binaries; CTest core suite

Refs: Grok Native Tooling"
```

*(Do not commit unless requested — changelog only.)*

---

## References

**Related Documentation:** [`docs/framework-implementation-slices.md`](../docs/framework-implementation-slices.md), [`docs/ai/AIManager.md`](../docs/ai/AIManager.md), [`docs/ai/BehaviorModes.md`](../docs/ai/BehaviorModes.md), [`docs/managers/BackgroundSimulationManager.md`](../docs/managers/BackgroundSimulationManager.md), [`docs/managers/SaveGameManager.md`](../docs/managers/SaveGameManager.md), [`docs/ui/Minimap.md`](../docs/ui/Minimap.md), [`docs/world/WorldPopulation.md`](../docs/world/WorldPopulation.md), [`tests/TESTING.md`](../tests/TESTING.md)
**Related Changelogs:** [`changelogs/CHANGELOG_EMERGENT_PLAY.md`](CHANGELOG_EMERGENT_PLAY.md)

---

## Changelog Version

**Document Version:** 1.0
**Last Updated:** 2026-12-18
**Status:** Draft

---

**END OF CHANGELOG**
