# VoidLight-Framework

Match existing subsystem patterns and fix root causes. If the user names a file, stay in it unless they approve spillover.

Instruction order: user → this file → the `.cursor/rules/*.mdc` for paths you touch → the subsystem's code → general style. Glob rules auto-attach; if one is missing before an edit, read it. Do not copy a rule into another file.

## Decision criteria

When a rule and the live code disagree, or two valid shapes compete: correctness, then best practice, then efficiency, then speed. Correctness is the contract. Best practice is the existing owner and pattern. Efficiency is work, allocation, and cache behavior. Speed is the hot path. Make the call and report it. The owner decides scope, gameplay behavior, and rule edits.

| Paths | Rule |
| --- | --- |
| `include/ai/`, `src/ai/`, `*Behavior*`, `*AIManager*` | `.cursor/rules/ai.mdc` |
| `include/managers/`, `src/managers/`, `include/world/`, `src/world/` | `.cursor/rules/managers.mdc` |
| `include/controllers/`, `src/controllers/` | `.cursor/rules/controllers.mdc` |
| `include/controllers/ui/`, `src/controllers/ui/` | `.cursor/rules/ui-controllers.mdc` |
| `include/gpu/`, `src/gpu/`, `res/shaders/`, `*GPUSceneRecorder*`, `*GameEngine*`, `include/gameStates/`, `src/gameStates/`, `include/controllers/render/`, `src/controllers/render/`, `*DayNightController*`, `*Camera*` | `.cursor/rules/rendering.mdc` |
| `tests/` | `.cursor/rules/tests.mdc` (+ `tests-ai.mdc` / `tests-managers.mdc`) |
| `*SIMD*` | `.cursor/rules/simd.mdc` |

## Workflow

- Read the path you will change. Trace ownership, hot paths, and participating managers in code first.
- Targeted fixes. No compatibility overloads, ad-hoc safety layers, or new abstractions unless the task requires them.
- When behavior changes, update production and tests together. Run the most targeted build or test and state what you verified.
- A numbered slice is a full feature (`docs/framework-implementation-slices.md`). **game-systems-architect** reviews each landing before its commit.

## Routing

Core loop: map if needed → design if open → implement → review → docs → commit. Full protocol: `docs/dev-loop.md`. Slice records: `docs/framework-implementation-slices.md`. Agents: `.cursor/agents/`. Skills: `.cursor/skills/`.

Work inline for one or two files with no ownership, lifecycle, or EDM-AI contract change, unless a specialist was asked for. Stop at the requested phase. One commit per unit. Each agent stays in its lane. Status does not include the commit hash. The owner pushes.

On-request skills stay unused unless asked. A hot-path slice-complete still runs that slice's owning Debug bench. Branch/PR before main still runs Release benches.

## Commands

```bash
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug && ninja -C build
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build
ninja -C build app
./bin/debug/VoidLight_Template
./bin/debug/<test_executable> [--list_content] [--run_test="TestCase*"]
./bin/release/<test_executable> [--list_content] [--run_test="TestCase*"]
```

CMake chooses Debug or Release. Configure and build first, then run the matching binary. Scripts do not take `--release` or `--debug`, invoke cmake or ninja, or read `build/CMakeCache.txt`.

Gates and sanitizer builds: `docs/dev-loop.md`. Boost.Test names are the `BOOST_AUTO_TEST_CASE` name (`--list_content`). Docs: `tests/TESTING.md`.

## Map

`src/{core,managers,controllers,gameStates,entities,events,ai,collisions,utils,world,gpu}`; headers mirror that under `include/`. Also `tests/`, `docs/`, `res/`, `res/shaders/`.

Dependency direction: `Core → Managers → GameStates → Entities/Controllers`. Managers serve the states. See `docs/ARCHITECTURE.md`.

## C++ and APIs

C++20, 4-space, K&R. `.clang-format` is authoritative; run `clang-format -i` on edited C++ files. UpperCamelCase types, lowerCamelCase functions, `m_` / `mp_` members, ALL_CAPS constants. RAII, smart pointers, forward declarations, non-trivial logic in `.cpp`. `.hpp` for C++ headers, `.h` for C headers.

`const T&` to read, `T&` to mutate, value for primitives. Prefer `span`, `string_view`, `optional`. Map lookups use `const std::string&`. No new raw-pointer ownership, nullable raw-pointer parameters or returns, raw arrays, `const char*` constants, or C-string APIs outside an isolated SDL boundary.

Logs use `std::format`. Conditional logs use `AI_INFO_IF`. Debug-only code uses `VOIDLIGHT_DEBUG_ONLY`. Drop unused parameter names. Check `[[nodiscard]]` `init()` / `load()` / `create()` (`BOOST_REQUIRE` in tests). Keep the project copyright header.

## Performance and Threading

No per-frame allocations. Reuse member buffers: `reserve()` when size is known, `clear()` keeps capacity, never `swap()` it away. Worker scratch is `thread_local`.

Hot-path slices prove Debug frame time: production-frame average ≤ 10 ms and max ≤ 20 ms at every scale count that bench already runs. Which slices run a bench, and what a miss does: `docs/dev-loop.md`.

The main thread owns SDL events and rendering. Workers process batches through `ThreadSystem`. `WorkerBudget` chooses threading and batch size. A manager's batches join before its update returns. Detached cross-slot work is limited to `docs/ARCHITECTURE.md`. No non-`thread_local` statics on workers. `alignas(64)` on contended hot atomics. SIMD goes through `include/utils/SIMDMath.hpp`.

## Feature paths

Design names the owning path for every new type, field, policy, and mutation. One feature has one policy owner. Callers invoke that owner.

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

## EDM, AI, and Controllers

EDM stores facts. Decision policy stays in behavior code (`.cursor/rules/ai.mdc`, `.cursor/rules/managers.mdc`). Controllers read canonical state and emit existing events. They do not write AI behavior state or own global data (`.cursor/rules/controllers.mdc`). Main thread: `Behaviors::queueBehaviorMessage()`. Workers: `Behaviors::deferBehaviorMessage()`.

## State Transitions and Events

Call `prepareForStateTransition()` before cleanup. AI-heavy order, when initialized: `AIManager`, `ProjectileManager`, `BackgroundSimulationManager`, `WorldManager`, `WorldResourceManager`, `EventManager`, `CollisionManager`, `PathfinderManager`, `EntityDataManager`, `WorkerBudgetManager`, `ParticleManager`. AIDemo and EventDemo may skip managers they never initialized.

Persistent handlers register in manager `init()`. State handlers register in `enter()` and `clearTransientHandlers()` drops them. `clearAllHandlers()` is shutdown only. Collision callbacks are manager-owned. Clear world-geometry caches, spatial indices, and reverse lookups during transition cleanup or unload. Deferred transitions: intent in `enter()`, change in `update()`. Teardown detail: `docs/ARCHITECTURE.md`.

## Rendering, UI, and GameState

One present per frame. `GameEngine::render()` draws; `GameEngine::present()` presents. States never clear, end, submit, or present. Pass order: `.cursor/rules/rendering.mdc`. Loads use `LoadingState` and `ThreadSystem`.

Call `setComponentPositioning()` after creating UI. Prefer `createTitleAtTop()`, `createButtonAtBottom()`, `createCenteredButton()`, and `createCenteredDialog()`. Transitions use `mp_stateManager->changeState()` from `update()`. Add controllers with `m_controllers.add<T>()` in `enter()`; do not cache `mp_*Ctrl`.

## Tests and traps

Prefer the test executable over wrapper scripts. Never relax an expectation to hide a production bug. For an `EventManager` failure, check missing state-owned handler wiring in the test first. Delete dead code.

`FrameProfiler` is `F3`. AIDemo is the load test; EventDemo is the power bench. `GamePlayState` stays production-clean. `WorldResourceManager` is a spatial index over EDM, not a quantity store.
