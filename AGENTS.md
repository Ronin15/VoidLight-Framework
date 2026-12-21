# VoidLight-Framework

Match existing subsystem patterns and fix root causes. If the user names a file, stay in it unless they approve spillover.

Instruction order: user → this file → the `.cursor/rules/*.mdc` for paths you touch → the subsystem's code → general style. Glob rules auto-attach; if one is missing before an edit, read it. Do not copy a rule into another file.

## Decision criteria

When a rule and the live code disagree, or two valid shapes compete, decide in this order: correctness, best practice, efficiency, speed. Correctness is the behavior the contract requires. Best practice is the existing owner and pattern. Efficiency is work, allocation, and cache behavior. Speed is the resulting hot path. Do not keep a shape because it is what the code does today, or because the edit is smaller. Make the call and report it. The owner decides scope added or dropped, gameplay behavior, and rule edits.

| Paths | Rule |
| --- | --- |
| `include/ai/`, `src/ai/`, `*Behavior*`, `*AIManager*` | `.cursor/rules/ai.mdc` |
| `include/managers/`, `src/managers/`, `include/world/`, `src/world/` | `.cursor/rules/managers.mdc` |
| `include/controllers/`, `src/controllers/` | `.cursor/rules/controllers.mdc` |
| `include/controllers/ui/`, `src/controllers/ui/` | `.cursor/rules/ui-controllers.mdc` |
| `include/gpu/`, `src/gpu/`, `res/shaders/`, `*GPUSceneRecorder*`, `*GameEngine*`, `include/gameStates/`, `src/gameStates/`, `include/controllers/render/`, `src/controllers/render/`, `*DayNightController*`, `*Camera*` | `.cursor/rules/rendering.mdc` |
| `tests/` | `.cursor/rules/tests.mdc` (+ `tests-ai.mdc` / `tests-managers.mdc`) |
| `*SIMD*` | `.cursor/rules/simd.mdc` |

Performance-oriented and data-oriented: memory safety, cache efficiency, low latency, few allocations, deterministic behavior.

## Workflow

- Read the path you will change and match the subsystem pattern. Trace ownership, hot paths, and participating managers in code first.
- Targeted fixes. No compatibility overloads, ad-hoc safety layers, or new abstractions unless the task requires them.
- When behavior changes, update production and tests together. Before finishing, run the most targeted build or test and state what you verified.
- A numbered slice is a full feature: runtime, docs, tests, acceptance (`docs/framework-implementation-slices.md`). **game-systems-architect** reviews each landing before its commit.

## Routing

Core loop for one unit: design → implement → review → commit. The main session coordinates. It does not design the change or walk the module. It rejects a hot-path plan that does not name the remaining cost with `file:line`. It rejects a plan that does not name the owning path for each new type, field, policy, and mutation, using Feature paths. The spawn prompt is the handoff: the slice item, the source paths, and any finding. Agents live in `.cursor/agents/`. Skills live in `.cursor/skills/`.

The slice holds intent only: goal, foundation, constraints, checklist, acceptance. Design and review return their text. The main session saves it under `.cursor/reports/` (gitignored). Implement writes `<topic>-landing.md` there. Write `.cursor/reports/handoffs.md` only to resume a paused unit in a later session. Scratch logs, sanitizer captures, and gate stdout go in `.cursor/tmp/` (gitignored). Do not write those files to OS `/tmp`. After the commit, the slice Status is one line: Complete, the landed decision, and the commit. A residual that can fail a test becomes a checklist item on the next slice that touches that contract. An adjudicated won't-fix goes in `docs/review-non-issues.md`.

Spawn **systems-integrator** before design of the first slice in a scheduled batch, and before a slice that crosses systems one landing review will not see together. Pass the slice items and the source paths. Save `.cursor/reports/<batch>-integrator.md`. Re-run it when live owners changed since that map, or when the next slice touches a contract the map did not cover. A one-file fix with no ownership or contract change skips this pass. Design does not start until that required report is saved.

Spawn **cpp-design-specialist** once per commit-sized unit whose ownership, lifecycle, or structure is open. Pass the files, the open questions, and the integrator report path when that pass was required. Save the plan, then spawn **game-engine-specialist** with that path, the overrides, and the test commands. A one- or two-file fix with no open design skips design. One implement agent, and it is the only production writer. Spawn **game-systems-architect** on that landing before commit, and pass the files. Save the report. A High or a contract-level Medium goes back to implement, then one review of the fixed files. Low findings ship with the docs pass and do not start a second review. An open choice goes back to design. A finding that is not fixed becomes a checklist item. Reject a design that started without a required integrator report, or that breaks a contract that report named.

On every spawn, overlap read-only work. Review, design, **docs-specialist**, and **systems-integrator** do not write production code, so they may run together when they do not write the same file. While a unit is in review, start design of the next scheduled unit when that design does not depend on a finding still open in the review. If the review returns a High or a contract Medium in files that design read, drop that plan and design again after the fix commits. Implement of the next unit waits until the previous unit's production changes are committed. Do not design and implement the same unit in parallel. If implement is red, fix before review.

A large landing uses more than one review agent only when its diff partitions into file sets that do not share a write and do not share a contract (a type, cache, event, or lifecycle both sides change). Pass each reviewer its file list. The main session merges the findings. A shared contract stays with one reviewer.

**cpp-debug-specialist** takes the failing command and the first error block. **docs-specialist** runs after the slice's code has landed and may overlap the next unit's design. **systems-integrator** maps live contracts before the design that needs them. It is not a phase of every slice. **quality-engineer** for a requested gate, and for the owning Debug bench when slice-complete requires it. Run the Branch/PR gate once before main, and once before the next feature/controller batch.

Work inline for one or two files with no ownership, lifecycle, or EDM-AI contract change, unless a specialist was asked for. Stop at the requested phase. One commit per unit. The owner pushes.

On request only: `voidlight-quality-check`, `voidlight-benchmark-regression`, `voidlight-build-validate`, `voidlight-memory-profiler`, `voidlight-dependency-analyzer`, `voidlight-benchmark-report`, `voidlight-changelog-generator`, `voidlight-test-suite-generator`. A hot-path slice-complete still runs that slice's owning Debug bench. Branch/PR before main still runs Release benches.

## Commands

```bash
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug && ninja -C build
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build
ninja -C build app
./bin/debug/VoidLight_Template
./bin/debug/<test_executable> [--list_content] [--run_test="TestCase*"]
./bin/release/<test_executable> [--list_content] [--run_test="TestCase*"]
```

CMake chooses Debug or Release. Configure and build first, then run the matching binary. Scripts do not take `--release` or `--debug`. Scripts do not invoke cmake or ninja, and they do not read `build/CMakeCache.txt`.

### Sanitizers

ASan and TSan are mutually exclusive. Delete `build/CMakeCache.txt` when switching.

```bash
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=address -fno-omit-frame-pointer -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" -DUSE_MOLD_LINKER=OFF && ninja -C build
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=thread -fno-omit-frame-pointer -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread" -DUSE_MOLD_LINKER=OFF && ninja -C build
export TSAN_OPTIONS="suppressions=$(pwd)/tests/tsan_suppressions.txt"
```

Gates (`docs/framework-implementation-slices.md`):

- **Per-change:** `ninja -C build` or `ninja -C build app`, plus the named Boost.Test executable.
- **Slice complete:** `ninja -C build`, then the Boost.Test executables covering the slice. A hot-path slice also runs the owning Debug bench and meets the time bar in Performance and Threading.
- **Landing review:** **game-systems-architect** on that landing before its commit. A second pass covers the fixed files only after a High or a contract-level Medium. Fixes fold into the commit.
- **Branch/PR:** `ctest --test-dir build --output-on-failure -LE benchmark`; cppcheck, clang-tidy, ASan, TSan; Release benches. Run this once before main, and once before the next feature/controller batch, not on each slice. Slice 6S thread-sanitizer acceptance is part of that run.

Boost.Test names are the `BOOST_AUTO_TEST_CASE` name. Confirm with `--list_content`. Docs: `tests/TESTING.md`.

## Map

`src/{core,managers,controllers,gameStates,entities,events,ai,collisions,utils,world,gpu}`; headers mirror that under `include/`. Also `tests/`, `docs/`, `res/`, `res/shaders/`.

Dependency direction: `Core → Managers → GameStates → Entities/Controllers`. Managers serve the states. `GameStateManager` is stack infrastructure. Full-screen transitions are exit-then-enter; UI is cleared then rebuilt in `enter()`. Anchors: `GameEngine`, `ThreadSystem`, `EntityDataManager`, `AIManager`, `EventManager`, `ControllerRegistry`, `GPURenderer`, `GPUSceneRecorder`, `SpriteBatch`. See `docs/ARCHITECTURE.md`.

## C++ and APIs

C++20, 4-space, K&R. `.clang-format` is authoritative; run `clang-format -i` on edited C++ files. UpperCamelCase types, lowerCamelCase functions, `m_` / `mp_` members, ALL_CAPS constants. RAII, smart pointers, forward declarations, non-trivial logic in `.cpp`. `.hpp` for C++ headers, `.h` for C headers.

`const T&` to read, `T&` to mutate, value for primitives. Prefer `span`, `string_view`, `optional`. Map lookups use `const std::string&`. No new raw-pointer ownership, nullable raw-pointer parameters or returns, raw arrays, `const char*` constants, or C-string APIs outside an isolated SDL boundary.

Logs use `std::format`. Conditional logs use `AI_INFO_IF`. Debug-only code uses `VOIDLIGHT_DEBUG_ONLY`. Drop unused parameter names. Check `[[nodiscard]]` `init()` / `load()` / `create()` (`BOOST_REQUIRE` in tests). Keep the project copyright header.

## Performance and Threading

No per-frame allocations. Reuse member buffers: `reserve()` when size is known, `clear()` keeps capacity, never `swap()` it away. Worker scratch is `thread_local`.

Hot-path slices prove Debug frame time. A slice that changes AI, background simulation, collision, pathfinding, events, particles, projectiles, threading, GPU, SIMD, or an EDM batch path runs the owning Debug bench at slice-complete. Production-frame average stays within the 10 ms manager budget and production-frame max stays within the 20 ms hitch threshold, at every scale count that bench already runs. A rate-limited step that lands on one frame uses that same max bar. The dev cycle measures Debug. Release benches run at the Branch/PR gate before main. A miss fails the slice: fix it in that slice, or schedule a performance slice before the next feature slice. A measurement slice may land; it does not mark the measured system ready for the next feature while the Debug times miss the bar. Hot-path design traces the live callers of the timed path and names the remaining cost with `file:line` before implement. A plan that keeps the owner's time bar and does not show how the change meets it at the bench scale counts goes back to design. After a bench miss, trace the remaining cost in the landed code before another design pass. Design does not relax the time bar.

The main thread owns SDL events and rendering. Workers process batches through `ThreadSystem`. `WorkerBudget` chooses threading and batch size; report after the work. Futures finish before dependents. A manager's batches join before its update returns. Detached cross-slot work is limited to the exceptions in `docs/ARCHITECTURE.md`. No non-`thread_local` statics on workers. `alignas(64)` on contended hot atomics. SIMD goes through `include/utils/SIMDMath.hpp`: 4-wide plus a scalar tail.

## Feature paths

Design names the owning path for every new type, field, policy, and mutation before implement. One feature has one policy owner. Callers invoke that owner. They do not copy its rules. Game state is the persistent play runtime. `GameStates` own screen lifecycle.

| Work | Path |
| --- | --- |
| Persistent play runtime: facts, sidecars, slots, kind registries | EDM: `include/managers/EntityDataTypes.hpp`, `include/managers/EntityDataManager.hpp`, `src/managers/EntityDataManager.cpp` |
| NPC decision policy: eligibility, thresholds, motives, prey, need reset | One AI module under `include/ai/` and `src/ai/`. Public names stay in `Behaviors::` |
| Assigned NPC execution | `src/ai/behaviors/` |
| AI batch, command commit, published caches | `AIManager` |
| Off-screen coarse step | `BackgroundSimulationManager` calls the AI owner |
| Named gameplay domain: that domain's logic and the named items registered to it | `include/controllers/`, `src/controllers/` |
| Screen lifecycle and controller registry | `include/gameStates/`, `src/gameStates/` |
| World load, tiles, harvest commit | existing world / `HarvestCommit` owner |
| Harvestable spatial index and counts | `WorldResourceManager` |
| Events, subscriptions, deferred drain | `EventManager` |
| Collision queries and callbacks | `CollisionManager` |
| Path requests and grid | `PathfinderManager` |
| Projectiles | `ProjectileManager` |
| Particles | `ParticleManager` |
| Widget storage, layout, hit-testing | `UIManager` |
| GPU draw | `GPURenderer`, `GPUSceneRecorder` |
| Present | `GameEngine::present()` |
| Worker batches and budget | `ThreadSystem`, `WorkerBudget` |

NPC motives such as survival need, hunger, schedules, kin follow, and scarcity travel are AI expansion. A controller is a named gameplay domain. It owns that domain's logic and the named items registered to that domain. A state adds the domain controllers it needs. A new domain gets a named controller: crafting, farming, harvesting, fishing, building, survival, quests, loot, abilities, or a HUD that reads runtime facts. A new named item is a row on that domain's registry. `HarvestController` stays the harvest domain. A new feature expands the owner on its path.

A design plan that omits the path table, puts NPC policy in a controller, or spreads one feature's rules across factories, the selector, executors, handlers, and the coarse step goes back to design.

## EDM, AI, and Controllers

EDM stores facts. Emotion math, thresholds, and decision policy stay in behavior code. `recordCombatEvent()` records stats and memory only. `createNPCWithRaceClass`, `createMonster`, and `createAnimal` still auto-register JSON `suggestedBehavior`; do not add more policy there (`.cursor/rules/managers.mdc`).

`AIManager::update()` commits the command bus and caches world/player data on the main thread, then runs behavior and emotional decay in the batch. Cross-frame paths and timers live in EDM. Controllers never write AI behavior state. They read canonical state and emit existing events. Controllers do not own global data. That data lives in EDM (`.cursor/rules/controllers.mdc`). Main thread: `Behaviors::queueBehaviorMessage()`. Workers: `Behaviors::deferBehaviorMessage()`; `AIManager` collects that buffer after the batch. `switchBehavior()` enqueues. Set new behavior state after `commitQueuedBehaviorTransitions()`, which clears behavior data before `init()`.

## State Transitions and Events

Call `prepareForStateTransition()` before cleanup. AI-heavy order, when initialized: `AIManager`, `ProjectileManager`, `BackgroundSimulationManager`, `WorldManager`, `WorldResourceManager`, `EventManager`, `CollisionManager`, `PathfinderManager`, `EntityDataManager`, `WorkerBudgetManager`, `ParticleManager`. AIDemo and EventDemo may skip managers they never initialized.

`ControllerRegistry::clear()` runs in `GamePlayState::exit()`. Persistent handlers register in manager `init()` and survive transitions. State handlers register in `enter()` and `clearTransientHandlers()` drops them. `clearAllHandlers()` is shutdown only. Do not resubscribe persistent handlers across transitions.

Collision callbacks are manager-owned. Projectile hits use the persistent hit sink. No game state registers collision callbacks. `CollisionManager::subscribeWorldEvents()` registers from `init()`.

Clear world-geometry caches, spatial indices, and reverse lookups during transition cleanup or unload. Deferred transitions: intent in `enter()`, change in `update()`.

## Rendering, UI, and GameState

One present per frame. `GameEngine::render()` draws; `GameEngine::present()` presents. States never clear, end, submit, or present. Pass order, scene textures, UI text, and GameState render hooks: `.cursor/rules/rendering.mdc`. Loads use `LoadingState` and `ThreadSystem`.

Call `setComponentPositioning()` after creating UI. Prefer `createTitleAtTop()`, `createButtonAtBottom()`, `createCenteredButton()`, and `createCenteredDialog()`. Controllers use `UIManager` sizing APIs. Transitions use `mp_stateManager->changeState()`. Add controllers with `m_controllers.add<T>()` in `enter()`; do not cache `mp_*Ctrl`.

## Tests and traps

Prefer the test executable over wrapper scripts. Never relax an expectation to hide a production bug. For an `EventManager` failure, check missing state-owned handler wiring in the test first. Delete dead code.

`FrameProfiler` is `F3`. Prefer `ScopedPhaseTimer`, `ScopedManagerTimer`, `ScopedRenderTimer`, `ScopedRenderTimerGPU`. Profiling is off in release; hitch detection starts above 20 ms. AIDemo is the load test; EventDemo is the power bench. `GamePlayState` stays production-clean. Menu references: `SettingsMenuState`, `MainMenuState`. `WorldResourceManager` is a spatial index over EDM, not a quantity store.
