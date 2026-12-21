# Framework Implementation Slices

Process for complete feature chunks in this repo. This file owns the process —
not a product roadmap. Add work as a `## Slice N` section when it is scheduled.

A **numbered slice** has a **Goal**, **Checklist**, and **Acceptance checks**.
The section holds intent and data, not the design. The design is a plan in
`.cursor/reports/`. It is not done until every item in **that section** is
`[x]`, owning docs and tests are updated, the slice-complete gate has passed,
and **game-systems-architect** has reviewed each landing before its commit.

Do not implement from chat notes. Add the section first. Implement from the
plan file. **Code wins over stale slice prose.** Durable contracts live in
`AGENTS.md` and subsystem docs.

## Ground Rules

- Keep `ninja -C build app` and `./bin/<cfg>/VoidLight_Template` working after
  every slice.
- Partial wiring stays `[ ]` with remaining notes in that section — never
  implied complete elsewhere.
- If a dependent system does not exist yet, label the work as foundation and
  leave the checklist incomplete.
- Implement only the open slice's scope. No unrelated refactors.
- A numbered slice is not done with optional leftovers. Every in-scope
  architecture note is a Checklist item. If a piece cannot land in this slice,
  add a later `## Slice N` section with Goal / Checklist / Acceptance **before**
  calling the current slice done. The only residual allowed to stay `[ ]` after
  slice-complete is interactive visual/GPU confirmation.

## Gates (do not mix these)

Canonical gate names used by agents and `AGENTS.md`:

| Gate | When | What |
| --- | --- | --- |
| **Per-change** | Every edit while implementing | Targeted `ninja -C build` or `ninja -C build app` plus the named Boost.Test executable for the touched system. **Not** cppcheck, clang-tidy, ASan, TSan, or the core-only suite. |
| **Slice complete** | Before marking the slice done | Every Checklist and Acceptance item `[x]`; owning docs and tests updated; `ninja -C build`; then the Boost.Test executables covering the slice's changed code (`--run_test` when a case is enough). A hot-path slice also runs the owning Debug bench and meets the time bar in `AGENTS.md` Performance and Threading. No core suite. No Release build. |
| **Landing review** | Before committing a landing | `game-systems-architect` on that landing. A second pass covers the fixed files only after a High or a contract-level Medium. Low findings do not start one. Fixes fold into the commit. Do not commit a landing unreviewed. |
| **Branch / PR** | Before main, and once before the next feature/controller batch — not each commit or slice completion | `ctest --test-dir build --output-on-failure -LE benchmark`; cppcheck, clang-tidy, ASan, TSan (sanitizers are mutually exclusive); Release benches. Slice 6S thread-sanitizer acceptance is part of that run. Optional Valgrind. |

Interactive `./bin/<cfg>/VoidLight_Template` is display-gated. Leave visual/GPU
residuals `[ ]` until confirmed; they do not block slice-complete.

## Implementing a slice

Core loop for one unit: design → implement → review → commit (see "Routing" in `AGENTS.md`).

1. **Open or add** `## Slice N: …` with goal, foundation, constraints,
   checklist, and acceptance. Cross-read [ARCHITECTURE.md](ARCHITECTURE.md)
   and any doc linked in the slice. Do not put the design in this file.
2. **Design** (`cpp-design-specialist`) once for a commit-sized unit whose
   ownership, lifecycle, or structure is open. It returns the plan, including
   the Feature path for each new type, field, policy, and mutation
   (`AGENTS.md`). The main session saves
   `.cursor/reports/<slice>-<topic>-design.md`. A plan that omits that path
   table, puts NPC policy in a controller, or spreads one feature's rules
   across callers goes back to design. A one- or two-file fix with no open
   design goes straight to implement.
3. **Implement** (`game-engine-specialist`) executes that plan in the owning
   `include/` + `src/` modules, runs the commands the plan lists, and writes
   `<topic>-landing.md`. One commit-sized unit. Doc notes go in the landing.
4. **Review** (`game-systems-architect`) on that landing, before commit. It
   returns the report. The main session saves it. A High or a contract-level
   Medium goes back to implement, then one review of the fixed files. Low
   findings ship with the docs pass and do not start a second review. Fixes
   fold into the same commit. A finding that is not fixed becomes a checklist
   item. A large landing splits across review agents only when the diff
   partitions into file sets that do not share a write and do not share a
   contract. Each reviewer gets its file list. The main session merges the
   findings.
5. **Slice-complete gate** when every checklist and acceptance item is `[x]`.
   **docs-specialist** then writes the docs from the landed code. That pass
   may overlap design of the next scheduled unit.
6. When fully complete, set Status to one line: Complete, the landed
   decision, and the commit. No review narrative and no source line numbers.
   Leave the section in this file. Completed slices move to
   `docs/framework-implementation-slices-archive.md` only when the user decides
   this roadmap has become too large to use; do not create the archive or move
   sections on slice completion. A residual that can fail a test becomes a
   checklist item on the next slice that touches that contract. An adjudicated
   won't-fix goes in `docs/review-non-issues.md`.

Overlap read-only work on every spawn. While a unit is in review, start design
of the next scheduled unit when that design does not depend on a finding still
open in the review. If the review returns a High or a contract Medium in files
that design read, drop that plan and design again after the fix commits.
Implement of the next unit waits until the previous unit's production changes
are committed. One implement agent is the only production writer. Do not
design and implement the same unit in parallel. **systems-integrator** runs
once before a batch of feature controllers, or when the next slice crosses
systems one landing review will not see together. It is not a phase of every
slice. The Branch/PR gate runs once before the next feature/controller batch.

### Section shape

| Block | Use |
| --- | --- |
| **Goal** | What “done” means |
| **Current foundation** | What already exists — do not rebuild |
| **Architecture notes** / **Problem** | Constraints and ownership |
| **Checklist** | `[ ]` / `[x]` implementation steps |
| **Acceptance checks** | `[ ]` / `[x]` verification gates — all required |
| **Status** | Open/partial note, or, after commit, one line: Complete, the landed decision, the commit |

### Template

```markdown
## Slice N: Title

Goal: …

Current foundation:

- …

Architecture notes:

- …

Checklist:

- [ ] …
- [ ] Owning docs updated
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] …
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test executables for the changed code pass
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started
```

## Slice Records

Implement from these sections, not from chat notes. Implement only the open
slice's scope. Slices 1–5 are implemented.
Slice 6 (survival/forage) is implemented and reviewed. Slice 6R (cohesion
corrections to Slices 2–6) is complete. Slice 6S is complete. Slice 6.1
(harvestable respawn) is complete. Slice 7 (autonomous decision) is complete.
Slices 9–11 (background-tier simulation, NPC inventory consumption, and
monster and animal faction ids) are complete. That core-scale pass is done.
Slice 8 (production minimap) is complete, including interactive visual
confirmation. Slice 12 (weather particle intensity) is complete. Slice 13
(actor identity and distance rates) is complete. The systems-integrator
pass for Slices 13–25 is done. Slice 14 (emotion policy) is complete.
Slice 26 (background cognition load) is complete. The Slice 13/14 coarse-step Debug frame-time fix has landed, reviewed, and met the hot-path bar.
Slice 15 (wildlife population) is complete. Slice 16 (persist player standing) is complete.
Slice 17 (witnessed scores) is complete. Slice 18 (coarse encounters) is complete.
Slice 19 (creature hunger) is complete. Slice 20 (persist tracked actors) is complete.
Slice 21 (stance recovery) is complete. Slice 22 (scarcity relocation) is complete.
Slice 23 (role schedules) is complete. Slice 24 (kin follow) is complete.
Slice 25 (death facts) is complete. 14–16 land the emotions, the wildlife, and
faction standing. 17–20 make that world react, hunt, meet, and persist.
21–25 close the loops those systems already open: factions can heal,
scarcity moves people, the day has a schedule, the young follow, and a
death stays dead. Further feature controllers stay unscheduled until
named. The Branch/PR gate stays on request.
Do not pull a later slice forward. Do not rebuild the stance table, the need
sidecar, the harvestable snapshot, or `HarvestCommit`.

Scheduled order (do not skip ahead). Data deps may be narrower than schedule
order; do not pull a later slice forward unless this file is updated first.

| Slice | Data depends on | Scheduled after |
| --- | --- | --- |
| 1 Gameplay HUD | — | — |
| 2 World population | — | 1 |
| 3 Load / spawn / destroy contracts | 2 | 2 |
| 4 Environment-driven AI | 2 | 3 |
| 5 Faction stance | 2 | 4 |
| 6 Survival / forage | 2, 5 | 5 |
| 6R emergent_play cohesion corrections | 2–6 | 6 |
| 6S Static collision reads during grid rebuilds | — | 6R |
| 6.1 Harvestable respawn | 6, 6S | 6S |
| 7 Autonomous decision | 2, 4, 5, 6 | 6.1 |
| 9 Background-tier simulation | 2, 6 | 7 |
| 10 NPC inventory consumption | 6 | 9 |
| 11 Monster and animal faction ids | 5 | 10; before any production `createMonster` / `createAnimal` caller |
| 8 Production minimap | 2 (5 for faction-colored dots) | 11 |
| 12 Weather particle intensity | — | 8 |
| 13 Actor identity and distance rates | 7, 9 | 12 |
| 14 Emotion policy | 7 | 13 |
| 26 Background cognition load | 13, 14 | 14 |
| 15 Wildlife population | 2, 11, 13 | 26 |
| 16 Persist player standing | 5, 11, 15 | 15 |
| 17 Witnessed scores | 15 | 16 |
| 18 Coarse encounters | 13, 15 | 17 |
| 19 Creature hunger | 7, 13, 15, 18 | 18 |
| 20 Persist tracked actors | 13, 15, 16, 19 | 19 |
| 21 Stance recovery | 5 | 20 |
| 22 Scarcity relocation | 6, 13 | 21 |
| 23 Role schedules | 4, 7, 13 | 22 |
| 24 Kin follow | 13, 15 | 23 |
| 25 Death facts | 17, 19, 20 | 24 |

## Slices 13–25 share these rules

Later slices slot into these. They do not grow a second id, a second relation, or a second off-screen combat path.

- **Who keeps moving.** Significance `1` (tracked) takes the far coarse step. Spawn writes that for every NPC, every monster, and every predator, name allowed to be empty. Other animals stay anonymous unless a caller passes an identity. Anonymous creatures past the far radius stay at 0 Hz.
- **Motive order.** The Active selector and the coarse step use one order: combat and flee, then hunger, then scarcity travel, then the role schedule, then the assigned home role. Pup Follow is that home role.
- **0 Hz is not a wall.** A witness score or a fear write may touch a 0 Hz creature in radius and does not wake it. An encounter or a hunt includes a 0 Hz creature only while it is in range of a creature on the coarse clock, then it returns to 0 Hz.
- **One harm commit.** Slice 18 is the only off-screen damage commit. It counts as a faction hit for Slice 21. Slice 19 drops predator hunger on that commit when the target is prey. Slice 25 records the death and does not apply hunger a second time. Slice 20 skips a tracked id marked dead.
- **What save keeps.** Slice 16 stores faction standing. Slice 20 stores tracked individuals. Follow targets and scarcity goals are recomputed. Anonymous herds are not saved.

## Slice 1: Gameplay HUD ownership and vitals cohesion

Goal: `GamePlayState` has one state-scoped owner for the persistent **action HUD** (player vitals, target frame, hotbar, harvest progress). Pause/resume no longer enumerates `HudController` widget ids. Combat HUD construction leaves `UIManager` policy and lives on `HudController`. Demo states may reuse the controller; they do not expand its contract.

Current foundation (at slice start; landed APIs are in Status):

- `HudController` already owns hotbar widgets and transient combat-target state. Hotbar init is optional (`initializeHotbarUI()`); demos may skip it.
- `UIManager::createCombatHUD()` / `updateCombatHUD()` / `destroyCombatHUD()` currently own vitals widget construction. `GamePlayState` calls those helpers and pushes target state from `HudController` every frame. AdvancedAIDemo/UIDemo/OverlayDemo existed at slice start and were later removed; AIDemo/EventDemo remain benchmark tooling and must not expand HudController.
- `GamePlayState` owns session chrome: `event_log`, `time_label`, FPS (`F2`). Pause/resume hardcodes `hud_*` ids plus that chrome.
- `HarvestController` exposes `getProgress()` with no HUD widget.
- `InventoryController` / `SocialController` own overlays and already write the GamePlayState event log by id. That stays out of `HudController`.
- `.cursor/rules/ui-controllers.mdc`: reusable gameplay UI flow belongs in controllers; one-off status text stays on the state.

Architecture notes:

- **GamePlayState is the production HUD consumer.** Design the controller for that state. Tooling states such as AIDemo/EventDemo must not justify new public APIs, extra widgets, or a “universal HUD facade.”
- **Do not kitchen-sink `HudController`.** It is not a dump for every on-screen label. Keep time, event log, and FPS on `GamePlayState` (session chrome, multiple writers, debug toggle). Keep inventory and trade on their controllers.
- `HudController` owns the action HUD subtree: HP/SP bars, target name/bar, hotbar, harvest progress. It creates those widgets via `UIManager` primitives, updates them with dirty-flag `setValue`/`setText`/visibility, and exposes `setVisible(bool)` for pause/resume of **its** subtree.
- `UIManager` stays the widget service (storage, layout, theme, hit-testing). Move combat-HUD *policy* off the manager. Existing `createCombatHUD` helpers should die or become private/test-only if design proves a thin helper is still needed; production states must not call them.
- Harvest progress is a HUD widget driven by reading `HarvestController` from `GamePlayState` (state coordinates sibling controllers) or a narrow query the state passes in. Do not make `HudController` a harvest owner.
- Shared spacing/z-order/style for the action HUD goes in `UIConstants`. Controller-local geometry stays in the HudController `.cpp`.
- Performance: no per-frame allocations; skip UI mutations when values are unchanged; pause/resume is one visibility pass over the HUD subtree, not a list of `hud_*` strings in `GamePlayState`.
- Tests: `HudControllerTests` plus any GamePlayState pause/resume coverage that currently lists combat HUD ids. `UIManagerFunctionalTests` combat-HUD cases move to the controller boundary. Visual residuals stay `[ ]` until interactive confirmation.

Checklist:

- [x] `cpp-design-specialist` locks ownership (HudController vs UIManager vs GamePlayState vs demos)
- [x] `HudController` creates and updates action HUD widgets (vitals, target, hotbar, harvest progress)
- [x] `GamePlayState` pause/resume uses `HudController::setVisible()` and only toggles state-owned chrome (`event_log`, `time_label`, `fps`)
- [x] `UIManager::createCombatHUD` / `updateCombatHUD` / `destroyCombatHUD` are removed from the production state path
- [x] Tooling states (AIDemo/EventDemo) do not gain new HudController APIs; AdvancedAIDemo/UIDemo/OverlayDemo were removed
- [x] Dirty-flag vitals/target/harvest updates (no unconditional per-frame `setText`/`setValue`/`setComponentVisible`)
- [x] Owning docs updated (`docs/controllers/HudController.md`, controller README, GamePlayState HUD notes)
- [x] Tests updated in the same change (`HudControllerTests`; move combat HUD coverage off UIManager-only helpers)

Acceptance checks:

- [x] GamePlayState pause hides action HUD through the controller; resume restores it without listing `hud_*` ids
- [x] Harvest in progress shows a progress widget; cancel/complete hides it
- [x] Target frame still auto-expires; hotbar still optional when `initializeHotbarUI()` is not called
- [x] Remaining tooling states (AIDemo/EventDemo) compile without a new HudController surface; HUD-demo states were removed
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `hud_controller_tests`, plus any moved UIManager combat-HUD cases
- [x] Slice reviewed (`game-systems-architect`) before commit
- [x] Interactive visual confirmation in `VoidLight_Template` (pause/resume HUD, harvest caption at 720p/1080p, target expiry)

Status: Complete. Action HUD ownership implemented and reviewed. Interactive visual confirmation recorded: pause/resume HUD, harvest caption at 720p/1080p, and target expiry.

Landed (do not rebuild): `HudController::initializeActionHUD()`, `setVisible(bool)`, `setHarvestProgress(bool, float)`; `initializeHotbarUI()` optional; public `hud_*` ids; session chrome still on `GamePlayState`. Combat HUD helpers are gone from `UIManager`.

## Slice 2: World population (living settlements)

Goal: Loading a world populates it with NPCs from persisted settlement records. Overworld villages get a merchant, guards, and villagers; forest/haunted tiles outside settlements get sparse wilderness Warriors. Unload does not leave those NPCs behind. Reload after unload does not duplicate them. Pause/resume does not respawn. `GamePlayState` does not loop tiles and `createNPC`. HUD, trade, and combat work against these NPCs. The populate/clear API is keyed by `worldId` so a later dungeon world can pass different records without a new owner.

Current foundation:

- Production load is `LoadingState` → `WorldManager::loadNewWorld` (`src/gameStates/LoadingState.cpp`). GamePlayState configures a 200×200 world (`src/gameStates/GamePlayState.cpp`). `WorldManager::loadWorld(const std::string& worldId)` is a stub (“Loading saved worlds not yet implemented”) — do not wait on it.
- `loadNewWorld` already runs on a `ThreadSystem` worker. After generation it calls `WorldResourceManager::createWorld` / `setActiveWorld` then `initializeWorldResources()`, which spawns harvestables with `EntityDataManager::createHarvestable` on that same thread (`src/managers/WorldManager.cpp`).
- `WorldGenerator::generateBuildings` (`src/world/WorldGenerator.cpp`) places villages (`WorldSpawnConfig::Buildings::VILLAGE_RADIUS = 12`, density `area / 8000`, min distance 40 tiles, 3–8 buildings of 2×2) and discards `villageCenters` after generation. `WorldData` (`include/world/WorldData.hpp`) is `worldId` + tile `grid` only. Building tiles keep `buildingId` / `isTopLeftOfBuilding`.
- NPC create: `EntityDataManager::createNPCWithRaceClass(pos, race, class, sex, factionOverride)`. `GeneralMerchant` sets `FLAG_MERCHANT` from `res/data/classes.json`. Behaviors: `AIManager::assignBehavior(handle, name)` with registered names Idle/Wander/Chase/Patrol/Guard/Attack/Flee/Follow.
- `EventManager` has a persistent `MerchantSpawn` handler; `spawnMerchant` does not need GamePlayState. Prefer one spawn path with `createNPCWithRaceClass` so populate does not depend on deferred event drain (GamePlayState has not entered yet).
- `GamePlayState::enter()` currently calls `spawnMerchant("GeneralMerchant", …)` after HUD init. Debug `R` (`VOIDLIGHT_DEBUG_ONLY`) spawns a hostile Warrior — keep it.
- `GamePlayState::exit()` already calls `AIManager::destroyAllNPCsForStateTransition()` then `unloadWorld()`. `WorldManager::prepareForStateTransition()` does **not** unload the world.
- Player is created in `GamePlayState::enter()`, after load. `BackgroundSimulationManager::update()` already retier from the player/camera every 120 frames (`updateSimulationTiers`).
- Classes: Guard (`suggestedBehavior` Guard, faction 0), Villager (Wander, 0), GeneralMerchant (Idle, merchant), Warrior (Chase, faction 1).
- Tests: `tests/world/WorldManagerTests.cpp`. Village placement requires world ≥ 26×26.

Architecture notes:

- Add `SettlementRecord` to `WorldData.hpp`: `uint32_t id`, `int centerTileX`, `int centerTileY`, `int radiusTiles`, `Biome biome`, `uint8_t faction`, `uint8_t buildingCount`. `WorldData` holds `std::vector<SettlementRecord> settlements`.
- `WorldGenerator` writes each accepted village center into `settlements` (do not discard `villageCenters`). `radiusTiles = VILLAGE_RADIUS` (12). `biome` from the center tile. `faction = 0` for overworld villages. `buildingCount` = buildings actually placed. `id` is 1-based index in the vector.
- Populate runs from `WorldManager::loadNewWorld` immediately after `initializeWorldResources()`, same `worldId` as WRM. Clear the worldId registry and destroy NPCs spawned for that `worldId` from `unloadWorldLocked()`. Do not populate from `GamePlayState::enter()`. Do not implement the `loadWorld` stub in this slice; when saved-world load lands later, it must call the same populate after `WorldData` is restored if NPCs are not in the save.
- `cpp-design-specialist` names the populate type and its `worldId` register/query/clear API. Placement: world-load helper next to `initializeWorldResources`, called from `loadNewWorld` / `unloadWorldLocked`. Query API on `WorldManager` (or the named type) for later slices: settlements for the current/given `worldId`, and point-in-radius lookup (`center + radiusTiles * TILE_SIZE`).
- Spawn in pixel space like harvestables: `tile * TILE_SIZE (32) + TILE_SIZE * 0.5f`. Skip water, `obstacleType != NONE`, and `buildingId != 0` (except guards, which spawn on `isTopLeftOfBuilding` tiles).
- Per settlement, locked counts and `classes.json` behaviors:
  - 1× `Human` / `GeneralMerchant`, `assignBehavior(..., "Idle")`, at or adjacent to the village center.
  - 2× `Human` / `Guard`, `"Guard"`, on distinct `isTopLeftOfBuilding` tiles in the radius (fall back to walkable tiles near center if fewer buildings).
  - 4× `Human` / `Villager`, `"Wander"`, walkable tiles inside the radius.
- After `assignBehavior`, write the assigned `BehaviorType` as **home role** (new `uint8_t` on `CharacterData` or `NPCMemoryData` — design picks). `CharacterData.behaviorType` stays the current behavior. Slice 7 reads home role; do not leave it unset.
- Forest and haunted tiles **outside** every settlement radius: sparse wilderness. `Human` / `Warrior`, faction override 1, empty behavior override (class Chase). One candidate per 64×64 tile block that contains forest/haunted land; skip if inside any settlement radius; cap 32 per world. Not Hostile until stance writes.
- Cap total populated NPCs at 256 per `worldId` (named constant). Production 200×200 is ~5 villages → 5×7 + wilderness, well under the cap.
- Do **not** set simulation tiers from player position at populate (player does not exist yet). Leave default `Active`; `BackgroundSimulationManager` retier after GamePlayState is running.
- Populate is idempotent: if `worldId` is already registered as populated, skip. `unloadWorldLocked` clears that registration and destroys those handles. Pause/resume never calls `loadNewWorld`.
- Remove the `GamePlayState` bootstrap `spawnMerchant`. Debug `R` stays.
- Files: `include/world/WorldData.hpp`, `src/world/WorldGenerator.cpp`, `include/managers/WorldManager.hpp`, `src/managers/WorldManager.cpp`, populate implementation next to world load (design names the type), `src/gameStates/GamePlayState.cpp`, `docs/managers/WorldManager.md`, `docs/gameStates/GamePlayState.md`, `tests/world/WorldManagerTests.cpp` (and a focused populate test file if the WorldManager suite is the wrong owner).
- Out of scope: implementing `loadWorld` / save of live NPCs, dungeon GameState, faction wars, forage, decision layer, minimap.

Checklist:

- [x] `cpp-design-specialist` names the populate type and its `worldId` register/query/clear API (called from `WorldManager::loadNewWorld` / `unloadWorldLocked`)
- [x] `SettlementRecord` + `WorldData::settlements`; generator persists village centers (id, biome, faction 0, buildingCount, radius 12)
- [x] Populate after `initializeWorldResources()`; destroy+clear on `unloadWorldLocked`; skip if already populated
- [x] Per-settlement 1 merchant Idle + 2 Guard + 4 Villager Wander; sparse forest/haunted Warriors (faction 1, Chase home role); walkable spawn; cap 256
- [x] Home role stored at assign time
- [x] `GamePlayState` bootstrap merchant removed
- [x] Settlement query on the current world (`getSettlements`, `findSettlementAtTile` / `findSettlementAtPixel`); populate registry keyed by `worldId`
- [x] Owning docs updated
- [x] Tests updated in the same change (settlements persisted on generate; populate on `loadNewWorld`; no leftover NPCs after unload+load; pause/resume does not populate; point query; second `worldId` after unload does not keep the first world’s NPCs)

Acceptance checks:

- [x] Overworld `loadNewWorld` yields inhabited villages without `GamePlayState` calling `createNPC` in a tile loop
- [x] Unload then `loadNewWorld` does not leave the previous world’s NPCs
- [x] Pause/resume does not respawn
- [x] Populate/clear APIs take `worldId`
- [x] Distant NPCs become non-Active after `BackgroundSimulationManager` retier (not at spawn)
- [x] Slice 1 HUD / social / combat work against spawned NPCs (merchant `FLAG_MERCHANT`; same `createNPCWithRaceClass` path as HUD/combat)
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `world_manager_tests` plus the populate suite
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Reviewed — Medium findings fixed (main-thread destroy drain, player offset from merchant, count/cap tests, WorldManager-owned NPC clear).

## Slice 3: Load, spawn, and destroy contracts

Goal: Encode four boring rules so improvisation has to fight the code, not the comments. Structural EDM has one owner thread at a time. Destroy drain is one function with three named callers. NPC spawn is one helper with many placers. WorldManager stays a coordinator; harvest spawn policy leaves it the same way population did.

Current foundation:

- `LoadingState` runs `WorldManager::loadNewWorld` on a `ThreadSystem` worker. That worker already creates harvestables and (Slice 2) NPCs. EDM header still says structural ops are main-thread only; `m_creationMutex` comments say create is worker-safe. Drain does not take that mutex. `GameEngine::processBackgroundTasks` still drains every frame during load.
- `GameEngine::setGlobalPause(true)` already pauses AI, particles, collision, pathfinder, background sim, projectiles, game time, and events. `LoadingState::enter()` only pauses GameTime + AI. Collision / BSM / projectiles / EventManager / destroy-drain still run against entities being created.
- Dynamic `destroyEntity` enqueues; static (harvestable/item/container) destroys immediately. Production drains: GameEngine frame-end, `WorldManager::unloadWorld` (main/test), `EDM::prepareForStateTransition`. `unloadWorldLocked` must not drain. Unload drops WRM harvestable indexes but does not destroy EDM harvestables.
- One factory: `createNPCWithRaceClass` auto-registers `classes.json` `suggestedBehavior`. Placers disagree: WorldPopulation trusts JSON except hostiles (`Attack` vs Warrior `Chase`); debug `R` overrides Attack; `EventManager::spawnNPC` / `spawnMerchant` create then assign again; tests often unassign then assign.
- `WorldPopulation` owns spawn algorithm. Harvest init (~280 lines) and population registry still live on WorldManager. `Tile::harvestableIndex` is dead.

Architecture notes:

- **Exclusive structural window (A1), not a spawn-manifest rewrite.** Gameplay: main thread owns create/drain/register. Load: the load worker is the structural owner only while the window is held. Tests calling `loadNewWorld` on the test thread *are* the owner. Rewrite the EDM THREADING CONTRACT to this; delete the `m_creationMutex` contradiction.
- **LoadingState window:** `GameEngine::setGlobalPause(true)` then **immediately** `EventManager::setGlobalPause(false)`. Full engine pause would skip deferred `WorldLoaded` drain; collision rebuilds static colliders from that handler and fires Immediate `StaticCollidersReady`; LoadingState waits for `PathfinderManager::isGridReady()`. Pathfinder `update()` being paused is fine (grid rebuild is event-driven). Immediate `WorldUnloaded` does not consult pause. `GamePlayState::enter()` already `setGlobalPause(false)`.
- **Drain gate:** `processBackgroundTasks` skips `processDestructionQueue` when `GameEngine::isGloballyPaused()`. `processDestructionQueue` also takes the create/structural mutex so a missed pause is a lock, not a data race. Rename `m_creationMutex` to `m_structuralMutex` if that is a local mechanical rename; do not add a second lock order.
- **One drain function, three legal callers (B1):** frame-end (skipped in window), public `unloadWorld` (main/test after locks dropped), `prepareForStateTransition`. Worker/`unloadWorldLocked`/`clearPopulatedNpcs`/`destroyAllNPCsForStateTransition` only enqueue (plus static harvestable destroy on unload).
- **Unload harvestables:** before `WRM::removeWorld`, snapshot that world's harvestable EDM indices and `destroyEntity` each (static immediate). Add a narrow WRM copy/query API if needed; do not have WRM call EDM destroy. Tests: unload without EDM transition leaves zero harvestables for the old worldId.
- **One spawn helper (C1):** `VoidLight::spawnNpc(pos, race, class, sex, factionOverride, behaviorOverride)` in `include/world/NpcSpawn.hpp` + `src/world/NpcSpawn.cpp`. Factory still auto-assigns suggestedBehavior. Helper assigns override only when non-empty / different. WorldPopulation, debug `R`, `NPCSpawnEvent::execute`, and demos that already create+assign should call it. `spawnMerchant` stays event sugar over the helper. Do **not** populate through deferred MerchantSpawn. Wilderness placer passes faction 1 and empty override (Chase from JSON). Debug `R` is not registered in `m_populatedNpcsByWorldId`; it sets mutual Hostile stance instead of an Attack override.
- **`createMonster` / `createAnimal`:** same auto-register contract as NPCs (they already load `suggestedBehavior`). Do not leave a third AI-register story.
- **`behaviorType`:** AIManager-written mirror of current type (assign + transition commit). Production AI reads `BehaviorConfig.type`. `homeRole` is home (assign only). Comment both fields.
- **WorldManager coordinator (D1):** extract `WorldHarvestInit` beside `WorldPopulation`. Registry + settlement queries stay on WorldManager. Delete dead `Tile::harvestableIndex`. Delete `WorldManager::update` “weather effects” comment. Do not dump Slices 4–9 into WorldManager (environment/stance/forage/decision → AI/EDM; discovery → WorldData + SaveGameManager + HUD; background tick → BSM). TileRenderer header split is residual if it balloons.

Checklist:

- [x] Exclusive load window: LoadingState uses engine global pause; EventManager remains unpaused; destroy-drain skipped while globally paused
- [x] EDM THREADING CONTRACT = one structural owner; drain takes structural mutex
- [x] Unload destroys harvestables (static) + enqueues populated NPCs; public unload drains; locked unload does not drain
- [x] `spawnNpc` helper; WorldPopulation / debug `R` / NPCSpawnEvent use it; MerchantSpawn stays sugar
- [x] `WorldHarvestInit` extracted; `Tile::harvestableIndex` removed
- [x] `behaviorType` / `homeRole` comments; monster/animal auto-register matches NPC
- [x] Owning docs + AGENTS.md updated (WorldManager stays coordinator; Slices 4–9 dump list)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Production load still creates harvestables + NPCs on the load worker inside the window; GameEngine does not drain during that window
- [x] Unload then loadNewWorld leaves no previous-world NPCs **or harvestables** (no EDM transition required)
- [x] Guard with no override stays Guard; Warrior with `"Attack"` override is Attack; `homeRole` set on assign
- [x] EventManager `spawnMerchant` still creates a merchant through the helper
- [x] Pause/resume still does not populate; debug `R` still works and is not in the populate registry
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `world_manager_tests`, `world_population_tests`, `entity_data_manager_tests`, plus event spawn coverage
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete — exclusive load window, structural mutex, harvestable unload destroy, `spawnNpc`, `WorldHarvestInit`. Review: no High/Medium production findings. Residual: factory drops `m_structuralMutex` after `createNPC` before `registerEntity` (production relies on pause + drain skip).

Landed: exclusive load window (`setGlobalPause(true)`; EventManager remains the gameplay and lifecycle bus with deferred drain on for WorldLoaded; GameEngine skip drain); `m_structuralMutex`; harvestable destroy before WRM `removeWorld`; `spawnNpc` + `WorldHarvestInit`; `behaviorType`/`homeRole` comments; monster/animal auto-register. GameEngine drain-skip is wired in `processBackgroundTasks` and covered by `TestGameEngineSkipsDestructionDrainWhileGloballyPaused`.

## Slice 4: Environment-driven AI

Goal: Guard/Chase/Wander/Patrol/Flee/Attack use a per-frame environment snapshot so night and heavy weather reduce detection and change move-speed/caution. Worker batches do not call `WeatherController` or `GameTimeManager`.

Current foundation:

- `GameTimeManager` dispatches `EventTypeId::Time` and `EventTypeId::Weather`. It exposes `getGameHour()`, `getTimeOfDayName()`, `isNighttime()` — not a `TimePeriod` enum and not current weather. `WeatherController` and `DayNightController` are state-scoped and hold the live weather/period for UI/particles. AI must not call those controllers.
- `TimePeriod` bounds (`include/events/TimeEvent.hpp`): Morning 5–8, Day 8–17, Evening 17–21, Night 21–5.
- `WeatherType` (`include/events/WeatherEvent.hpp`): Clear, Cloudy, Rainy, Stormy, Foggy, Snowy, Windy, Custom. `WeatherParams.intensity` is 0–1; `visibility` is 0–1.
- `AIManager::update()` already caches player position, world bounds, and `getTotalGameTimeSeconds()` on the main thread before `processBatch()`. Guard uses `cachedDetectionRange` (`src/ai/behaviors/GuardBehavior.cpp`).
- `BehaviorContext` is the batch contract (`include/ai/BehaviorExecutors.hpp`).
- Slice 2 NPCs are the population this modifies.

Architecture notes:

- Add a compact snapshot on `AIManager` (detectionScale, moveSpeedScale, cautionScale), filled once per `update()` on the main thread. Copy it onto `BehaviorContext` for workers. Do not add `GameTimeManager` / `WeatherController` calls inside `execute*`.
- Time: derive `TimePeriod` from `GameTimeManager::getGameHour()` with the `TimePeriod` bounds above (same as `DayNightController`). Weather: `AIManager::init()` registers a persistent `EventTypeId::Weather` handler that stores the last `WeatherType` only (Slice 6R WP5). Default weather is Clear until the first event. Do not register this from `GamePlayState`.
- Modifier table in `src/ai/` or `BehaviorConfig.hpp` constants — not magic numbers at each call site. Combine as `timeScale * weatherScale` (clamp each output to `[0.25, 1.5]`):

  | | detection | moveSpeed | caution |
  | --- | --- | --- | --- |
  | Morning | 0.90 | 1.00 | 1.00 |
  | Day | 1.00 | 1.00 | 1.00 |
  | Evening | 0.85 | 1.00 | 1.10 |
  | Night | 0.55 | 0.90 | 1.30 |
  | Clear | 1.00 | 1.00 | 1.00 |
  | Cloudy | 0.95 | 1.00 | 1.00 |
  | Rainy | 0.80 | 0.90 | 1.15 |
  | Stormy | 0.55 | 0.75 | 1.40 |
  | Foggy | 0.45 | 0.95 | 1.25 |
  | Snowy | 0.70 | 0.70 | 1.20 |
  | Windy | 0.90 | 0.95 | 1.05 |

  `Custom` weather uses Clear scales. Weather params (intensity, visibility) are not read; the rows already encode visibility.

  **Decision (Slice 6R, WP5):** the visibility multiply is removed — the weather rows already encode visibility, and the multiply was applied after the clamp. Detection is `timeScale * weatherScale` only.
- Apply `detectionScale` in Guard/Chase perception (`cachedDetectionRange` and equivalent). Apply `moveSpeedScale` to Wander/Patrol/Flee/Attack movement speeds. Apply `cautionScale` as extra dwell / slower direction change / earlier flee threshold where those behaviors already have a timer or radius. Keep existing behavior types.
- Optional shelter: only if detection/speed alone is hollow — Wander/Idle prefer `ObstacleType::BUILDING` tiles in Stormy/Snowy using world tile queries already legal on the main-thread cache.
- Files: `include/managers/AIManager.hpp`, `src/managers/AIManager.cpp`, `include/ai/BehaviorExecutors.hpp`, Guard/Chase/Wander/Patrol/Flee/Attack `.cpp`, `docs/ai/AIManager.md`, `docs/ai/BehaviorExecutionPipeline.md`, `tests/BehaviorFunctionalityTest.cpp` and/or `tests/managers/AIManagerEDMIntegrationTests.cpp`.
- Out of scope: HUD weather glyph, seasonal migration, new behavior family unless shelter is required.

Checklist:

- [x] Environment snapshot cached in `AIManager::update()` before batches; exposed on `BehaviorContext`
- [x] Modifier table (time × weather) with the values above
- [x] Persistent Weather handler on `AIManager`; time from `getGameHour()`
- [x] Guard/Chase/Wander/Patrol/Flee/Attack consume the scales
- [x] Owning docs updated
- [x] Tests updated in the same change (night vs noon detection, storm vs clear speed, workers do not call weather/time singletons)

Acceptance checks:

- [x] Same NPC detects the player at shorter range at night / in heavy weather than at clear noon
- [x] Move-speed/caution change under storm modifiers
- [x] Worker batches do not call `WeatherController` / `GameTimeManager`
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests` and/or `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Implemented and reviewed. Slice-complete gate passed (`ninja -C build`, `behavior_functionality_tests`, `ai_manager_edm_integration_tests`). Shelter is out of scope. Review: no High; Medium (detection untested) dismissed — `TestGuardDetectsPlayerAtNoonNotAtNight` plus `TestGuardDetectsAtIdentityNotAtNightScale`; Low comment/scan follow-ups landed.

## Slice 5: Faction stance and territory

Goal: Attack, help, and flee-to-allies use a 16×16 stance table on `AIManager` instead of `faction == 1`. Settlements from Slice 2 supply default faction and a point-in-radius territory query. Combat death, theft, and gifts can change stance on the main thread. Player faction standing is stored beside, not instead of, `Behaviors::getRelationshipLevel`.

Current foundation:

- `CharacterData.faction` is a faction id (0–15). Engagement is the `AIManager` stance table, not Friend/Enemy/Neutral labels. `createNPCWithRaceClass` applies `defaultFaction` from `classes.json` or `factionOverride`.
- `AIManager::MAX_FACTIONS = 16`; directed `m_factionStances`; `m_factionEdmIndices`; `scanFactionInRadius()` / `scanAlliedInRadius()`; `setFaction()` / `onEntityFactionChanged()`.
- Attack/Guard/help/Idle re-engage consult Hostile/Allied stance. Combat `DamageEvent` handler and SocialController theft/gift write the table.
- `SocialController` gifts/theft/alerts; `Behaviors::getRelationshipLevel(npc, subject)` is per-NPC memory (`include/ai/BehaviorExecutors.hpp`).
- Collision: NPC `Layer_Enemy` grouping follows directed Hostile toward the player faction. EDM `setNpcCollisionAsEnemy` is a storage setter; AIManager syncs from stance. Do not map `faction == 1` to Enemy.
- Slice 2 `SettlementRecord.faction` + point-in-radius query; AIManager consumes it (`queryTerritoryAtPixel` / `queryTerritoryAtTile`).

Architecture notes:

- Stance enum: Allied / Neutral / Hostile. Storage: `std::array<std::array<…>, MAX_FACTIONS>` on `AIManager`. Defaults: same id → Allied; **all other pairs Neutral** (override the earlier 0-vs-1 Hostile default — that made warriors agro the player). Main-thread writes after combat commit and SocialController theft/gift.
- `scanFactionInRadius` / help / Attack target filter / Flee ally seek consult stance, not raw `==`. Replace the `faction == 1` / `faction == 0` hostility checks in Guard and Attack.
- Territory: query Slice 2 settlements (`center + radiusTiles * TILE_SIZE`) for faction at a point. No new spatial hash.
- Player standing: compact per-faction scores on the player’s EDM character/memory sidecar, updated from the same main-thread commits. Keep `getRelationshipLevel(npc, subject)` for individuals.
- Event: reuse combat/social events if they already carry enough; otherwise add `EventTypeId` (next unused; bump `COUNT`) for stance-changed so the GamePlayState event log can print a line. Do not scrape the table from UI.
- Collision: remap from directed Hostile toward the player faction. Main-thread `setStance` / faction-index commit into EDM `setNpcCollisionAsEnemy`. Not a new system and not EDM calling AIManager.
- Files: `include/managers/AIManager.hpp`, `src/managers/AIManager.cpp`, Guard/Attack/Flee, `src/controllers/social/SocialController.cpp`, `include/managers/EntityDataTypes.hpp` if player standing is EDM, `docs/ai/AIManager.md`, `docs/controllers/SocialController.md`, `tests/BehaviorFunctionalityTest.cpp`, `tests/controllers/SocialControllerTests.cpp`.
- Out of scope: diplomacy UI, minimap colors, scripted wars.

Checklist:

- [x] Stance table on `AIManager`; help/attack/flee consume it (no `faction == 1` hostility)
- [x] Settlement default faction (`settlement.faction`; wilderness Warriors stay 1) + AIManager territory query
- [x] Main-thread stance updates from combat, theft, gift
- [x] Player faction standing sidecar (EDM storage; AIManager policy; not mixed into `getRelationshipLevel`)
- [x] StanceChanged event + GamePlayState event log
- [x] Collision remap from directed Hostile toward the player faction (not `faction == 1`)
- [x] Owning docs updated (`docs/ai/AIManager.md`, `docs/ai/BehaviorModes.md`, `docs/controllers/SocialController.md`, `docs/events/EventManager.md`, `docs/managers/EntityDataManager.md`, `docs/world/WorldPopulation.md`, `.cursor/rules/managers.mdc`)
- [x] Tests updated in the same change (populate faction, territory query, standing theft/gift/combat, StanceChanged payload, collision remap)

Acceptance checks:

- [x] Hostile-faction NPCs engage without `faction == 1` hardcoding
- [x] Same-stance guards still propagate alerts; other stances do not
- [x] Killing/theft can worsen stance; it is test-observable
- [x] Per-NPC relationship APIs still pass
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `social_controller_tests`, `world_population_tests`, `ai_manager_edm_integration_tests`, `event_types_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Remainder implemented and reviewed. Collision remap is in this slice (not optional). Review Mediums (same-faction gift standing test; standing sidecar destroy/reuse/`resetFactionStances` lifetime) and Lows (collision sync APIs private; GamePlayState token init) addressed. Do not rebuild the table.

**Decision (Slice 6R, WP2):** the player has no faction (`CharacterData::NO_FACTION`). The stance table is NPC-faction ↔ NPC-faction only; player standing (EDM sidecar) is the single source of truth for NPC-faction relations toward the player, and collision `Layer_Enemy` follows that relation instead of stance toward a player faction. The notes above that describe stance or collision "toward the player faction" are superseded by Slice 6R.

## Slice 6: Survival and resource AI

Goal: NPCs with resource need path to WRM harvestables, deplete them through the same EDM harvest path as the player, and react to scarcity. Player `HarvestResourceEvent` participates. Workers do not query WRM every entity every frame.

Current foundation:

- `WorldResourceManager::queryHarvestablesInRadius` (`include/managers/WorldResourceManager.hpp`) is a registry/spatial index over EDM, guarded by `m_registryMutex`. `HarvestController` is player-only and already fires `HarvestResourceEvent` (`src/controllers/world/HarvestController.cpp`). `ResourceChangeEvent` already fires.
- NPC inventories exist on `CharacterData.inventoryIndex`. No need field. `BehaviorType` is Wander…Idle + Custom (`include/ai/BehaviorConfig.hpp`); no Forage. Variant state lives in per-behavior pools (`include/ai/BehaviorStateData.hpp`).
- Slice 2 NPCs and Slice 5 stance are the actors.
- EDM expansion rule (`EntityDataTypes.hpp`): fields needed every frame go on the hot/character line; “some NPCs, sometimes” go in `SparseSidecar`.

Architecture notes:

- Add need/pressure as `SparseSidecar` (0–1, decay per AI tick, threshold to forage). Clear on destroy / `prepareForStateTransition()`.
- Add `BehaviorType::Forage` immediately before `Custom`, bump `COUNT`, register `"Forage"` in `AIManager::registerDefaultBehaviors()`. Add `ForageBehaviorConfig` + `ForageStateData` pools and `executeForage` in `BehaviorExecutors` / `src/ai/behaviors/`. Path to nearest harvestable from a **sampled** WRM query: cooldown or need-crossed; reusable buffer; snapshot harvestable positions on the main thread in `AIManager::update()` if workers must not take `m_registryMutex`.
- Deplete via the existing harvestable EDM payload / `HarvestResourceEvent` so world tiles update the same way as player harvest (`HarvestController` already emits that event).
- Scarcity: when a sampled radius query returns below a threshold (named constant, e.g. fewer than 2 harvestables in 512 px), emit an event (reuse `ResourceChangeEvent` if it can carry “depleted area”; otherwise add `EventTypeId` and bump `COUNT`). Attack/Wander/Flee may `switchBehavior` using Slice 5 stance. Player harvest of the last local node must emit the same signal.
- Files: `include/managers/EntityDataTypes.hpp`, `src/managers/EntityDataManager.cpp`, `include/ai/BehaviorConfig.hpp`, `BehaviorStateData.hpp`, `BehaviorExecutors.hpp/.cpp`, new forage sources, `include/ai/BehaviorConfig.hpp` COUNT, `include/events/EventTypeId.hpp` if scarcity is new, `HarvestController.cpp` only if the player path must emit the same scarcity event, `docs/ai/BehaviorModes.md`, `docs/managers/WorldResourceManager.md`, `tests/ai/` or `BehaviorFunctionalityTest.cpp`, `tests/controllers/HarvestControllerTests.cpp` if player signal changes.
- Out of scope: crafting, shop sim, player economy HUD.

Checklist:

- [x] EDM need/pressure sidecar with slot cleanup
- [x] `BehaviorType::Forage` + config/state/executor; `switchBehavior` to/from it; registerDefaultBehaviors
- [x] Sampled WRM queries or main-thread snapshot; no per-entity per-frame worker WRM
- [x] Depletion uses existing harvestable/EDM/`HarvestResourceEvent` path
- [x] Scarcity event; player harvest emits it too
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/ai/AIManager.md`, `docs/ai/BehaviorExecutionPipeline.md`, `docs/ai/BehaviorQuickReference.md`, `docs/managers/WorldResourceManager.md`, `docs/managers/EntityDataManager.md`, `docs/events/EventManager.md`, `docs/events/EventManager_QuickReference.md`, `docs/controllers/HarvestController.md`, `.cursor/rules/managers.mdc`)
- [x] Tests updated in the same change (need decay, forage depletes, scarcity on player harvest, no worker WRM spam)

Acceptance checks:

- [x] Need-driven NPCs walk to harvestables and deplete them
- [x] Local depletion is observable and changes NPC behavior
- [x] Player harvesting the same node participates
- [x] Workers do not WRM-query every entity every frame
- [x] `ninja -C build` passes (clean incremental build after the review follow-up; no warnings in changed files)
- [x] Targeted Boost.Test: `behavior_functionality_tests`, plus harvest tests if the player signal changes
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Implemented and reviewed (two rounds). Round 1 Mediums (rejection/stall loop, same-frame need hitch + whole-world scans, preset loss on Forage return) fixed; round 2 found no production defects — follow-up tests pin the 512 px grid against the commit reserve rule across cell boundaries and the need-seed stagger. Slice-complete gate green. Need is an EDM `SparseSidecar<NpcNeedData>` for civilian (`CreatureCategory::NPC`) Idle/Wander roles assigned by base name with the default config (presets and explicit configs carry no need, so Forage's default-config return never discards them); new entries get a deterministic per-entity pressure stagger (up to 30 s) so co-spawned NPCs do not cross the threshold on one frame. Forage entry is decided inside `executeIdle`/`executeWander` with a candidate pre-check and exponential backoff (15 s doubling, 240 s cap); candidates must keep `NPC_HARVEST_RESERVE` other nodes within 512 px of themselves (the commit's own rule), and a Forage episode gives up after 3 rejected commits or far stalls, so neither empty areas nor rejection/stall loops cause Forage churn. The snapshot is grid-bucketed (512 px cells), so scans touch at most 3×3 cells; exit returns to the recorded Idle/Wander origin, not `homeRole` (Slice 7). Workers read an AIManager harvestable snapshot rebuilt only on WRM version change; harvests commit on the main thread through the world-layer `HarvestCommit::commit`, shared with `HarvestController`. `EventTypeId::Scarcity` fires on any depletion leaving fewer than 2 available nodes (any kind) within 512 px; GamePlayState logs player-relevant ones. **Decision (economy protection):** NPC commits enforce an area reserve `NPC_HARVEST_RESERVE = 1` per 512 px, so NPCs never take the last local node; the player may. There is no respawn until Slice 6.1. `BehaviorType::Forage = 8` shifts `Custom`/`COUNT` (raw `uint8_t` saves need remapping). Background-tier need growth is Slice 9.

**Decision (Slice 6R, WP4):** merchant need entries carry a home anchor and a 384 px forage leash (other roles 0 = unleashed). NPC harvest commits pre-check inventory capacity. Slice 10 sheds Material when the yield would not fit and depletes when that shed frees it; a full rollback still abandons without depleting. Arbitration picks the lowest harvester EDM index.

## Slice 6R: emergent_play cohesion corrections

Goal: Correct cross-slice contract gaps found reviewing Slices 2–6 on `emergent_play` before Slice 6.1 builds on them. The player has no NPC faction and per-faction standing is the single source of player relations; weather and environment scales follow one table; NPC forage never wastes a node and merchants stay near home; demos and NPC-free fixtures load worlds without population; dead code and stale docs are removed.

Foundation before 6R (historical; the state this slice corrected):

- Slice 5 stance table (`AIManager` 16×16, NPC-faction ↔ NPC-faction), EDM `SparseSidecar<PlayerFactionStanding>` keyed by the player slot, `StanceChangedEvent`, `queryTerritoryAtPixel`. The combat handler wrote both stance directions toward faction 0; the player's `CharacterData.faction` stayed 0 (same as settlements), so hitting a Warrior turned faction 1 Hostile toward every villager.
- Slice 4 environment snapshot and modifier table; persistent Weather handler on `AIManager`. The handler also multiplied detection by visibility after the clamp, and `EventManager::changeWeather` reused pooled events whose params depended on pool state.
- Slice 6 need sidecar, Forage behavior, main-thread `commitQueuedHarvests` + `HarvestCommit::commit`, harvestable snapshot. A full NPC inventory depleted a node and discarded the yield; harvest arbitration used an atomic sequence.
- `WorldManager::loadNewWorld` always populated; demos and fixtures cleared the population afterwards.

Architecture notes:

- **Player relations (B1):** `CharacterData::NO_FACTION = 0xFF`; `EDM::registerPlayer` sets it and `EDM::setFaction` rejects `EntityKind::Player`. The stance table is NPC-faction ↔ NPC-faction only; player actions never write it. Player incidents (`Assault`, `Kill`, `Theft`, `Gift`) go through `AIManager::recordPlayerIncident` on the main thread and adjust standing (clamped; Hostile ≤ -50, Allied ≥ +50). A derived relation change emits `StanceChangedEvent` with `towardPlayer` and the incident's territory settlement id, and resyncs collision for that faction. Behaviors read a per-frame `hostileTowardPlayer` flag on `BehaviorContext`; `lastTarget` is kept only while still hostile or the last attacker. NPC `Layer_Enemy` ⇔ relation toward the player is Hostile.
- **Weather (B2):** drop the visibility multiply (the table already encodes visibility). `WeatherEvent::applyDefaultParamsForType()` makes a pooled weather event carry type defaults whether fresh or reused. Post-6R: the particle variant is keyed by `WeatherType` in `ParticleManager::weatherEffectFor()` (Rainy/Stormy HeavyRain, Snowy HeavySnow, Windy WindyStorm), never by intensity, and `EventFactory` weather parses canonical names and carries the same defaults as `changeWeather`; intensity → emission scaling is Slice 12.
- **Merchant leash (B3):** `NpcNeedData` stores `home` and `leashRadius`; merchants get `MERCHANT_FORAGE_LEASH_RADIUS` (384 px = `VILLAGE_RADIUS` 12 × 32), others 0. Forage target selection skips out-of-leash nodes.
- **Factory auto-registration (B4):** keep the Slice 3 contract — `createNPCWithRaceClass`, `createMonster`, and `createAnimal` auto-register `suggestedBehavior` with fallback; docs name all three.
- **Engage cost (B5):** faction-indexed `AIManager::scanHostileInRadius`; no per-frame stagger. Attack acquisition is range-bounded and scaled by detection. Accepted consequence: with the unlimited-range hostile-player fallback deleted, Attack acquisition is nearest-first across the player and hostile NPCs.
- **Harvest (B6):** lowest harvester EDM index wins; NPC commits pre-check inventory capacity (`EDM::canAddToInventory`). The 6R path abandoned without depleting. Slice 10 sheds Material first; abandon without depleting remains the full-rollback path.
- **Populate opt-out:** `WorldGenerationConfig::populate` (default `true`). AIDemo/EventDemo and NPC-free fixtures set `false`; `GamePlayState` keeps the default.
- Threading: all standing, stance, incident, and harvest commits stay on the main thread; workers read by-value context only.
- Out of scope (non-goals): generic relations manager, save/load of standing, persistent Harvest handler for demos, engage-scan throttle.
- Follow-ups moved out of 6R (recorded in their owning slices): retaliation time bound, civilian flee-vs-attack under Hostile standing, the AoE `avoidFriendlyFire` player skip, and merchant return-to-post → Slice 7; tile restore symmetry → Slice 6.1; HUD `const char*` ids and target-getter trim → Slice 8; inventory consumption → Slice 10; faction id sharing → Slice 11; static-collision reads during grid rebuilds (found in the WP1 fixture-crash investigation) → Slice 6S.

Checklist:

- [x] WP1 populate opt-out (`WorldGenerationConfig::populate`; demos and NPC-free fixtures; `TestPopulateFalseLoadsWorldWithoutNpcs`; `docs/managers/WorldManager.md`, `docs/world/WorldPopulation.md`, `.cursor/rules/tests.mdc`)
- [x] WP2 player relations model (B1): no player faction, standing as source of truth, `recordPlayerIncident`, `hostileTowardPlayer`, collision from player relation, `StanceChangedEvent::towardPlayer`
- [x] WP3 hostile scan cost + Attack detection range (`scanHostileInRadius`; bounded, detection-scaled acquisition; delete unlimited-range player fallback and `scanFactionInRadius`)
- [x] WP4 forage correctness (merchant leash, full-inventory pre-check, lowest-index arbitration, forage test gaps)
- [x] WP5 weather contract (type defaults on pooled events; no visibility multiply)
- [x] WP6 defer-message contract (delete main-thread defer drain pre-pass)
- [x] WP7 one harvestable container in `WorldResourceManager`
- [x] WP8 dead code (a: `UIManager` animation/text-background; b: `ParticleManager` threading toggle wiring)
- [x] WP9 docs (return-state wording, stale comments, HUD getters, Slice 7 scaffolding fields, factory auto-registration wording, review non-issues)
- [x] Owning docs updated
- [x] Tests updated in the same change

Acceptance checks:

- [x] A player hit on a Warrior leaves the stance table and a nearby Idle merchant unchanged
- [x] Gifts de-escalate attackers
- [x] `populate = false` spawns no NPCs
- [x] Merchant forage stays within 384 px of home
- [x] A full inventory never depletes a node (6R). Slice 10 supersedes this for a Material shed that frees the yield (`src/managers/AIManager.cpp:1850`); a full rollback still does not deplete.
- [x] Weather is identical whether the pooled event is fresh or reused
- [x] `ninja -C build` passes (full incremental build: 0 errors, 0 warnings)
- [x] Targeted Boost.Test executables for each work package pass (45 test executables pass; `ai_collision_integration_tests` had an intermittent fixture crash, pre-existing and made more likely by WP1, fixed in c3fb5047 by running the fixture transition in production order — AIManager → EventManager → CollisionManager → PathfinderManager — then 40/40 clean runs)
- [x] Slice reviewed (`game-systems-architect`) before commit (whole-slice review; close-out items applied)

Status: Complete. WP1–WP9, the slice-complete gate, and the whole-slice review are done (commits e78445d8..9e22e7b8, fixture fix c3fb5047). Close-out fixed doc drift (`docs/review-non-issues.md`, `docs/ai/BehaviorModes.md`, `docs/gameStates/GamePlayState.md`, `.cursor/rules/managers.mdc`) and two tests (`ForageDamageMidEpisodeKeepsNeedEntry` uses a real `DamageEvent`; `TestAINavigatesObstacleField` keeps its obstacles live and checks real penetration). Follow-ups live in Slices 6S, 6.1, 7, 8, 10, and 11 (see Architecture notes).

## Slice 6S: Static collision reads during pathfinding grid rebuilds

Goal: Pathfinding grid rebuild workers never read CollisionManager static storage while the main thread mutates it, and dirty regions marked by obstacle/tile changes are rebuilt by a production owner. Found in the Slice 6R WP1 `ai_collision_integration_tests` fixture-crash investigation (c3fb5047). Scheduled before 6.1 because 6.1's tile restore adds main-thread static-body mutations during gameplay.

Current foundation (before this slice):

- `PathfindingGrid::rebuildFromWorld` (`src/ai/pathfinding/PathfindingGrid.cpp`) runs on `ThreadSystem` workers and calls `CollisionManager::queryAreaHasStaticOverlap` (`src/managers/CollisionManager.cpp`) per cell. That query reads `m_storage.hotData` and the plain `bool m_staticHashDirty` (linear-scan fallback) or the static spatial hash, with no synchronization.
- Main-thread static mutation paths: `addStaticBody` / `removeCollisionBody` (push/erase `m_storage`, set `m_staticHashDirty`), `onTileChanged` (from `TileChangedEvent`), `rebuildStaticFromWorld` (on `WorldLoaded`), and `CollisionManager::update` rebuilding the static hash when dirty.
- Today full rebuilds are clear of mutation only by ordering: `WorldLoaded` builds statics, then `StaticCollidersReady` starts the rebuild, and `LoadingState` waits on `PathfinderManager::isGridReady()` before gameplay updates resume.
- `onCollisionObstacleChanged` / `onTileChanged` only mark dirty regions and invalidate cached paths. `rebuildGrid(true)` (the incremental `rebuildDirtyRegions` path) has no production caller; only tests and benches call `rebuildGrid()`. After a harvest removes a tile obstacle, the grid stays stale.

Contract (user-approved minimal plan, 2026-09-30):

- Events unchanged: `CollisionObstacleChanged` / `TileChanged` handlers mark dirty cells on the current grid and invalidate cached paths through the area.
- `PathfinderManager::update()` (main thread, before `CollisionManager::update()`) owns dirty-cell rebuilds: take the dirty rows from the published grid, copy the grid (allocation only on dirty frames), rebuild those rows on the copy with the shared row worker `PathfindingGrid::rebuildFromWorld(rowStart, rowEnd)` in `WorkerBudget` (`SystemType::Pathfinding`) batches on `ThreadSystem`, join every batch before returning, report execution, update the coarse grid, and publish with the locked grid swap. In-flight path requests keep their old snapshot. The copy starts with no dirt.
- Workers read collision statics only while the main thread waits on them, so no static mutation overlaps a gameplay rebuild. No locks on the collision hot path.
- The load-time full rebuild stays detached (`StaticCollidersReady` → `rebuildGrid()`), gated by LoadingState's global pause and `isGridReady()`: the documented exception (`docs/ARCHITECTURE.md` "Sequential manager slots").
- Correctness fixes: `queryAreaHasStaticOverlap` hash path includes EventOnly water-edge triggers (matches the linear fallback the load-time rebuild uses); `rebuildStaticFromWorld` suppresses per-body `CollisionObstacleChanged` so a world load does not dirty most of the grid; `CollisionManager::onTileChanged` no longer marks the static hash dirty unconditionally (only body add/remove does), so a `TREE` / `ROCK` harvest keeps the in-slot rebuild on the hash path.
- Dead code removed: the detached incremental branch of `rebuildGrid(true)` (and its parameter), `rebuildDirtyRegions` / `hasDirtyRegions` / `calculateDirtyPercent` / `clearDirtyRegions` / `DIRTY_THRESHOLD_PERCENT`, CollisionManager's `WorldGenerated` rebuild branch (no production trigger), and the unused manager weight-field API (`PathfinderManager::addTemporaryWeightField` / `clearWeightFields`, `PathfindingGrid::cloneWithResetWeights`, `TestWeightFields`); grid-level `addWeightCircle` / `resetWeights` stay.
- Accepted gap: a path computed on the pre-publish grid can be inserted into the path cache just after publish (invalidation ran at mark time). For harvests this is a weight difference only.
- Out of scope: pathfinding algorithm changes, spatial-hash redesign.

Checklist:

- [x] Design: user-approved minimal plan (contract above) instead of a `cpp-design-specialist` round
- [x] Rebuild workers read static collision data without racing main-thread mutation (gameplay rebuild joins inside `PathfinderManager::update()`; load rebuild stays in the paused window)
- [x] Dirty regions from `CollisionObstacleChanged` / `TileChanged` are rebuilt by `PathfinderManager::update()`
- [x] Owning docs updated (`docs/managers/CollisionManager.md`, `docs/managers/PathfinderManager.md`, `docs/ai/PathfindingSystem.md`, `docs/ARCHITECTURE.md`, `.cursor/rules/managers.mdc`, `AGENTS.md`)
- [x] Tests updated in the same change (tile change and static add/remove applied after drain + `update()`; in-flight path request across a publish; EventOnly overlap on the hash path; no obstacle-event flood on world load; `TREE` / `ROCK` tile change keeps the static hash clean; `rebuildGrid()` / sleep waits for dirty rebuilds replaced by `update()`)

Acceptance checks:

- [ ] A static-body add/remove or tile change during a grid rebuild is race-free (TSan clean at the Branch/PR gate)
- [x] Tile change → dirty cell → `update()` refreshes blocked and weight via the shared row worker; blocked asserted (`TestTileChangeAppliedOnPathfinderUpdate`, `MOUNTAIN` block/unblock), weight updated by construction (same loop), not directly asserted. Only `BUILDING` / `MOUNTAIN` block; a `TREE` / `ROCK` harvest changes weight only and leaves the static hash clean (`TestTreeTileChangeKeepsStaticHashClean`)
- [x] `ninja -C build` passes (incremental, 0 errors, 0 warnings)
- [x] Targeted Boost.Test: `ai_collision_integration_tests`, `collision_pathfinding_integration_tests`, `pathfinder_manager_tests`, `collision_system_tests`, plus `pathfinding_system_tests`, `pathfinder_manager_edm_integration_tests`, `loading_state_tests`, `behavior_functionality_tests` and every other test executable whose sources use PathfinderManager / CollisionManager / PathfindingGrid (27 executables, all pass; `ai_collision_integration_tests` 20/20 looped)
- [x] Slice reviewed (`game-systems-architect`) before commit (approved; review fixes applied: `onTileChanged` hash-dirty removal, weight-field API deletion, acceptance wording, stale comments)

Status: Complete. Implemented and reviewed; slice-complete gate green. TSan acceptance runs at the Branch/PR gate.

## Slice 6.1: Harvestable respawn

Goal: Depleted harvestables tick `currentRespawn` and return, with their tile obstacles restored, so Slice 6 foragers and the player can retarget and the NPC area reserve can be revisited.

Current foundation:

- Slice 6 `HarvestCommit::commit` sets `isDepleted` and `currentRespawn = respawnTime` via EDM `markHarvestableDepleted`, then bumps `WorldResourceManager::notifyHarvestableStateChanged()`.
- `AIManager` rebuilds its worker harvestable snapshot only when the WRM harvestable version changes.
- `HarvestResourceEvent` updates tiles only through GamePlayState's transient handler (`WorldManager::handleHarvestResource`).
- `ScarcityEvent` is stateless (one event per qualifying depletion); `NPC_HARVEST_RESERVE = 1` keeps NPCs from stripping an area while nothing respawns.

Architecture notes:

- Respawn tick runs on the main thread and calls `notifyHarvestableStateChanged()` on every restore. Owner is to be decided between the `HarvestCommit`/world layer and WRM scheduling; WRM stays a registry either way.
- Tile obstacle restore goes through a `WorldManager` coordinator API plus pathfinding grid invalidation; no respawn policy on `WorldManager`.
- Tile restore symmetry (from Slice 6R): removal is `HarvestCommit::commit` depletion plus GamePlayState's transient `Harvest` handler calling `WorldManager::handleHarvestResource()`; restore must be its mirror in the same owners (collision statics, `TileChanged`, grid dirty region) so a respawned node blocks exactly what its depletion unblocked. Demo states do not remove tiles (`docs/review-non-issues.md`), so their restore path must not add obstacles that were never removed. Grid refresh relies on the Slice 6S dirty-region owner.
- Grid contract (from Slice 6S): restore marks dirt through the existing `TileChanged` / `CollisionObstacleChanged` handlers and `PathfinderManager::update()` applies it (dirty rows rebuilt on a copy, then published); do not call `rebuildGrid()`. TREE/ROCK tiles only change a cell's path weight; only BUILDING tiles and MOUNTAIN block, so a restored tree/rock raises weight rather than blocking. Restore adds/removes collision statics (`addStaticBody` / `removeCollisionBody`), never moves them: `updateCollisionBodyPosition` on a STATIC body neither fires `CollisionObstacleChanged` nor dirties the grid.
- Grid cleanup found in Slice 6S (same owner, fold in here): `PathfinderManager::setAllowDiagonal` / `setMaxIterations` still write config on the published grid in place, breaking "published grids are not mutated in place". Only tests call them; route through copy + publish or delete per the keep-or-delete rule.
- Scarcity recovery uses an edge-triggered area cache with transition and unload cleanup.
- Out of scope: economy HUD, crafting, Slice 7 selector.

Checklist:

- [x] Main-thread respawn tick that restores depleted nodes and calls `notifyHarvestableStateChanged()` (owner decided and documented)
- [x] Tile obstacle restore via a `WorldManager` coordinator API plus pathfinding grid invalidation
- [x] Tile restore symmetric with harvest tile removal (same owners; no restore where no removal happened)
- [x] Scarcity recovery (edge-triggered area cache with transition/unload cleanup)
- [x] Revisit `NPC_HARVEST_RESERVE`
- [x] `setAllowDiagonal` / `setMaxIterations` no longer mutate the published grid in place (copy + publish, or deleted)
- [x] Owning docs updated
- [x] Tests updated in the same change

Acceptance checks:

- [x] Nodes return after `respawnTime`
- [x] Foragers retarget restored nodes
- [x] A deplete → respawn cycle leaves tile, collision, and grid state identical to before depletion
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `world_resource_manager_tests`, `harvest_controller_tests`, `behavior_functionality_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Implemented and reviewed; no High or Medium findings. The Low doc drift is folded in this docs pass. Respawn is `HarvestRespawn`, scheduled by `WorldResourceManager::update`. `NPC_HARVEST_RESERVE` stays 1. The pathfinder setters that wrote the published grid are deleted.

## Slice 7: Autonomous decision layer

Goal: In `AIManager::processBatch`, a staggered selector can `switchBehavior` from scored motives (health, emotion, memory, stance, environment snapshot, need, `PersonalityTraits`) and restore the NPC’s home role when override scores drop. No A↔B flicker on consecutive frames.

Current foundation:

- `Behaviors::selectBehaviorIfNeeded` in the fused loop after `tickNeed` / context build, before typed `execute*`: `tickSelectorCooldown` every entity; stagger `edmIndex % 8 == frameCounter % 8`. Hysteresis 0.15, cooldown 2.0 s on `NPCMemoryData::selectorCooldown`. Motives: Flee / Attack / Forage / Home; Follow is never a selector enter target. In-behavior switches remain; latest command-bus sequence wins.
- Both `assignBehavior` overloads write `CharacterData::homeRole` and snapshot the assigned config into `AIManager::EntityStorage::homeConfigs` (`getHomeConfig` / `homeWasDefaultConfig`). `Behaviors::restoreHomeRole` is the single Forage-exit owner (scarcity, max failures, inventory-full abandon, successful harvest commit, selector return); `NpcNeedData.returnBehavior` is diagnostics/fallback when `homeRole == None` only.
- Personality scales selector weights (bravery ↓ flee, aggression ↑ attack, loyalty ↑ home). No crowd term on selector scores (Crowd still Chase/Flee only).
- Retaliation: `shouldKeepCombatTarget` and Attack/Chase `lastAttacker` re-acquire are bound by `RETALIATION_KEEP_SECONDS` (= `COMBAT_TIMEOUT_SECONDS` = 5.0 s). Controllers never clear EDM `lastAttacker`.
- Civilian NPCs: `tryEngageHostileInRange` skips the player branch; selector chooses Flee vs Attack under `ctx.hostileTowardPlayer`. Monsters/Animals keep player engage. Merchant return-to-post: `initIdle` / `initWander` anchor/bias toward `need.home` when leashed. AoE: player skipped under `avoidFriendlyFire` when `!hostileTowardPlayer`; default `aoeRadius` stays 0.
- Combat hold (`liveCombatHold`): do not home-restore active Attack or temporary Chase (away-from-scored) while `attackRaw >= 1` or under recent attack within the retaliation window.
- Docs: `docs/ai/BehaviorExecutionPipeline.md`, `docs/ai/BehaviorModes.md`, `docs/ai/AIManager.md`, `docs/managers/EntityDataManager.md`. Tests: `behavior_functionality_tests`, `ai_manager_edm_integration_tests`.
- Out of scope (deferred): GOAP/HTN/BT; removing in-behavior switches; Follow as a selector target; enabling AoE by default; selector Crowd courage term.

Architecture notes (landed decisions):

- Mid-Forage with pressure ≥ threshold, `retryCooldown == 0`, but no candidate: selector still scores `forageRaw = pressure` so home-restore does not race Forage scarcity backoff.
- `syncNeedForRole` stays assign-only; need entries persist across override round-trips (transition commit does not re-sync).

Checklist:

- [x] Home role set on every `assignBehavior` path that populate uses; debug/test assigns included
- [x] Selector in fused loop with stagger 8, hysteresis 0.15, cooldown 2 s
- [x] Preemption flee/attack/forage (forage via Slice 6 need + snapshot candidate filter); restore home role post-commit with its assigned config
- [x] Single owner for the Forage exit (selector vs `returnBehavior`), documented
- [x] PersonalityTraits scale weights
- [x] Retaliation time bound (update `TestAttackKeepsRetaliatingAgainstLastAttackerAfterDeescalation`)
- [x] Civilian flee-vs-attack under Hostile player standing (merchants included)
- [x] Merchant return-to-post after Forage (walk back to `NpcNeedData.home`)
- [x] AoE `avoidFriendlyFire` skips the player when `!ctx.hostileTowardPlayer`, or document that AoE stays disabled
- [x] Owning docs updated
- [x] Tests updated in the same change (no flicker, preemption, return-to-role, personality difference)

Acceptance checks:

- [x] NPCs leave home role under threat/need and return when the override ends
- [x] No A↔B flicker on consecutive frames under stable inputs
- [x] Personality differences are observable in identical setups
- [x] An NPC the player hit stops retaliating after the bound once standing is no longer Hostile
- [x] Civilians under Hostile player standing flee or fight by selector policy, not unconditionally Attack
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Residual notes (ship / Branch-PR watch — not open design):

- Mid-band civilians with Hostile standing but no fear/damage can ignore the player (intentional scoring; Low from review).
- `TestSelectorHoldsTemporaryChaseUnderHostileEngage` relies on Chase catch/min-range dead zone — brittle if those knobs move.
- High loyalty used to home-restore a live Forage episode before its own exit (`ForageRejectedCommitsAreBounded`, `ForageScarcityReturnsToRole`). The selector now holds that episode while its motive is above 0.

Status: Complete. Staggered selector restores home role when the override ends (`f848bea4`). A live Forage episode holds while its motive is above 0 (`300ca75d`).

## Slice 8: Production minimap

Goal: GamePlayState shows a gameplay minimap: local area, discovery grid, player marker, settlement dots from Slice 2. Discovery is world data and is saved/loaded with the existing save slot. Pause uses existing `HudController::setVisible()` or the sibling controller’s equivalent.

Current foundation:

- `HudController` owns the minimap. `initializeMinimap()` (`src/controllers/ui/HudController.cpp:625`) is idempotent and separate from the action HUD. `GamePlayState::enter` calls it once, immediately after `initializeHotbarUI()` (`src/gameStates/GamePlayState.cpp:206`). Pause and resume call `setVisible` (`src/gameStates/GamePlayState.cpp:667`, `:710`) and do not list minimap ids. `setVisible(false)` hides the panel and children follow. `setVisible(true)` shows the panel, then `applyMinimap()` hides cells outside the grid and dots whose center chunk is outside the window or unexplored. In-window unexplored cells stay visible. Creating the minimap while the HUD is already hidden still builds the widgets and hides the panel.
- The view is a fixed 9×9 chunk window. Panel `hud_minimap_panel` is 144×144, `TOP_RIGHT`, 12 px from the right, top at `STATUS_BAR_HEIGHT + 12` (52). Cells are 16×16 and do not move with the player. The marker is 4×4 and steps 2 px per tile from the cell's top-left. Dots are 6×6 with a 5 px inset. Border width is 0 on cells, dots, and the marker. The panel border is 1 and is covered by the cells. Z-order after `linkToParent` is cells 1, dots 2, player 3. Reader contract: `docs/ui/Minimap.md`. `docs/ui/Minimap_Implementation.md` stays historical. `MinimapWidget` was not implemented.
- `update` runs `applyActionHUDWidgets()` then `applyMinimap()` (`src/controllers/ui/HudController.cpp:256`). `applyMinimap` returns unless the minimap exists and the HUD is visible. The tile is `floor(pixel / TILE_SIZE)`. On a tile change, when `WorldManager` is initialized, it calls `markPlayerDiscovery`. With no world, every cell stays unexplored and the marker still moves. The window origin is `playerChunk - 4`, clamped on an axis only when that axis is larger than 9 chunks.
- Discovery is a packed bit grid on `WorldData` (`src/world/WorldDiscovery.cpp`). Chunk edge is 8 tiles. A 200×200 world is 25×25 chunks, 625 bits, 79 bytes, least-significant bit first. `allocateDiscovery` runs in `generateNoiseMaps` immediately after `grid.resize` (`src/world/WorldGenerator.cpp:302`). `markExploredNeighborhood` marks the player's chunk and the eight in-grid neighbors and does not allocate. `unloadWorldLocked` calls `clearDiscovery()` before `m_currentWorld.reset()` (`src/managers/WorldManager.cpp:272`). `WorldManager` only locks and forwards (`markPlayerDiscovery` exclusive, `copyDiscovery` shared, `restoreDiscovery` exclusive).
- The HUD copies discovery when `getWorldVersion()` changes, the centered chunk changes, or the mark flipped a bit. `getWorldVersion()` increments in `fireTileChangedEvent` and `fireWorldLoadedEvent` (`src/managers/WorldManager.cpp:501`, `:530`). `copyDiscovery` reserves the HUD vector when its capacity is short, then assigns (`src/managers/WorldManager.cpp:657`). `getSettlements()` runs only when the world id string changes. A dot is shown when its center chunk is inside the window and explored. More than 16 keeps the 16 smallest squared chunk-distances, lower `SettlementRecord::id` first on a tie. Color is `AIManager::getPlayerRelation` when that manager is initialized; otherwise Neutral. `setStyle` runs only when the cell bit or the dot color key changes.
- `SaveGameManager` still writes `FORGESAVE`. `writeHeader` sets version 2 (`src/managers/SaveGameManager.cpp:627`). After the player fields the tail is `worldId`, `uint16_t chunksX`, `uint16_t chunksY`, `uint32_t byteCount`, then that many bytes. A blob larger than 65536 bytes fails the save (`src/managers/SaveGameManager.cpp:60`). `byteCount` above 65536 fails the load (`:296`). Only versions 1 and 2 load (`:226`). Version 1 stops after the level id, loads the player, and returns an empty blob. Version 2 requires a complete tail. The two-argument save writes an empty blob (`:55`, `:179`). The two-argument load reads a version-2 tail and discards it. The three-argument overloads pass `DiscoverySaveBlob`. `SaveGameManager` does not call `WorldManager`. An empty `worldId` leaves bits. A mismatched id or size clears them (`src/world/WorldDiscovery.cpp:86`). `extractSaveInfo` stops after the level id. Reader contract: `docs/managers/SaveGameManager.md`.
- Public HUD ids are `std::string_view`. `hasActiveTarget()` is private. `getTargetHealth` and `getTargetLabel` are gone. `UIManager::isComponentVisible` reports that component's `m_visible` only (`src/managers/UIManager.cpp:605`).
- Tests: `hud_controller_tests` (`TestMinimapWidgetsAndPauseVisibility`, `TestMinimapMarkerTracksPlayerTile`, `TestMinimapExploredCellDiffersAndSettlementDotColors`), `world_manager_tests` (`TestDiscoveryGridPacks200By200`, `TestMarkExploredNeighborhoodAndClear`, `TestWorldManagerMarkAndUnloadClearsDiscovery`), `save_manager_tests` (`TestSaveLoadRestoresDiscoveryForMatchingWorld`, `TestVersion1SaveLoadsPlayerWithoutDiscovery`).

Architecture notes:

- `HudController` owns the widgets. `GamePlayState` only calls `initializeMinimap()`. `WorldManager` only locks and forwards. The 3×3 mark stays on `WorldData`. `SaveGameManager` does not call `WorldManager`.
- Out of scope: `MinimapWidget`, per-tile discovery, biome blits, NPC dots, click-to-ping, zoom, a pause-menu save button, autosave on exit, Slice 12.

Checklist:

- [x] `cpp-design-specialist` picks HudController vs sibling controller
- [x] Discovery bit grid on `WorldData`; update from player tile; clear on unload
- [x] Save/load discovery with `SaveGameManager` keyed by `worldId`
- [x] Minimap widgets + player marker + settlement dots; pause/resume via one `setVisible`
- [x] HUD ids `const char*` → `std::string_view`; target-getter trim backed by a `UIManager` visibility query (Slice 6R follow-up)
- [x] Owning docs updated
- [x] Tests updated in the same change (discovery mark, visibility, save/load restore)

Acceptance checks:

- [x] GamePlayState minimap tracks player motion
- [x] Explored vs unexplored differs; reload of the same save restores discovery
- [x] Action HUD pause still hides the minimap
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test for the HUD/minimap controller and save coverage
- [x] Slice reviewed (`game-systems-architect`) before commit
- [x] Interactive visual confirmation in `VoidLight_Template`

Residual notes (ship — not open design):

- The panel border is covered by the cells. `initializeMinimap` builds a 144×144 panel (`src/controllers/ui/HudController.cpp:634`) with border width 1 (`:635`), then fills it with 81 cells of 16×16 at z-order 1. The panel stays at `ZORDER_PANEL` 0. `addBorder` draws that 1 px border inside the panel bounds (`src/managers/UIManager.cpp:2709`). The cells occupy the same rectangle and draw later, so the gray border is stored and covered. Leave that for the open visual check.
- The player marker extends 2 px past the cell on local tile 7. A 4×4 marker steps 2 px per tile from the cell's top-left (`src/controllers/ui/HudController.cpp:939`). Tile 7 starts at 14 px and the marker ends at 18 px. The same step is on both axes.
- No production caller of the three-argument `save` / `saveToSlot` (`include/managers/SaveGameManager.hpp:79`, `:86`). The two-argument entry points write an empty blob (`src/managers/SaveGameManager.cpp:55`, `:179`). The round trip is `TestSaveLoadRestoresDiscoveryForMatchingWorld`.
- Chunk size 8 is a private `kDiscoveryChunkTiles` in `src/world/WorldDiscovery.cpp:15` and `src/controllers/ui/HudController.cpp:63`.

Status: Complete. Interactive visual confirmation in `VoidLight_Template` recorded. Implemented and reviewed (no High or Medium findings). Docs aligned to landed code. Review: `.cursor/reports/slice8-minimap-review.md`.

## Slice 9: Background-tier simulation

Goal: `BackgroundSimulationManager` at 10 Hz advances patrol waypoint progress and need growth for Background-tier NPCs so returning to an area is not velocity-only freeze. No collision, pathfinding floods, or full `execute*` on that tier.

Current foundation:

- `BackgroundSimulationManager::simulateNPC` (`src/managers/BackgroundSimulationManager.cpp:427`) runs on the 10 Hz accumulator (`m_updateInterval`, default 0.1 s). Hibernated NPCs stay off the batch. Returning to Active writes `EntityHotData::tier` and rebuilds the tier index lists (`EntityDataManager::updateSimulationTiers`, `src/managers/EntityDataManager.cpp:4290`); behavior is not re-inited.
- **Forage** when `BehaviorConfigRef::type == Forage` (`src/managers/BackgroundSimulationManager.cpp:436`): `ForageStateData` is not written, velocity is cleared, and position is not integrated. Need still grows. Retier to Active does not call `restoreHomeRole`, `switchBehavior`, or `initForage`. The next Active `executeForage` revalidates `Moving` and `Harvesting` (`src/ai/behaviors/ForageBehavior.cpp:397`, `:448`).
- **Patrol** only when the current type is Patrol (`src/managers/BackgroundSimulationManager.cpp:439`). Home role is not read. Dwell is `applyCautionScale(waypointCooldown, cautionScale)` (default 0.75 s). One accumulator step advances the index at most once and leaves the NPC on the waypoint for that step. Travel is direct at `moveSpeed * moveSpeedScale`, where `moveSpeed` is `behaviorData.moveSpeed`, or `CharacterData::moveSpeed` when behavior move speed is 0. No 0.98 decay and no path. `patrolThrottleTimer`, `patrolTargets`, `assignedPosition`, and `PathData` are left alone.
- **Everyone else** (`src/managers/BackgroundSimulationManager.cpp:466`): while speed squared is above 0.1, `position += velocity * dt` and then `velocity *= 0.98`; otherwise velocity is cleared and position is not integrated. Then the same clamp.
- **Need:** `Behaviors::tickNeed` when `npcNeedSidecar().get(index)` is non-null (`src/managers/BackgroundSimulationManager.cpp:484`). No entry means no call. It does not switch behavior. Active need ticks stay in the AI fused loop (`src/managers/AIManager.cpp:2400`).
- Patrol travel and the decay path clamp to the pathfinder grid extents when `PathfinderManager` is initialized and width and height are positive, otherwise 32000×32000 (`publishBackgroundFrameCaches`, `src/managers/BackgroundSimulationManager.cpp:179`). A clamped axis zeroes that velocity component. The Forage freeze is not clamped. Scales come from `AIManager::getEnvironmentSnapshot()` when that manager is initialized, otherwise 1. Those four values are published on the main thread at the start of `processBackgroundEntities` (`src/managers/BackgroundSimulationManager.cpp:203`).
- `init`, `clean`, and `prepareForStateTransition` reset the four published floats to 1, 1, 32000, 32000. Transition still waits, clears the index buffer, and zeroes the accumulator (`src/managers/BackgroundSimulationManager.cpp:121`).
- Reader contract: `docs/managers/BackgroundSimulationManager.md`. Need sentence: `docs/ai/BehaviorModes.md`.

Architecture notes:

- No new public function. This tier does not call `Behaviors::execute*`, CollisionManager, a path request, harvest enqueue, or WorldManager.
- Files: `include/managers/BackgroundSimulationManager.hpp`, `src/managers/BackgroundSimulationManager.cpp`, `docs/managers/BackgroundSimulationManager.md`, `docs/ai/BehaviorModes.md`, `tests/managers/BackgroundSimulationManagerTests.cpp`. No background-tick hook on WorldManager.
- Out of scope: Hibernated-tier AI, a second simulation manager, stance pulses, spatial-hash rebuilds, Slice 10 inventory consumption, and the `generateRandomWaypoint` pixel multiply.

Checklist:

- [x] Background tick: patrol progress (`PatrolStateData`) + need growth via `Behaviors::tickNeed`
- [x] Background handling of NPCs in Forage (frozen or reset; no Background-tier depletion)
- [x] No collision/pathfinding/full executors on Background
- [x] Unload / `prepareForStateTransition()` still clears
- [x] Owning docs updated
- [x] Tests updated in the same change (off-screen patrol index/need advance vs velocity-only; Forage on retier; unload)

Acceptance checks:

- [x] An NPC that leaves Active, spends time in Background, and returns has advanced patrol index and/or need versus velocity-only
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `background_simulation_manager_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Residual notes (ship — not open design):

- Same-frame double need tick when a tier rebuild moves an NPC Active → Background and the 10 Hz step lands in that same `BackgroundSimulationManager::update`. AI already ticked need (`src/managers/AIManager.cpp:2400`) because `GameEngine::update` runs AI before this manager (`src/core/GameEngine.cpp:1150`, `:1190`). `simulateNPC` can tick again (`src/managers/BackgroundSimulationManager.cpp:484`). Existing update order.
- Pathfinder-extents and environment-scale branches in `publishBackgroundFrameCaches` (`src/managers/BackgroundSimulationManager.cpp:182`, `:190`) are untested. `background_simulation_manager_tests` does not initialize AIManager or PathfinderManager. The clamp test covers the 32000 fallback.
- `include/entities/EntityHandle.hpp:63` still says Background is "position only, no collision".
- `generateRandomWaypoint` (`src/ai/behaviors/PatrolBehavior.cpp:27`) multiplies `Behaviors::getCachedWorldBounds`, which `WorldManager::getWorldBounds` already returns in pixels (`src/managers/WorldManager.cpp:604`), by `TILE_SIZE`. Separate PatrolBehavior change.

Status: Complete — implemented and reviewed (no High or Medium findings; the Low tier-diagram drift is folded into `docs/managers/BackgroundSimulationManager.md`). Docs aligned to landed code. Committed as `415089ef`.

## Slice 10: NPC inventory consumption

Goal: Foraging NPCs consume or shed harvested items so a full inventory does not park the survival loop. Before this slice, a forager whose inventory could not hold the yield abandoned the episode without depleting the node (Slice 6R WP4) and backed off to the 240 s cap.

Current foundation:

- `Behaviors::consumeForHarvest` (`src/ai/behaviors/ForageBehavior.cpp:287`) is the shed policy. `AIManager::commitQueuedHarvests` (`src/managers/AIManager.cpp:1795`) is the only caller and the `"consumed"` emitter. It runs on the main thread after the AI batches (`src/managers/AIManager.cpp:700`). No new EDM API. `NpcNeedData` stays 24 bytes (`include/managers/EntityDataTypes.hpp:129`).
- After the stale-handle and `FORAGE_STALL_REACH` checks, `required = max(yieldMin, yieldMax)`. A non-positive `required` skips the commit (`src/managers/AIManager.cpp:1846`). When `canAddToInventory` accepts `required`, the commit is unchanged. On a miss, the shed runs.
- Sheddable slots are `ResourceCategory::Material`. Unknown and invalid handles are Item (`src/managers/ResourceTemplateManager.cpp:933`, `:940`) and stay. A Material yield drops by `min(held, required)` first (`src/ai/behaviors/ForageBehavior.cpp:321`). Other Material slots then go whole: smallest quantity, lowest index on a tie (`:332`). `removeFromInventory` drains the earliest slot of a handle, so the chosen stack is swapped into that slot first (`:365`). Currency, equipment, consumables, ammunition, and quest items stay. Merchants use the same shed; gold is Currency and is not spent or credited.
- When the yield fits and at least one unit was removed, the shed clears `pressure`, `failCount`, and `retryCooldown` if a need entry exists (`:378`). `AIManager` then dispatches each returned change as `ResourceChangeEvent` reason `"consumed"` (`src/managers/AIManager.cpp:1855`) and calls `HarvestCommit::commit` (`:1866`). Success adds the yield, dispatches `"harvested"`, clears need again, and `restoreHomeRole`.
- A full rollback restores every removal, leaves need untouched, emits nothing, and `abandonForageInventoryFull` applies the 240 s cap without depleting (`:1858`). A failed `addToInventory` is logged (`src/ai/behaviors/ForageBehavior.cpp:399`); `"consumed"` is one change per handle for units that stayed removed, and the harvest runs only when the yield then fits. When it still does not, abandon runs and the node stays.
- `m_consumptionChanges` is `reserve(8)` in `init` (`src/managers/AIManager.cpp:186`) and `clear()`ed per command (`:1815`), in `clean()` (`:317`), and in `prepareForStateTransition()` (`:375`). Capacity is kept. Workers do not shed. `BackgroundSimulationManager::simulateNPC` (`src/managers/BackgroundSimulationManager.cpp:427`) does not call the shed. The Slice 7 forage score is need pressure plus a candidate (`src/ai/BehaviorExecutors.cpp:382`); it does not read inventory. `HarvestController` still commits with no shed (`src/controllers/world/HarvestController.cpp:199`).
- A pack full of harvested material returns to forage on the ~126 s pressure ramp (`FORAGE_ENTER_THRESHOLD` 0.7 / `NEED_PRESSURE_PER_SECOND` 1/180). A pack that cannot shed Material still abandons at the 240 s cap.
- Reader contracts: `docs/ai/BehaviorModes.md` (full inventory), `docs/ai/AIManager.md` (`commitQueuedHarvests`), `docs/ai/BehaviorExecutionPipeline.md` (harvest command), `docs/managers/EntityDataManager.md` (storage APIs).

Architecture notes:

- The trigger is a capacity miss on an Active harvest commit, not a need-crossing tick and not a selector term. Background NPCs do not consume; the next Active capacity miss does. That path does not run a forage executor and does not deplete from the background tier.
- Policy stays in `Behaviors::consumeForHarvest`. `AIManager` emits the events. EDM stays storage (`canAddToInventory`, `removeFromInventory`, `addToInventory`, `getInventorySlot`, `getInventoryQuantity`, `swapInventorySlots`).
- Merchants shed Material the same way. No sell or stock floor.
- Out of scope: crafting, shop simulation, player economy HUD.

Checklist:

- [x] Design: consumption trigger, owner, interaction with the Slice 7 forage score, and whether a Background NPC (Slice 9) consumes on the main thread or only after returning to Active
- [x] Main-thread consumption that frees inventory and lowers need; `ResourceChangeEvent` emitted
- [x] Full-inventory foragers resume foraging after consumption instead of retrying every 240 s
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/ai/AIManager.md`, `docs/ai/BehaviorExecutionPipeline.md`, `docs/managers/EntityDataManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A forager with a full inventory consumes, frees space, and completes a later forage
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Residual notes (ship — not open design):

- `.cursor/rules/managers.mdc:39` still says a forager who cannot hold the yield abandons without depleting the node. That is now only the failed-shed path (`src/managers/AIManager.cpp:1858`). Rule edits stay with the owner. This docs pass did not edit the rule.
- Two full packs can both shed the same node in one frame. The shed runs before `HarvestCommit::commit` (`src/managers/AIManager.cpp:1850`, `:1866`). The sort (`:1805`) gives the yield to the lower harvester index; the later command sees the node depleted (`:1868`) and does not restore its shed.
- A rollback that fails `addToInventory` is untested (`src/ai/behaviors/ForageBehavior.cpp:399`).
- `tests/BehaviorFunctionalityTest.cpp:1178` says the third node is outside the forager's search radius. The seed is `start + (-300, 400)` (`:1181`) from `(600, 600)`, 500 px away. The search radius is `SCARCITY_RADIUS` 512 px (`include/world/HarvestCommit.hpp:36`), so the node is inside that radius. The first trip still prefers `target` at 96 px.

Status: Complete — implemented and reviewed (no High or Medium findings). Docs aligned to landed code. Committed as `c012d85b`. Landing gate: `ninja -C build`; `behavior_functionality_tests` (132 cases, 6124 assertions); `ai_manager_edm_integration_tests` (53 cases, 1799 assertions). Review: `.cursor/reports/slice10-inventory-consumption-review.md`.

## Slice 11: Monster and animal faction ids

Goal: Monsters and animals have faction ids distinct from humanoid classes, so player standing and NPC-faction stance for one group never move with another. Must land before any production caller of `EDM::createMonster` or `EDM::createAnimal`.

Current foundation:

- `kMonsterFactionId` is 14 and `kAnimalFactionId` is 15 (`include/managers/EntityDataTypes.hpp:244`). `AIManager::MAX_FACTIONS` is 16 (`include/ai/FactionStance.hpp:25`). `resetFactionStances` static-asserts both ids are in range and distinct (`src/managers/AIManager.cpp:1348`).
- `monster_types.json` `defaultFaction` is 14 (Goblin, Skeleton, Slime, Dragon). `animal_roles.json` `defaultFaction` is 15 (Pup, Adult, Alpha). `MonsterTypeInfo::defaultFaction` and `AnimalRoleInfo::defaultFaction` initialize to those constants (`include/managers/EntityDataTypes.hpp:698`, `:775`). A missing key uses the same constant (`src/managers/EntityDataManager.cpp:4828`, `:5041`). A failed load uses it on the hardcoded rows: Goblin, Skeleton, Slime, and Dragon (`:4846`); Pup, Adult, and Alpha (`:5057`).
- `createMonster` / `createAnimal` store `factionOverride` when it is not `0xFF`, otherwise the registry default (`src/managers/EntityDataManager.cpp:891`, `:996`). Kind stays `EntityKind::NPC` (`:646`). Category is `Monster` or `Animal`. Create still calls `setNpcCollisionAsEnemy(index, false)` (`:894`, `:999`). There is still no production caller.
- `resetFactionStances()` fills Neutral, sets the Allied diagonal, then writes the monster row directly: Hostile toward 0–13, Neutral toward 15, Allied on the diagonal (`src/managers/AIManager.cpp:1354`). It does not call `setStance` and emits nothing. `refreshFactionHasHostile` runs for every row (`:1367`), so only `m_factionHasHostile[14]` is true and `scanHostileInRadius` from faction 14 does not early-out (`:1846`). Humanoid rows and the animal row have no Hostile cell. The NPC-vs-NPC combat handler is unchanged (`:230`).
- `recordPlayerIncident` returns after the `EntityKind::NPC` check and before the faction read when `CreatureCategory` is `Monster` or `Animal` (`src/managers/AIManager.cpp:1414`). The gate is category, not faction id, so a goblin overridden onto faction 1 does not move Warrior standing. `adjustPlayerStanding` (`:1449`) has no category gate and can still move factions 14 and 15. Incidents leave those standings at 0. Collision follows standing-derived `getPlayerRelation` (`:1520`), so wildlife stays off `Layer_Enemy` while that standing is 0.
- `WorldGenerator` writes settlement faction 0 (`src/world/WorldGenerator.cpp:901`). Populate forwards `settlement.faction` and passes wilderness Warriors faction 1 (`src/world/WorldPopulation.cpp:136`, `:195`). Generated populated NPCs are 0 or 1. `getStance(14, 0)` and `getStance(14, 1)` are Hostile. Humanoid rows stay Neutral toward monsters and animals.
- No behavior-executor faction branch. Reader contracts: `docs/ai/AIManager.md`, `docs/managers/EntityDataManager.md`, `docs/world/WorldPopulation.md`.

Architecture notes:

- EDM stores the id. `AIManager` owns the stance defaults and the incident gate. Cells are written inside `resetFactionStances`, not through `setStance`. No faction-id branch in behavior executors.
- Monster hostility is the actor row. Humanoid rows stay Neutral toward monsters and animals. The first non-player hit still runs the existing combat handler and sets both directions Hostile between the two factions involved.
- Out of scope: a new faction manager, save/load of standing, production `createMonster` / `createAnimal` callers, per-species factions, seeding monster standing so wildlife starts hostile to the player, Slice 8 minimap, Slice 12 weather.

Checklist:

- [x] Distinct faction ids for monsters and animals (data + any factory override)
- [x] Stance rows for the new factions via the stance table
- [x] Player-incident policy for monster/animal victims
- [x] Owning docs updated (`docs/ai/AIManager.md`, `docs/managers/EntityDataManager.md`, `docs/world/WorldPopulation.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Killing a monster or animal leaves player standing with Warriors (faction 1) and faction 2 unchanged
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `ai_manager_edm_integration_tests`, `world_population_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Residual notes (ship — not open design):

- The failed-load registries are untested. The constants are on the aggregates (`src/managers/EntityDataManager.cpp:4846`, `:4850`, `:4854`, `:4858`, `:5057`, `:5061`, `:5065`).
- `adjustPlayerStanding` can still move factions 14 and 15 (`src/managers/AIManager.cpp:1449`). It has no Monster/Animal gate.
- A settlement authored as faction 14 would share the monster row. Populate forwards `settlement.faction` (`src/world/WorldPopulation.cpp:136`). World generation writes 0 (`src/world/WorldGenerator.cpp:901`).
- The forage timing flakes were the selector home-restoring a live episode when loyalty outscored need. That hold is in `selectBehaviorIfNeeded`, not the faction row. Villager faction 0 still has no Hostile cell (`src/managers/AIManager.cpp:1355`).

Status: Complete — implemented and reviewed (Pass 1 Medium failed-load registries and Low standing comment folded; Pass 2 clean). Docs aligned to landed code. Committed as `cc74055b`. Landing gate: `ninja -C build`; `ai_manager_edm_integration_tests` (54 cases, 2646 assertions); `behavior_functionality_tests` (133 cases; assertion totals move with forage frame loops); `world_population_tests` (14 cases, 351 assertions). Review: `.cursor/reports/slice11-faction-ids-review.md`.

## Slice 12: Weather particle intensity

Goal: Weather intensity either scales particle emission or the unused intensity plumbing is deleted. Until then intensity is stored but has no visual effect, so Rainy and Stormy both render HeavyRain at the same rate.

Current foundation:

- `ParticleManager::weatherEffectFor()` maps `WeatherType` (and Custom names) to the weather variant; intensity never selects the variant (post-6R weather variant fix). `handleWeatherEvent()` passes the event's intensity to `triggerWeatherEffect()`.
- The emitter update emits at `emitterConfig.emissionRate` only. `EffectInstance::intensity`, `currentIntensity`, `targetIntensity`, `transitionSpeed`, and `ParticleEffectDefinition::intensityMultiplier` are written but never read.
- AI weather reads only `WeatherType` (`AIManager` stores `getWeatherType()`; intensity and visibility are not read), so `ParticleManager` is intensity's only consumer.

Architecture notes:

- Decide in design: scale emission by intensity (and whether `intensityMultiplier` and the transition fields drive it, including fade between weathers), or delete the write-only fields. Either way `ParticleManager` owns it; the variant stays keyed by `WeatherType`.
- Emission scaling stays allocation-free on the update path and keeps the WorkerBudget/threading contract of the particle update.
- Weather leftovers from the post-6R design (fold in; keep-or-delete rule): `ParticleEffectEvent::stringToEffectType` has no Windy / WindyDust / WindyStorm cases and falls back to Fire; `WeatherEvent::forceWeatherChange` (both overloads) are stubs; `TestWeatherEventCoordination` dispatches lowercase `"rainy"` (now Custom, so it only warns and stops weather) — use the canonical name.
- Out of scope: new weather types, JSON weather data, sound effects.

Checklist:

- [x] Weather leftovers resolved (`stringToEffectType` windy variants, `forceWeatherChange` stubs, canonical names in `TestWeatherEventCoordination`)
- [x] Design: emission scaling vs deleting the intensity plumbing (`EffectInstance` intensity/currentIntensity/targetIntensity/transitionSpeed, `ParticleEffectDefinition::intensityMultiplier`)
- [x] Implement the chosen option in `ParticleManager`
- [x] Owning docs updated (`docs/managers/ParticleManager.md`, `docs/controllers/WeatherController.md`)
- [x] Update path stays allocation-free; particle WorkerBudget/threading contract unchanged (`particle_manager_threading_tests`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Either a lower weather intensity emits fewer particles for the same variant, or the write-only intensity fields are gone and the docs say intensity does not affect particles
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `particle_manager_weather_tests`, `particle_manager_core_tests`, `particle_manager_threading_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Emission scales by intensity clamped to [0, 2]; Rainy (0.7) and Stormy (1.0) both stay HeavyRain. Gate: `ninja -C build`; `particle_manager_weather_tests` (14 cases, 97 assertions); `particle_manager_core_tests` (43 cases, 431 assertions); `particle_manager_threading_tests` (7 cases, 22 assertions); `TestWeatherEventCoordination` (5 assertions).

## Slice 13: Actor identity and distance rates

Goal: Any NPC, animal, or monster can be a specific individual, and the far band reads that fact. Individuals keep living on a slow clock. Anonymous wildlife can sit at 0 Hz only when far. The near band stays the full frame update. One coarse step covers the middle band at 10 Hz and the far band at about 1 Hz for individuals. The Active executors, collision, and path requests stay on the near band.

Current foundation:

- A creature has `CreatureCategory` plus `typeId` / `subtypeId` (race and class, monster type and variant, or species and role). That names the kind. Nothing names the individual. Slot index is reused and is not an identity.
- `CharacterData::stateFlags` has `FLAG_MERCHANT`. There is no shared record for a proper name, a stable id, or "this one stays simulated."
- Inside `activeRadius` (about 1650 px at 1080p), `AIManager` and collision run every frame. `BackgroundSimulationManager` retier every 120 frames.
- From `activeRadius` to `backgroundRadius` (about 2200 px), the manager runs at 10 Hz: patrol walks in a straight line, forage stays frozen, other behaviors coast on velocity, and `Behaviors::tickNeed` grows pressure. No `execute*`, no collision, no path request.
- Past `backgroundRadius`, the tier is Hibernated and the entity is stored with no updates. That band is most of a 200×200 world.
- The selector and `updateEmotionalDecay` run only in the Active fused loop. The player and projectiles are always Active. Slice 15 is the first production wildlife spawn.

Architecture notes:

- EDM stores an `ActorIdentity` sparse sidecar. Present means this creature is an individual. Absent means anonymous. The record holds a `uint32_t` id assigned at creation (not the slot index), a fixed-capacity name, and a `uint8_t` significance. Significance `1` is tracked. Higher values stay reserved and unset. The name and the record stay off `EntityHotData` and off the coarse-step inner loop.
- The far band reads significance. It does not branch on `CreatureCategory`. Tracked individuals, of any category, take the far coarse step. Everyone else past `backgroundRadius` stays at 0 Hz.
- Spawn policy is the only place that looks at category. `spawnNpc` / world populate write a tracked identity for each NPC. Slice 15 also writes one for each monster and each predator. `createMonster` and `createAnimal` store an identity only when the caller passes one. The factories do not decide who is important. An empty name is allowed.
- Later save, dialogue, and minimap marks read this same record. They do not add a second id or a second "is this someone" flag. This slice does not save the record and does not implement those readers.
- Owner of the rates stays `BackgroundSimulationManager`. One coarse step, two rates. Do not add a second simulation manager, and do not call the Active `execute*` path with a larger `dt`.
- The coarse step calls the existing behavior functions for need, emotional decay, and the selector, then moves in a straight line toward the current goal (patrol point, home, or the last forage target). A finished forage commits on the main thread through `HarvestCommit`. Creature-versus-creature harm is Slice 18, not this step. No collision, no path request, no projectiles, no render. The motive order is in "Slices 13–25 share these rules."
- Middle band: 10 Hz, every creature in that ring, including anonymous wildlife.
- Far band: about 1 Hz, staggered, tracked individuals only. Each frame visits a slice of that index list and advances it by the full interval. The pass does not allocate and does not walk every entity.
- The player never leaves Active. Crossing back into the near band does not re-init behavior. It resumes from the position, need, and behavior the coarse step wrote.
- Unload and `prepareForStateTransition()` drop the sidecar with the entity.
- Out of scope: Slice 14 contagion, inventory consumption, saving individuals, dialogue, a minimap mark, a spatial-hash rebuild, pathfinding, collision on the coarse step.

Checklist:

- [x] Design: `ActorIdentity` layout, id assignment, name capacity, and the spawn calls that write it
- [x] Sidecar created for populated NPCs; wildlife stays anonymous unless the caller passes an identity
- [x] Far-band membership tests significance, not category
- [x] Design: far cadence, stagger, and the straight-line goal for each behavior the coarse step can be in
- [x] One coarse step at 10 Hz in the middle band and about 1 Hz, staggered, for far tracked individuals
- [x] Far anonymous creatures stay at 0 Hz
- [x] Coarse step uses `tickNeed`, existing emotional decay, and the selector; movement is straight-line
- [x] Finished forage commits on the main thread through `HarvestCommit`; no creature-versus-creature damage on this step
- [x] No `execute*`, collision, or path request on the coarse step
- [x] Unload / `prepareForStateTransition()` drops identities
- [x] Owning docs updated (`docs/managers/EntityDataManager.md`, `docs/managers/BackgroundSimulationManager.md`, `docs/world/WorldPopulation.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A far villager and a far wolf that was given an identity both advance over a second of far-band time
- [x] A far wolf with no identity does not advance
- [x] Removing the identity from an NPC puts that NPC on the 0 Hz far band
- [x] The identity id survives a behavior change and is not the slot index
- [x] A finished off-screen forage commits once on the main thread and does not request a path
- [x] Entering the near band resumes the current behavior without `init`
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `background_simulation_manager_tests`, `behavior_functionality_tests`, `entity_data_manager_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. EDM stores `ActorIdentity`; `spawnNpc` writes tracked identity; the coarse step runs at 10 Hz in the middle band and about 1 Hz for far tracked individuals. Gate: `ninja -C build`; `entity_data_manager_tests` (99 cases, 2081 assertions); `background_simulation_manager_tests` (46 cases, 374 assertions); `behavior_functionality_tests` (135 cases, 6234 assertions); `world_population_tests` (15 cases, 440 assertions).

## Slice 14: Emotion policy

Goal: Personality scales emotion deltas, and nearby witnessed fear can raise an NPC's own fear, using the emotion fields the selector already reads. EDM stays storage. No new emotion store and no per-frame allocation.

Current foundation:

- `NPCMemoryData` holds emotion values. `EntityDataManager::updateEmotionalDecay` runs in the AI fused loop. `recordCombatEvent()` writes combat totals, last-attacker bookkeeping, and memory entries only.
- Personality scales Slice 7 selector weights (bravery, aggression, loyalty). It does not scale emotion deltas. Social writes in `AIManager::applySocialInteraction` use fixed deltas.
- The selector scores fear. Contagion and personality-scaled deltas are not implemented (`docs/ai/NPCMemory.md`).
- Radius scans already exist (`scanHostileInRadius`, allied scans). Crowd queries stay inside Chase/Flee.

Architecture notes:

- Behavior / AI policy owns the scale and the contagion. `recordCombatEvent()` stays personality-agnostic. Controllers do not write emotion fields.
- Contagion reads an existing radius scan and writes the witnessing NPC's own emotion fields. It does not add a spatial index, a message type, or a second memory buffer.
- The write is allocation-free and runs where emotional decay already runs, including the Slice 13 coarse step at that step's `dt`. A 0 Hz creature in radius can receive the fear write and is not woken. Design names the cadence so it is not a full pair scan every entity every frame.
- Out of scope: new emotion channels, GOAP/HTN/BT, Follow as a selector target, a Crowd term on selector scores, controllers displaying emotion.

Checklist:

- [x] Design: which deltas personality scales, contagion source, radius, and cadence
- [x] Personality scales the chosen deltas outside `recordCombatEvent()`
- [x] Contagion writes existing emotion fields from an existing radius scan
- [x] Hot path stays allocation-free
- [x] Owning docs updated (`docs/ai/NPCMemory.md`, `docs/ai/BehaviorExecutionPipeline.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Two NPCs with different bravery end with different fear after the same stimulus
- [x] An NPC inside the contagion radius gains fear when a neighbor is afraid; one outside does not
- [x] `recordCombatEvent()` remains personality-agnostic
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `npc_memory_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Personality scales social and contagion deltas; allied fear contagion reads a pre-batch snapshot; anonymous Hibernated receivers are written without waking. Gate: `ninja -C build`; `behavior_functionality_tests` (140 cases, 6973 assertions); `npc_memory_tests` (37 cases, 269 assertions); `background_simulation_manager_tests` (49 cases, 416 assertions).

## Slice 26: Background cognition load

Goal: The background bench times the coarse step the game actually runs, at several entity counts, across the middle band and the far band. A count that stays at 0 Hz is visible in the result. The existing scaling runner stays the entry point.

Current foundation:

- `tests/managers/BackgroundSimulationManagerBenchmark.cpp` scales 100 to 10,000 Guards created with `createNPCWithRaceClass`. The fixture sets the background radius to 100000, so every Guard lands in the middle band. Nothing is Hibernated.
- Slice 13 made that middle band a coarse step: emotional decay, the selector, need when an entry exists, and a straight-line move. Far tracked individuals take the same step at about 1 Hz. Anonymous far creatures stay at 0 Hz.
- Slice 14 adds allied fear contagion on that same coarse step, including a main-thread write onto a Hibernated neighbor.
- The scaling case calls `update` with `dt = 0.1`, so every call fires the 10 Hz accumulator. That times one coarse step, not a normal frame.
- `BackgroundEntityScaling` checks only that some entities were processed. The threading and adaptive cases read `WorkerBudget` `SystemType::AI`. `BackgroundSimulationManager` reports `SystemType::BackgroundSim`.
- `AIScalingBenchmark` keeps every entity Active and times the full `execute*` path. It does not measure the coarse step.
- Guards have no need entry. The current mix never runs forage cognition.

Architecture notes:

- Rework `BackgroundSimulationManagerBenchmark`. Do not add a second bench executable. Keep `run_background_simulation_manager_benchmark.sh` and the `background_simulation_benchmark_*` result names.
- One fixture places three populations at each count: middle-band creatures, far tracked individuals, and far anonymous creatures. Counts stay in the existing 100 to 10,000 range, plus one mixed case whose total matches a production-scale world.
- The timed call uses the production frame `dt`, and a separate case times one forced coarse step. Report both. Do not treat a 0.1 s step as a frame.
- The mix includes a role that has a need entry and a role that does not, so the coarse selector and `tickNeed` are both in the load. Do not call `execute*`.
- Assert the processed count: middle-band creatures step, far tracked individuals step on the far cadence, and anonymous far creatures do not move.
- Threading and adaptive cases read `SystemType::BackgroundSim`.
- Out of scope: changing the coarse-step contract, a new manager, Slice 15 spawn counts, and the Branch/PR gate.

Checklist:

- [x] Design: populations, counts, frame `dt` versus forced step, and the processed-count asserts
- [x] Rework the existing bench fixture and cases; keep the runner and result file names
- [x] Middle band, far tracked, and far anonymous are each timed
- [x] Threading and adaptive cases read `SystemType::BackgroundSim`
- [x] Owning docs updated (`docs/managers/BackgroundSimulationManager.md`, and the benchmark notes the runner prints)
- [x] The bench executable builds and runs

Acceptance checks:

- [x] A middle-band run at two counts reports time and a processed count equal to the middle-band population
- [x] A far run reports tracked individuals advancing and anonymous far creatures unchanged
- [x] The threading case reads the BackgroundSim budget
- [x] `ninja -C build` passes
- [x] `background_simulation_manager_benchmark` completes
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. The background bench times mixed middle, far tracked, and far anonymous populations, with a forced coarse step and a production frame reported separately. The later Slice 13/14 coarse-step fix meets the Debug hot-path bar at the mixed scale counts. Gate: `ninja -C build`; `background_simulation_manager_benchmark` (7 cases).

## Slice 15: Wildlife population

Goal: World load places a capped number of monsters and animals through the existing populate path, on the Slice 11 faction ids. Settlements still spawn. Unload removes the wildlife with the rest of that `worldId`. No new manager and no per-species faction rows.

Current foundation:

- `createMonster` / `createAnimal` have no production caller. They store faction 14 / 15 unless overridden, auto-register JSON `suggestedBehavior`, and keep `EntityKind::NPC` with category `Monster` or `Animal`.
- `resetFactionStances()` makes faction 14 Hostile toward humanoid factions 0–13 and Neutral toward animals. Humanoid rows stay Neutral toward 14 and 15. `recordPlayerIncident` ignores Monster and Animal victims, so a kill does not move Warrior standing.
- Wildlife player relation starts from kind data, then moves per creature. `species.json` already has `predator` (wolf and bear true, deer and rabbit false). All animals share faction 15, so a faction-wide standing cannot make wolves hostile and deer neutral. `recordPlayerIncident` currently ignores Monster and Animal victims.
- Populate is keyed by `worldId`, capped at 256, and cleared on `unloadWorldLocked`. Villages take a merchant, two guards, and four villagers before wilderness Warriors.

Architecture notes:

- Spawn from the existing world-population owner, inside the 256 cap. Design reserves enough of that cap for the settlement set. `GamePlayState` does not loop tiles and create wildlife.
- Placement uses the walkable rules already used for wilderness Warriors. Monsters and animals use their JSON behavior. Do not add policy in `createMonster` / `createAnimal`.
- One faction id per category. A goblin overridden onto faction 1 must still not move Warrior standing. Faction rows stay the NPC-versus-NPC table. They are not the player relation for wildlife.
- Owner decision: monsters start Hostile to the player. Animals start Neutral unless `predator` is true, then Hostile. The seed is data on the kind. A missing monster key defaults Hostile. A missing animal `predator` defaults Neutral. No species name is special-cased in code.
- The live score is per creature, same clamp and thresholds as faction standing (`[-100, 100]`, Hostile at `<= -50`, Allied at `>= +50`). Hostile seeds at `-50` and Neutral at `0`, so one Gift or one Assault can cross the line. `recordPlayerIncident` writes that score for a Monster or Animal and still does not write the humanoid faction sidecar. `Layer_Enemy` for that creature follows its own score.
- A named individual uses the same score. `ActorIdentity` does not grow a second relation. Slice 17 adds a witness fraction onto that score. It does not add a species-global variable.
- Populate writes a tracked identity, name empty, for every monster and every predator. Other animals stay anonymous, so the far band leaves them at 0 Hz. A caller may still pass an identity for one of them. The factory does not decide significance.
- Out of scope: per-species factions, new behaviors, minimap dots, save/load of the spawned actors, a species-global grudge, a dungeon world.

Checklist:

- [x] Kind data seeds the starting relation; the per-creature score moves with incidents
- [x] Design: counts, biomes, and the cap reserved for settlements
- [x] Production populate calls `createMonster` / `createAnimal`, registers them on the `worldId`, and writes a tracked identity for monsters and predators only
- [x] Unload clears them with that world. Pause/resume does not respawn
- [x] Killing wildlife still leaves Warrior standing unchanged
- [x] Owning docs updated (`docs/world/WorldPopulation.md`, `docs/ai/AIManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] `loadNewWorld` places wildlife without `GamePlayState` calling `createMonster` or `createAnimal`
- [x] Settlement NPCs still spawn under the shared cap
- [x] Unload then load does not leave the previous world's wildlife
- [x] A wolf starts Hostile and a deer starts Neutral; one Gift makes that wolf Neutral; one Assault makes that deer Hostile; another deer is unchanged
- [x] A monster kill does not change player standing with faction 1
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `world_population_tests`, `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. World load places capped wildlife on the existing populate path; Monster and Animal player relation is a per-creature score seeded from kind data. Committed as `0fd2fa47`. Gate: `ninja -C build`; `world_population_tests` (17 cases); `ai_manager_edm_integration_tests` (56 cases); `entity_data_manager_tests` (100 cases); `behavior_functionality_tests` (141 cases); `background_simulation_manager_tests` (51 cases); `background_simulation_manager_benchmark` (7 cases).

## Slice 16: Persist player standing

Goal: Per-faction player standing is saved and restored with the existing save slot, keyed by `worldId`, so a later session keeps how humanoid factions regard the player. Wildlife scores are per creature and wait for Slice 20. Live NPCs are not saved here.

Current foundation:

- Standing is an EDM `SparseSidecar<PlayerFactionStanding>` written on the main thread by `AIManager::recordPlayerIncident` and `adjustPlayerStanding`. It dies with the process.
- `SaveGameManager` already stores a `DiscoverySaveBlob` beside the player in the `FORGESAVE` slot. A worldId mismatch starts discovery unexplored.
- Wildlife player relation is the per-creature score from Slice 15, not a faction-14 or faction-15 seed. A new spawn starts from kind data. This slice does not save those scores.
- Monster and Animal incidents still do not move humanoid standing.

Architecture notes:

- Extend the existing slot with the faction-standing bytes and `worldId`. Do not add a second save manager. Old slots that have no standing block still load the player and discovery.
- Restore runs once, on the main thread, into the faction sidecar. A worldId mismatch starts faction standing at 0. Wildlife scores are re-seeded from kind data when those creatures spawn.
- EDM remains the store. The save manager does not own relation policy.
- Out of scope: saving `ActorIdentity` or live NPCs, inventories, or needs; implementing `WorldManager::loadWorld`; a diplomacy UI. A later actor save uses the Slice 13 id. It does not mint a second one.

Checklist:

- [x] Design: blob layout, version, and mismatch behavior
- [x] Save and load standing with the existing slot, keyed by `worldId`
- [x] An old slot without the block still loads
- [x] A loaded standing replaces the seed; it does not add to it
- [x] Owning docs updated (`docs/managers/SaveGameManager.md`, `docs/ai/AIManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Save, then load, restores each faction's standing for the same `worldId`
- [x] A different `worldId` starts from defaults
- [x] A pre-slice save still loads the player
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: save coverage and `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Version-3 saves store faction standing keyed by `worldId`; restore replaces the 16 scores; wildlife scores stay unsaved. Gate: `ninja -C build`; `save_manager_tests` (14 cases); `ai_manager_edm_integration_tests` (61 cases); `entity_data_manager_tests` (100 cases).

## Slice 17: Witnessed scores

Goal: A creature that sees an incident against its own kind takes a smaller step on its own player-relation score. The herd learns from what it watched. The faction table does not move, and creatures that were not there do not change.

Current foundation:

- Slice 15 keeps a per-creature score for monsters and animals. Assault, Kill, and Gift write that creature only. A second deer stays as it was.
- Radius scans already exist. Emotion contagion (Slice 14) writes fear, not relation scores.
- Humanoid faction standing stays the player relation for NPCs. Wildlife incidents still must not move it.

Architecture notes:

- The witness pass runs on the main thread beside `recordPlayerIncident`. It reads an existing radius scan. Each witness of the same kind (`typeId` within the same `CreatureCategory`) adds a fraction of the incident delta to its own score. Same clamp and thresholds as Slice 15.
- Anonymous and tracked individuals use the same score. No species-global variable. A later rule can add another fraction; it does not replace this pass.
- A 0 Hz creature in radius still receives the score write and is not woken. Seeing the incident does not put it on the coarse clock.
- The fraction is data, one constant, not a per-species branch. No new spatial index and no per-frame allocation.
- Out of scope: humanoid faction standing changes, dialogue, a grudge stored apart from the creature score.

Checklist:

- [x] Design: fraction, radius, and which incident types witness
- [x] Same-kind witnesses move their own scores; others do not
- [x] Humanoid faction standing stays unchanged
- [x] Owning docs updated (`docs/ai/AIManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Killing a deer moves a nearby deer's score and leaves a far deer and a nearby wolf unchanged
- [x] Warrior standing is unchanged
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `ai_manager_edm_integration_tests`, `behavior_functionality_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Same-kind witnesses within 250 px take half of the victim's applied score change; humanoid standing stays unchanged. Committed as `2b0ae17e`. Gate: `ninja -C build`; `ai_manager_edm_integration_tests` (68 cases); `behavior_functionality_tests` (145 cases).

## Slice 18: Coarse encounters

Goal: Two creatures on the coarse clock can meet and resolve one fight or a flee without collision or a path request. A monster can reach a village while the player is elsewhere. The near band still uses the full combat path.

Current foundation:

- Slice 13's coarse step moves in a straight line and can commit a finished forage or combat action on the main thread. It does not run `execute*` or collision.
- Slice 15 makes monsters Hostile to villagers through the existing faction row, and Hostile to the player through the creature score. Anonymous wildlife past the far radius are at 0 Hz and are not in this pass.
- Active combat, damage, and death already exist for the near band.

Architecture notes:

- After both middle and far joins, the main thread pairs visitors from that update at 250 px, unscaled. A living NPC on the coarse clock initiates when its faction row has a Hostile cell, or when it is a Monster or Animal with a Hostile creature score toward the player. The partner is another living NPC that is not Active. Pairing is either directed Hostile stance, or a Hostile creature score on the initiator when the partner is an Animal. One main-thread Fight or Flee commit follows. A 0 Hz target in that range is included for the resolution only, then stays 0 Hz. An anonymous monster does not cross the map; a tracked visitor with a Hostile row walks toward the nearest Hostile-stance creature.
- That commit is the hit Slice 21's quiet timer resets on, and the prey hit Slice 19's hunger reads. No path request, no collision world, no projectile. One commit per pair per `BackgroundSimulationManager::update`.
- The player is never resolved here. The player stays on the Active combat path.
- Out of scope: formation combat, siege, a new damage formula.

Checklist:

- [x] Design: range, who may pair, and the single commit
- [x] A far tracked monster and a far villager in range resolve one damage commit
- [x] A 0 Hz deer in range is included for that commit only, then returns to 0 Hz
- [x] A far anonymous monster does not travel to the fight
- [x] No path request and no collision query from the coarse step
- [x] Owning docs updated (`docs/managers/BackgroundSimulationManager.md`, `docs/ai/AIManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A tracked monster and a villager left in the far band lose health while the player is elsewhere
- [x] The same pair inside the near band still uses the Active combat path
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `background_simulation_manager_tests`, `behavior_functionality_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Main-thread coarse pairing at 250 px commits one fight or flee; 0 Hz inclusion without waking; tracked Hostile-row visitors walk toward the nearest Hostile creature; player and near band stay on Active combat. Committed as `eabb46dc`. Gate: `ninja -C build`; `background_simulation_manager_tests` (61 cases); `behavior_functionality_tests` (146 cases); `background_simulation_manager_benchmark` met the mixed-count Debug bar.

## Slice 19: Creature hunger

Goal: Hunger can live on any creature, seeded from kind data, and the selector already in the coarse and Active loops reads it. A predator hunts when hungry. A deer does not grow a civilian forage need.

Current foundation:

- `NpcNeedData` is seeded for civilian humanoid Idle/Wander roles. The selector scores Forage from that pressure. Wildlife do not get an entry.
- `species.json` `predator` is the kind fact Slice 15 uses for the starting player relation. Monster types have no hunger field.
- Slice 13's coarse step already calls `tickNeed` for whoever has an entry.

Architecture notes:

- The sidecar stays the store. A kind template, not a species name in code, decides whether a creature gets an entry and whether high pressure raises Attack against prey or Forage against a harvestable. Prey is "animal whose `predator` is false." Monsters get a template key; a missing key means no hunger.
- `tickNeed` and the selector stay the policy. `createMonster` / `createAnimal` only store the entry the template asked for.
- Anonymous and tracked creatures use the same hunger. A full inventory still follows Slice 10 for foragers. Hunter pressure falls on the Slice 18 damage commit when the target is prey. Slice 25 does not subtract hunger again. A 0 Hz prey animal in range is included for that commit only.
- Out of scope: a new behavior type, migration, carcass items, a hunger HUD.

Checklist:

- [x] Design: template fields, who counts as prey, and the selector weight
- [x] Predators and opted-in monsters gain a need entry; non-predator animals do not
- [x] High predator pressure selects Attack against a prey animal in range on the coarse step and in the Active loop
- [x] A successful hunt commit lowers that pressure
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/managers/EntityDataManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A hungry wolf on the coarse step closes on a deer; a hungry deer does not gain a forage need
- [x] After a hunt commit the wolf's pressure drops
- [x] A villager's existing forage need is unchanged
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `background_simulation_manager_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Predators and opted-in `hunts` monsters gain a need entry from kind data; high pressure selects Attack against prey; a hunt commit drops that pressure; non-predator animals and civilian forage stay unchanged. Committed as `daeab7f5`. Gate: `ninja -C build`; `behavior_functionality_tests` (153 cases); `background_simulation_manager_tests` (66 cases); `background_simulation_manager_benchmark` met the mixed-count Debug bar.

## Slice 20: Persist tracked actors

Goal: Tracked individuals come back after a load with the same id, name, position, player-relation score, and hunger. Anonymous wildlife are generated again. The Slice 13 id is the key. No second id, and no full-world save.

Current foundation:

- Slice 13 assigns an id when `ActorIdentity` is created. Slice 16 saves faction standing in the existing `FORGESAVE` slot and does not save creatures.
- `WorldManager::loadWorld` is still a stub. New games enter through `loadNewWorld`, which would populate a fresh set and duplicate anyone restored if both run.
- Anonymous creatures have no identity. Tracked creatures are significance `1`, any category.

Architecture notes:

- Extend the same slot. One record per tracked individual: id, name, category, type ids, position, relation score, and need pressure when an entry exists. Old slots with no actor block still load the player, discovery, and faction standing.
- Restore runs on the main thread before populate. Populate must not create a second creature for an id already restored. Anonymous wildlife still spawn inside the 256 cap, counting the restored individuals.
- A worldId mismatch drops the actor block and populates fresh. Unload still destroys everyone.
- The block does not store a follow target or a scarcity goal. Slice 24 rebinds pups after restore. Slice 22 recomputes a scarcity goal from the live reserve.
- Out of scope: inventories, behavior-tree snapshots, anonymous herds, dialogue, a new save manager. Slice 25 adds the dead skip on this restore.

Checklist:

- [x] Design: actor-block layout and the populate skip
- [x] Save and load tracked individuals in the existing slot
- [x] An old slot without the block still loads
- [x] Reload does not duplicate a restored id
- [x] Anonymous wildlife still generate
- [x] Owning docs updated (`docs/managers/SaveGameManager.md`, `docs/world/WorldPopulation.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A named wolf and a villager return with the same id, score, and hunger
- [x] An anonymous deer does not return as the same creature
- [x] A pre-slice save still loads the player and faction standing
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: save coverage, `world_population_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Version-4 slots store tracked actors keyed by `worldId`; restore recreates the saved Slice 13 id before populate; anonymous wildlife still generate. Committed as `28cd35d6`. Gate: `ninja -C build`; `save_manager_tests` (17 cases); `world_population_tests` (22 cases).

## Slice 21: Stance recovery

Goal: A faction pair can step back from Hostile toward Neutral, and from Neutral toward Allied. Combat still makes enemies. Quiet time and trade can undo it. The 16×16 table stays the only NPC-versus-NPC store.

Current foundation:

- `worsenStance` steps Allied → Neutral → Hostile. A hit between different factions sets both directions Hostile. Nothing steps a cell back.
- Gifts, trade, and theft already write player standing and NPC memory through `SocialController`. They do not write the stance table.
- `setStance` emits `StanceChangedEvent`. Reset fills Neutral and does not emit.

Architecture notes:

- `AIManager` owns the step back, main thread only. One step per quiet interval, and one step from a gift or a completed trade between members of the two factions. Theft does not heal.
- The interval and the gift/trade count are data, not per-faction code. Design picks the numbers. The table does not gain a float; it stays the three-value cell.
- Player standing is unchanged here. Wildlife scores are unchanged here. A Slice 18 damage commit is a hit: the quiet interval restarts, and a fresh hit still forces Hostile.
- Out of scope: a diplomacy UI, scripted treaties, per-species factions.

Checklist:

- [x] Design: quiet interval, and how many gifts or trades buy one step
- [x] Hostile can become Neutral, and Neutral Allied, without a reload
- [x] A fresh hit still forces Hostile
- [x] Owning docs updated (`docs/ai/AIManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Two factions left Hostile with no further hits are Neutral after the interval
- [x] A gift or a completed trade between them steps the cell back once
- [x] An assault during the interval leaves them Hostile
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. `AIManager` owns the step back: 3600 game seconds of quiet, or one peace act, moves an armed directed cell one step toward Allied; unarmed defaults stay; recovery clocks are not saved. Committed as `8aad7922`. Gate: `ninja -C build`; `ai_manager_edm_integration_tests` (75 cases); `social_controller_tests` (46 cases); Debug `ai_scaling_benchmark` `AIScalingTests/AIEntityScaling` medians stayed under 10 ms (peak 9.46 ms at 25000).

## Slice 22: Scarcity relocation

Goal: A scarce area pushes civilians who live there to leave toward food. `ScarcityEvent` currently only writes the event log when the player is near. The selector and the coarse step read the same scarcity fact.

Current foundation:

- `HarvestCommit` emits `ScarcityEvent` when a local reserve is exhausted. `GamePlayState` logs it if the player harvested or stands inside the radius. No behavior reads it.
- Forage already refuses a node that would break `NPC_HARVEST_RESERVE` and backs off. The NPC then stands at home.
- Settlements and the harvestable snapshot already exist. The coarse step can walk a straight line.

Architecture notes:

- One scarcity record per area, edge-triggered, cleared when respawn refills the reserve. Civilians whose `need.home` lies in a scarce area get a temporary goal: the nearest settlement or snapshot cluster that is not scarce. That goal sits under combat, flee, and hunger in the motive order, and above the role schedule. The coarse step walks it. The goal is not saved.
- No new behavior type and no migration system. The goal is a point on the need entry or a sibling field, dropped when the area recovers or the NPC arrives.
- Anonymous wildlife do not relocate. Tracked predators follow Slice 19, not this.
- Out of scope: a caravan, a new village, the player being pushed.

Checklist:

- [x] Design: where the goal is stored, and how recovery clears it
- [x] A villager in a scarce area walks toward a stocked area on the coarse step
- [x] Recovery or arrival clears the goal and the home role returns
- [x] The event log behavior is unchanged
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/events/EventManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] After a local depletion, a civilian leaves home and a civilian outside the area does not
- [x] Respawn of the reserve stops the push
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `world_resource_manager_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. `HarvestRespawn` keeps the scarce-cell record; `AIManager` publishes copies; `CreatureNeed` stores a runtime goal on `NpcNeedData` and relocates civilians whose home is scarce. Committed as `cd21987e`. Gate: `ninja -C build`; `world_resource_manager_tests` (32 cases); `behavior_functionality_tests`; Debug `ai_scaling_benchmark` `AIScalingTests/AIEntityScaling` median 9.73 ms at 25000; Debug `background_simulation_manager_benchmark` production-frame peak avg 4.595 ms / max 11.720 ms at 10000.

## Slice 23: Role schedules

Goal: Time of day can change what a role is for, from data on that role. A merchant works by day and goes home at night. The environment snapshot keeps scaling detection, speed, and caution. The schedule picks the role bias. It does not replace the selector's fear, hunger, or combat.

Current foundation:

- `EnvironmentSnapshot` scales detection, move speed, and caution from time period and weather. It does not change behavior type.
- Home role is whatever `assignBehavior` stored. Populate assigns merchant Idle, guard Guard, villager Wander, and they keep that for the whole day.
- The coarse step and the Active selector both already run.

Architecture notes:

- A schedule is a small table on the class or role: time period → home-role bias. Missing table means no change. The bias is the home target only when combat, flee, hunger, and scarcity travel are clear. The coarse step uses the same table.
- Do not add a script runner or a new behavior type. Guards and merchants use roles that already exist.
- Weather can be a column later. This slice is time period only.
- Out of scope: a calendar UI, seasonal migration, unique dialogue at night.

Checklist:

- [x] Design: table layout and which roles ship a schedule
- [x] A scheduled merchant is Idle by day and at home at night, unless the selector has a stronger motive
- [x] A role with no table does not change across the day
- [x] The coarse step and the Active loop agree
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/ai/BehaviorExecutionPipeline.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Advancing the clock moves a scheduled NPC and leaves an unscheduled NPC in its assigned role
- [x] A hostile contact during the night role still preempts the schedule
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. RoleSchedule owns the time-period home bias; missing table means no change. Committed as `301c68b4`. Gate: `ninja -C build`; `behavior_functionality_tests`; Debug `ai_scaling_benchmark` `AIScalingTests/AIEntityScaling` median 9.42 ms at 25000; Debug `background_simulation_manager_benchmark` production-frame peak avg 4.732 ms / max 14.245 ms at 10000.

## Slice 24: Kin follow

Goal: A young animal follows the nearest adult of its species. `Follow` already exists. Pup's suggested behavior is Follow, and nothing ever gives it a leader.

Current foundation:

- `animal_roles.json` Pup suggests Follow. Adult suggests Wander. Alpha suggests Guard. Populate does not spawn animals until Slice 15.
- `Follow` keeps a target and a distance. The selector does not enter Follow (Slice 7 left that out).
- Same-kind is `CreatureCategory` plus `typeId`, the same key Slice 17 uses for witnesses.

Architecture notes:

- On spawn, after a Slice 20 restore, and when a leader dies, a Pup that is on the Active loop or the coarse clock binds Follow to the nearest living Adult or Alpha of the same species within a data radius. No leader in range leaves the Pup on Wander until the next tick finds one. A far anonymous herd stays at 0 Hz together, so those pups are not pulled across the map. The leader id is not saved.
- This is the one selector enter into Follow, and only for a role whose suggested behavior is Follow. Humanoids do not gain it.
- The coarse step walks the follow offset in a straight line. The near band uses the existing Follow executor.
- Out of scope: breeding, packs with ranks beyond Pup/Adult/Alpha, a new behavior type.

Checklist:

- [x] Design: bind radius, retarget on death, and the coarse-step offset
- [x] A Pup follows the nearest same-species adult
- [x] The adult's death binds a different adult, or Wander when none remain
- [x] A humanoid is never bound by this rule
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/world/WorldPopulation.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A Pup stays with an adult across a coarse-step interval
- [x] Killing that adult moves the Pup to the other adult
- [x] A villager does not start following
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `world_population_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. KinFollow binds the nearest same-species Adult or Alpha within 512 px; no leader Wanders and `homeRole` stays Follow. Committed as `2be5cc09`. Gate: `ninja -C build`; `behavior_functionality_tests` (180 cases); `world_population_tests` (24 cases); Debug `ai_scaling_benchmark` `AIScalingTests/AIEntityScaling` median 9.79 ms at 25000; Debug `background_simulation_manager_benchmark` production-frame peak avg 4.810 ms / max 13.104 ms at 10000.

## Slice 25: Death facts

Goal: A death is a fact other systems can read. A tracked individual who died is not restored by Slice 20. A hungry predator can finish a hunt on a fresh prey death. The body is not a loot screen.

Current foundation:

- Death already updates health, memory, and the combat totals. Slice 17 moves witness scores. Slice 19 drops hunger on a hunt commit. Slice 20 would restore whoever was saved, including someone who died after the save if the block still says alive, and would also restore a corpse saved at death if the block has no dead bit.
- Harvestables are the only spawned resource. There is no corpse entity.

Architecture notes:

- EDM stores a short-lived death record: id if the victim had an `ActorIdentity`, category, type id, position, time. The record expires on a data timer or on unload. It is not a new entity and not a harvestable node.
- Slice 20's restore skips an id whose record says dead, or whose saved block carries the dead bit written at save time. A living save of someone who later dies stays dead across the next load.
- Hunger already dropped on the Slice 18 commit that caused the death. This record does not drop it again. The record is what Slice 20 skips, and it expires on a data timer or on unload. No item is created.
- Witnesses stay Slice 17. This slice does not move scores.
- Out of scope: a loot window, inventory transfer, a carcass mesh, resurrection.

Checklist:

- [x] Design: record layout, lifetime, and the save bit
- [x] A dead tracked id does not come back on load
- [x] A predator's hunger commit can consume a fresh prey death in range
- [x] An anonymous death still expires and is not saved
- [x] Owning docs updated (`docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/ai/BehaviorModes.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Save after a named wolf dies, then load: that id is absent
- [x] A hungry wolf next to a fresh deer death loses hunger and no item spawns
- [x] A villager who was alive at save returns
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: save coverage, `behavior_functionality_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Death facts store a short-lived EDM record and a session dead-id skip; restore skips a dead tracked id; a hungry hunter can consume a fresh prey death. Committed as `b2be5cff`. Gate: `ninja -C build`; `save_manager_tests` (20 cases); `world_population_tests` (26 cases); `entity_data_manager_tests` (103 cases); `behavior_functionality_tests` (183 cases); `background_simulation_manager_tests` (68 cases); Debug `ai_scaling_benchmark` `AIScalingTests/AIEntityScaling` median 9.52 ms at 25000; Debug `background_simulation_manager_benchmark` production-frame peak avg 4.834 ms / max 12.530 ms at 10000.
