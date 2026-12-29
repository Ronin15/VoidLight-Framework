# VoidLight-Framework

A C++20 SDL3 game engine template for building 2D games on Windows, macOS, and Linux.

VoidLight is designed for games with large, busy worlds. Its data-oriented core and adaptive multi-threading keep thousands of AI-driven entities running smoothly, and a simulated world gives them settlements, factions, a day/night cycle, seasons, and weather to live in.

The template ships with the systems a game needs already working together (GPU rendering, UI, input, resources and inventories, combat, trading, and events), so you can start on gameplay instead of plumbing.

## Key Features

- **Modern C++20 & SDL3 Core**

    Clean, modular codebase with strict style, memory, and type safety.

- **Rendering & Engine Core**

    Fixed timestep game loop with smooth interpolation at any display refresh rate. VSync-aware frame pacing, sprite sheet animations, particle effects with camera-aware culling, and sub-pixel smooth scrolling. Platform-native GPU shaders (Metal/macOS, DXIL/Windows, SPIR-V/Linux) with day/night ambient lighting effects.

- **Adaptive Multi-Threading System**

    Thread pool that sizes itself to the hardware and spreads each system's work across the available cores, scaling from handheld PCs to many-core desktops without manual tuning.

- **High-Performance AI System**

    Batch-processed AI that keeps 10K+ entities running at 60+ FPS. Entities near the player get full simulation while distant ones run at reduced cost, and a library of behaviors (idle, wander, patrol, guard, follow, chase, flee, attack, and forage) comes with pathfinding and combat built in. Hunger, kin follow, role schedules, and scarcity travel sit on that same selector. Breeding runs on a 1 Hz play tick.

- **Living World Simulation**

    Procedurally generated worlds populated with settlements, wilderness Warriors, and capped wildlife. Factions keep relationships with each other and with the player, and quiet time or a peace act can step a Hostile pair back toward Allied. Wildlife keep a per-creature player score; same-kind witnesses take a smaller step of that change. NPCs pursue their own needs, predators hunt when hungry, pups follow the nearest adult of their species, a fed eligible pair can produce a pup inside the 256 cap, civilians leave a scarce home toward food, and role schedules bias the home role by time of day. Distant creatures on the coarse clock can resolve one fight or flee. A death is a short-lived fact other systems can read. AI also responds to the time of day and the weather.

- **Event & State Management**

    Event-driven architecture centered on `EventManager` as the dispatch hub, with immediate/deferred dispatch modes, persistent and transient handler lifetimes, pooled hot-path events, merchant/NPC spawn helpers, entity/game state machines, and thread-safe manager updates.

- **Flexible UI System**

    Content-aware auto-sizing, theming (light/dark plus programmatic custom themes), and rich component library (buttons, labels, input fields, lists, modals, etc.). Responsive layouts with DPI-aware rendering. Centralized UI constants with resolution-aware scaling (1920×1080 baseline) and event-driven resize handling. Optimized for PC handheld devices (Steam Deck, ROG Ally, OneXPlayer) with automatic baseline resolution scaling down to 1280×720.

- **Action-Mapped Input & Menu Navigation**

    Rebindable command system for keyboard, mouse, and controller input with JSON persistence, category-specific binding capture, controller-aware menu focus, shared menu navigation helpers, and a Controls settings tab for player-facing remapping.

- **Data-Driven Resource Management**  
  
    JSON-based resource loading for items, equipment, consumables, currency, merchant goods, and gameplay content. Handle-based runtime access and EDM-backed inventories keep systems data-driven, performant, and extensible.

- **Inventory, Equipment & Trading**

    State-scoped inventory and HUD controllers support pickup, gear equip/unequip, inventory slot reordering, hotbar assignment, event-driven inventory refresh, merchant buy/sell UI, relationship-aware pricing, gifts, theft reporting, and NPC memory integration.

- **Fast, Safe Serialization**
  
    Header-only binary serialization with smart pointer memory management. It is the foundation for SaveGameManager's versioned, cross-platform save files. Version-10 slots store discovery, faction standing, tracked actors with breeding cooldown, a world tail with generation config, harvestable depletion, scarce cells, and anonymous herds whose reserved bytes `0..3` hold anonymous cooldown, an inventory tail keyed by player and Slice 13 id, a session tail with hour, day, total game seconds, season, and current weather, a health tail for the player and living tracked actors, a stance tail for the 16×16 faction cells and quiet timers, and a memory tail for living tracked humanoids. Slot order is the saved physical order. A killed tracked id is not restored. A matching load restores those herds and skips a second anonymous generation. An older slot still generates anonymous wildlife. A version-6 slot still loads and seeds starting inventories. A version-7 slot still loads with empty session, health, and stance blobs. A version-8 slot still loads with actor breeding cooldown 0. A version-9 slot still loads with factory-fresh memory. Play saves and loads slot 1 from Pause. Load is also on Main Menu. A load restores the saved world, actors, inventories, clocks, player pack, place, health, standing, weather, and tracked humanoid memory.

- **Testing & Analysis**

    85 core Boost.Test executables plus 8 GPU-specific test targets covering unit, integration, and performance testing, including AI+Collision integration, GPU rendering, SIMD correctness, GamePlayState discovery, and thread-safety tests with documented TSAN suppressions. Static analysis (cppcheck, clang-tidy), AddressSanitizer (ASAN), ThreadSanitizer (TSAN), and Valgrind are wired into the test scripts.

- **Debug Profiling Tools**

    Built-in frame profiler (F3 toggle) with live timing overlay and automatic hitch detection. Zero overhead in Release builds.

- **Release Logging**

    In Release builds, CRITICAL and ERROR messages are written to a timestamped log file. All other levels are compiled out entirely. Log files are written under the OS user data directory (`~/Library/Application Support/HammerForgedGames/VoidLight_Template/logs/` on macOS, `%APPDATA%\HammerForgedGames\VoidLight_Template\logs\` on Windows, `~/.local/share/HammerForgedGames/VoidLight_Template/logs/` on Linux). Files are named `voidlight_YYYYMMDD_HHMMSS.log` and the 5 most recent are kept automatically. See [Logger](docs/utils/Logger.md) for details.

- **Cross-Platform Optimizations**

    Unified codebase with platform-specific enhancements: SIMD acceleration (x86-64: SSE2/AVX2, ARM64: NEON), macOS Retina support, Wayland detection, VSync-aware frame pacing, and native DPI scaling.

- **GameTime & World Simulation**

    Fantasy calendar system with day/night cycles, four seasons, dynamic weather, and temperature simulation.

- **Chunk-Based World System**

    Procedurally generated tile worlds with chunk culling for off-screen tiles, harvestable resource nodes, and automatic seasonal tile switching.

- **Gameplay Controllers**

    Dedicated combat, harvesting, projectile, inventory, and social/trading controllers support hit detection, knockback, resource gathering, theft/gift flows, and gameplay-specific state transitions without bloating core engine systems.

- **Power Efficient (Race-to-Idle)**

    Optimized for battery-powered devices. Completes frame work quickly then sleeps until vsync, achieving 80%+ CPU idle residency during active gameplay. See [Power Efficiency](docs/performance/PowerEfficiency.md) for detailed benchmarks.

- **Documentation**

    Guides, API references, and troubleshooting for the major systems.

### Design Priorities

- **Data layout first**: entity state lives in `EntityDataManager` as structure-of-arrays, so hot loops walk contiguous memory instead of chasing pointers.
- **Hardware-adaptive threading**: `WorkerBudget` decides for each system whether work is worth splitting across cores and how large each batch should be, so small workloads stay single-threaded and large ones use every available core, from a handheld to a desktop.
- **No per-frame allocations on hot paths**: buffers are reserved up front and reused every frame.
- **Explicit ownership**: RAII, smart pointers, and handles; no raw-pointer ownership.
- **Tested and measured**: Boost.Test suites per system, ASan/TSan builds, static analysis, and benchmarks compared against stored baselines.

---

## Quick Start

### Prerequisites

- CMake 3.28+, Ninja, C++20 compiler (GCC/Clang) - MSVC support planned
- Platforms: Linux, macOS (Apple Silicon), Windows (MinGW)
- [SDL3 dependencies](https://wiki.libsdl.org/SDL3/README-linux) (ttf, mixer)
- Boost 1.80.0 or newer (for tests; CI/dev tested with 1.90.0), cppcheck & clang-tidy (static analysis), Valgrind (optional, Linux only)
- Platform shader tools (required only when regenerating checked-in shader binaries):
  - Linux: `glslangValidator` for Vulkan SPIR-V shaders
  - macOS: `glslangValidator` + `spirv-cross` for Metal shaders
  - Windows: `glslangValidator` + `spirv-cross` + `dxc` for Direct3D 12 DXIL shaders

**Platform notes:**  
See the [documentation hub](docs/README.md) and subsystem docs for current setup details and platform-specific notes.

### Build

```bash
git clone https://github.com/yourname/VoidLight-Framework.git
cd VoidLight-Framework

# Debug build (recommended for development)
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug && ninja -C build

# Release build (optimized)
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build

# Run the engine
./bin/debug/VoidLight_Template   # Debug build
./bin/release/VoidLight_Template # Release build

# Fast dev loop: build only the main binary, skipping all test targets
ninja -C build app
```

When `ccache` is installed, CMake enables it by default for C and C++ compilation. Disable it with `-DUSE_CCACHE=OFF` if you need uncached compiler invocations.

> Platform shader tools are needed to rebuild shader binaries from source. Without them, CMake uses the checked-in shader binaries under `res/shaders/` where available.

**Sanitizer builds** (for debugging memory/thread issues):
```bash
# AddressSanitizer (memory errors, leaks)
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=address -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" -DUSE_MOLD_LINKER=OFF && ninja -C build

# ThreadSanitizer (data races, deadlocks)
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=thread -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread" -DUSE_MOLD_LINKER=OFF && ninja -C build

# TSAN suppressions (for known benign races)
export TSAN_OPTIONS="suppressions=$(pwd)/tests/tsan_suppressions.txt"
```

**Note:** ASAN and TSAN are mutually exclusive. To reconfigure without a full rebuild: `rm build/CMakeCache.txt` before running cmake.

---

## Testing & Static Analysis

- Run all tests: `ctest --test-dir build --output-on-failure -LE benchmark`
- See [tests/TESTING.md](tests/TESTING.md) for comprehensive test documentation and options
- Static analysis:
  - `cppcheck`: `./tests/test_scripts/run_cppcheck_focused.sh`
    See [tests/cppcheck/README.md](tests/cppcheck/README.md) for more.
  - `clang-tidy`: `./tests/clang-tidy/clang_tidy_focused.sh`
    See [tests/clang-tidy/README.md](tests/clang-tidy/README.md) for configuration, focused analysis, and full-project analysis details.
- Memory & thread safety validation: AddressSanitizer (ASAN) and ThreadSanitizer (TSAN) support
  See [docs/core/ThreadSystem.md#threadsanitizer-tsan-support](docs/core/ThreadSystem.md#threadsanitizer-tsan-support) for details

### Valgrind Diagnostics
- Targeted Valgrind diagnostics for deeper heap/lifetime checks and performance profiling
- Memcheck over high-risk ownership/lifecycle tests: `./tests/valgrind/quick_memory_check.sh`
- Cachegrind test profiling: `./tests/valgrind/cache_performance_analysis.sh`
- Callgrind function profiling: `./tests/valgrind/callgrind_profiling_analysis.sh ai`
- **Runtime diagnostics with Profile build** (Valgrind-compatible optimized):
  ```bash
  cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Profile && ninja -C build
  ./tests/valgrind/runtime_cache_analysis.sh 300   # MPKI analysis
  ./tests/valgrind/runtime_memory_analysis.sh 300  # Memory analysis
  ```
- ASAN/TSAN remain the primary fast memory and race gates; Valgrind is for targeted deeper diagnostics
- See [tests/valgrind/README.md](tests/valgrind/README.md) for target policy and usage

---

## Sprite Atlas Workflow

The repository includes an atlas management tool for extracting sprites, assigning texture IDs, and repacking the atlas.

### Process

```bash
# 1. Extract sprites from the current atlas
python3 tools/atlas_tool.py extract

# 2. Map extracted sprites to texture IDs
python3 tools/atlas_tool.py map

# 3. Repack the atlas and update atlas coordinates
python3 tools/atlas_tool.py pack
```

- `extract` pulls sprite regions from `res/img/atlas.png` into `res/sprites/`
- `map` starts a local browser-based mapper and applies sprite renames immediately
- `pack` rebuilds `res/img/atlas.png`, updates `res/data/atlas.json`, and cleans up temporary sprite files

Use `extract-from` to import sprites from an external image instead of the current atlas:

```bash
python3 tools/atlas_tool.py extract-from path/to/source.png
```

For the full workflow, command reference, file locations, and seasonal texture generation details, see [tools/README.md](tools/README.md).

---

## Documentation

**📚 [Documentation Hub](docs/README.md)** – Full guides, API references, and best practices.

- **Core:** [GameEngine](docs/core/GameEngine.md), [GameTimeManager](docs/managers/GameTimeManager.md), [ThreadSystem](docs/core/ThreadSystem.md), [WorkerBudget](docs/core/WorkerBudget.md), [TimestepManager](docs/core/TimestepManager.md)
- **AI System:** [Overview](docs/ai/AIManager.md), [Behavior Execution Pipeline](docs/ai/BehaviorExecutionPipeline.md), [Behaviors](docs/ai/BehaviorModes.md), [SeasonHerd](docs/ai/SeasonHerd.md), [Breeding](docs/ai/Breeding.md), [Quick Reference](docs/ai/BehaviorQuickReference.md), [NPC Memory](docs/ai/NPCMemory.md), [Pathfinding System](docs/ai/PathfindingSystem.md)
- **Collision & Physics:** [CollisionManager](docs/managers/CollisionManager.md)
- **World:** [WorldManager](docs/managers/WorldManager.md), [World Population](docs/world/WorldPopulation.md), [WorldResourceManager](docs/managers/WorldResourceManager.md)
- **Entity System:** [Overview](docs/entities/README.md), [EntityHandle](docs/entities/EntityHandle.md), [EntityDataManager](docs/managers/EntityDataManager.md), [BackgroundSimulationManager](docs/managers/BackgroundSimulationManager.md)
- **Event System:** [Overview](docs/events/EventManager.md), [Quick Reference](docs/events/EventManager_QuickReference.md), [Advanced](docs/events/EventManager_Advanced.md), [TimeEvents](docs/events/TimeEvents.md)
- **Controllers:** [Overview](docs/controllers/README.md), [ControllerRegistry](docs/controllers/ControllerRegistry.md), [WeatherController](docs/controllers/WeatherController.md), [DayNightController](docs/controllers/DayNightController.md), [CombatController](docs/controllers/CombatController.md), [HudController](docs/controllers/HudController.md), [InventoryController](docs/controllers/InventoryController.md), [HarvestController](docs/controllers/HarvestController.md), [RestockController](docs/controllers/RestockController.md), [SocialController](docs/controllers/SocialController.md)
- **Managers:** [BackgroundSimulationManager](docs/managers/BackgroundSimulationManager.md), [CollisionManager](docs/managers/CollisionManager.md), [EntityDataManager](docs/managers/EntityDataManager.md), [FontManager](docs/managers/FontManager.md), [InputManager](docs/managers/InputManager.md), [ParticleManager](docs/managers/ParticleManager.md), [PathfinderManager](docs/managers/PathfinderManager.md), [ProjectileManager](docs/managers/ProjectileManager.md), [ResourceFactory](docs/managers/ResourceFactory.md), [ResourceTemplateManager](docs/managers/ResourceTemplateManager.md), [SoundManager](docs/managers/SoundManager.md), [TextureManager](docs/managers/TextureManager.md), [WorldManager](docs/managers/WorldManager.md), [WorldResourceManager](docs/managers/WorldResourceManager.md)
- **UI:** [UIManager Guide](docs/ui/UIManager_Guide.md), [UIConstants Reference](docs/ui/UIConstants.md), [Auto-Sizing](docs/ui/Auto_Sizing_System.md), [DPI-Aware Fonts](docs/ui/DPI_Aware_Font_System.md), [Minimap](docs/ui/Minimap.md)
- **GPU Rendering:** [GPU System Overview](docs/gpu/GPURendering.md)
- **GameStates:** [Overview](docs/gameStates/README.md), [GamePlayState](docs/gameStates/GamePlayState.md), [LoadingState](docs/gameStates/LoadingState.md), [SettingsMenuState](docs/gameStates/SettingsMenuState.md), [GameOverState](docs/gameStates/GameOverState.md)
- **Utilities:** [FrameProfiler](docs/utils/FrameProfiler.md), [Camera](docs/utils/Camera.md), [JsonReader](docs/utils/JsonReader.md), [JSON Resource Loading](docs/utils/JSON_Resource_Loading_Guide.md), [MenuNavigation](docs/utils/MenuNavigation.md), [Serialization](docs/utils/SERIALIZATION.md), [ResourceHandle System](docs/utils/ResourceHandle_System.md)
- **Architecture:** [Interpolation System](docs/architecture/InterpolationSystem.md)
- **Performance:** [Power Efficiency](docs/performance/PowerEfficiency.md), [EntityDataManager Power Analysis](docs/performance_reports/power_profile_edm_comparison_2026-01-29.md)
- **Development:** Repo-wide agent guidance lives in [AGENTS.md](AGENTS.md). Subsystem rules are in `.cursor/rules/`.
- **Engine Issues:** [SDL3 macOS Cleanup Issue](docs/issues/SDL3_MACOS_CLEANUP_ISSUE.md)

For the full, up-to-date documentation map, see [docs/README.md](docs/README.md).

---

## Engineering Practices

Beyond the [design priorities](#design-priorities) above, a few practices keep the engine fast and dependable across platforms and build types:

- **SIMD on hot paths**: math-heavy loops use SSE2/AVX2 on x86-64 and NEON on ARM64 through one shared interface (see [SIMDMath](docs/utils/SIMDMath.md)).
- **Battery-friendly frame pacing**: each frame finishes its work quickly and then idles until the next one (see [Power Efficiency](docs/performance/PowerEfficiency.md)).
- **Build types with clear tradeoffs**: `Debug`, `ReleaseSafe`, `Release`, and `Profile` each make an explicit choice between safety checks and optimization (see [Build Safety Controls](docs/performance/BuildSafetyControls.md)).
- **Mistakes caught early**: important fallible calls must have their results checked, and assumptions such as the save format's byte order are verified at compile time.
- **Cross-platform by design**: one codebase, with platform-specific code kept behind shared abstractions such as SIMDMath and the GPU shader backends.

---

## Contributing

Contributions welcome!
- Report issues via GitHub with environment details and steps to reproduce.
- Fork, branch, test, and submit PRs with clear descriptions.

---

## Notes

- Window icon support for all platforms (see `res/img/`)
- Player and NPC controls: mouse, keyboard, controller (see `InputManager`)
- For advanced usage, see [docs/README.md](docs/README.md)
- This is a work in progress, and the bundled art is placeholder content credited below.

---

## Art
Bundled art stays under each artist's original license. Credit and source pages:

- FREE RPG Tileset 32x32 by [Pipoya](https://pipoya.itch.io/pipoya-rpg-tileset-32x32). Commercial and personal use, editing allowed. Redistribution or resale of the tileset assets is not permitted.
- [Slime - 2 Frame Animation 32x32](https://opengameart.org/content/slime-2-frame-animation-32x32) by patvanmackelberg, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- [Abigail Platformer Character incomplete](https://opengameart.org/content/abigail-platformer-character-incomplete) by adythewolf, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- [Various stones and ore/gem veins 16x16](https://opengameart.org/content/various-stones-and-oregem-veins-16x16) by Senmou, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- [Animated Wild Animals](https://opengameart.org/content/animated-wild-animals) by ScratchIO, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- Goblin Monster by Imogia, remixed after MoikMellah's Goblin Corps Platformer Set. [Goblin monster](https://opengameart.org/content/goblin-monster), [Goblin Corps](https://opengameart.org/content/goblin-corps-mv-platformer-set), [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- [pixel art skeleton](https://opengameart.org/content/pixel-art-skeleton) by tbbk, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- [2D Slime Animated](https://opengameart.org/content/2d-slime-animated) by SpinachChicken, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)
- [Pixel Dragon](https://opengameart.org/content/pixel-dragon) by AnvilHouse, [CC0](https://creativecommons.org/publicdomain/zero/1.0/)

## License

[MIT License](LICENSE)
