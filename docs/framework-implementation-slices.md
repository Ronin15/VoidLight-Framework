# Framework Implementation Slices

Process for complete feature chunks in this repo. This file owns the process —
not a product roadmap. Add work as a `## Slice N` section when it is scheduled.

A **numbered slice** has a **Goal**, **Checklist**, and **Acceptance checks**.
The section holds intent and data, not the design. The design is a plan in
`.cursor/reports/`. It is not done until every required item in **that
section** is `[x]`, owning docs and tests are updated, the slice-complete
gate has passed, **game-systems-architect** has reviewed each landing, and
Status is one line in the same commit as the landing.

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
| **Slice complete** | Before the slice commit | Every required Checklist and Acceptance item `[x]`; owning docs and tests updated. Reuse the latest green per-change run when no production or test file changed after it. Otherwise `ninja -C build`, then the Boost.Test executables covering the slice's changed code (`--run_test` when a case is enough). A hot-path slice also runs the owning Debug bench once after the last production change and meets the Debug time bar below. No core suite. No Release build. |
| **Landing review** | Before committing a landing | `game-systems-architect` on that landing. A second pass covers the fixed files only after a High or a contract-level Medium. Low findings do not start one. Fixes fold into the commit. Do not commit a landing unreviewed. |
| **Branch / PR** | Before main, and once before the next feature/controller batch — not each commit or slice completion | `ctest --test-dir build --output-on-failure -LE benchmark`; cppcheck, clang-tidy, ASan, TSan (sanitizers are mutually exclusive); Release benches. Slice 6S thread-sanitizer acceptance is part of that run. Optional Valgrind. |

Interactive `./bin/<cfg>/VoidLight_Template` is display-gated. Leave visual/GPU
residuals `[ ]` until confirmed; they do not block slice-complete.

### Debug time bar

A slice that changes AI, background simulation, collision, pathfinding, events, particles, projectiles, threading, GPU, SIMD, or an EDM batch path runs the owning Debug bench at slice-complete. Production-frame average stays within the 10 ms manager budget and production-frame max stays within the 20 ms hitch threshold, at every scale count that bench already runs. A rate-limited step that lands on one frame uses that same max bar. The dev cycle measures Debug. Release benches run at the Branch/PR gate before main. A miss fails the slice: fix it in that slice, or schedule a performance slice before the next feature slice. A measurement slice may land; it does not mark the measured system ready for the next feature while the Debug times miss the bar. Hot-path design traces the live callers of the timed path and names the remaining cost with `file:line` before implement. A plan that keeps the time bar and does not show how the change meets it at the bench scale counts goes back to design. After a bench miss, trace the remaining cost in the landed code before another design pass. Design does not relax the time bar.

### Sanitizer builds

ASan and TSan are mutually exclusive. Delete `build/CMakeCache.txt` when switching.

```bash
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=address -fno-omit-frame-pointer -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" -DUSE_MOLD_LINKER=OFF && ninja -C build
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=thread -fno-omit-frame-pointer -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread" -DUSE_MOLD_LINKER=OFF && ninja -C build
export TSAN_OPTIONS="suppressions=$(pwd)/tests/tsan_suppressions.txt"
```

## Implementing a slice

This section owns Routing. Core loop for one unit: design → implement → review → docs → gate → commit. The main session coordinates. It does not design the change or walk the module. It rejects a hot-path plan that does not name the remaining cost with `file:line`. It rejects a plan that does not name the owning path for each new type, field, policy, and mutation, using Feature paths in `AGENTS.md`. The spawn prompt is the handoff: the slice item, the source paths, and any finding. Agents live in `.cursor/agents/`. Skills live in `.cursor/skills/`.

The slice holds intent only: goal, foundation, constraints, checklist, acceptance. Design and review return their text. The main session saves it under `.cursor/reports/` (gitignored). Implement writes `<topic>-landing.md` there. Write `.cursor/reports/handoffs.md` only to resume a paused unit in a later session. Scratch logs, sanitizer captures, and gate stdout go in `.cursor/tmp/` (gitignored). Do not write those files to OS `/tmp`.

1. **Open or add** `## Slice N: …` with goal, foundation, constraints,
   checklist, and acceptance. Cross-read [ARCHITECTURE.md](ARCHITECTURE.md)
   and any doc linked in the slice. Do not put the design in this file.
2. **Integrator** (`systems-integrator`) before design of the first slice in
   a scheduled batch, and before a slice that crosses systems one landing
   review will not see together. Pass the slice items and the source paths.
   It maps live owners, threads, update order, and the Feature path for each
   gap. The main session saves `.cursor/reports/<batch>-integrator.md`.
   Re-run it when live owners changed, or when the next slice touches a
   contract that map did not cover. A one-file fix with no ownership or
   contract change skips this pass. Design does not start until that
   required report is saved.
3. **Design** (`cpp-design-specialist`) once for a commit-sized unit whose
   ownership, lifecycle, or structure is open. Pass the files, the open
   questions, and the integrator report path when that pass was required.
   It returns the plan, including the Feature path for each new type, field,
   policy, and mutation (`AGENTS.md`). The main session saves
   `.cursor/reports/<slice>-<topic>-design.md`, then spawns
   **game-engine-specialist** with that path, the overrides, and the test
   commands. A plan that omits that path table, puts NPC policy in a
   controller, spreads one feature's rules across callers, starts without a
   required integrator report, or breaks a contract that report named goes
   back to design. An open choice goes back to design. A one- or two-file
   fix with no open design goes straight to implement.
4. **Implement** (`game-engine-specialist`) executes that plan in the owning
   `include/` + `src/` modules, runs the commands the plan lists, and writes
   `<topic>-landing.md`. One commit-sized unit. Doc notes go in the landing.
5. **Review** (`game-systems-architect`) on that landing, before commit.
   Pass the files. It returns the report. The main session saves it. A High
   or a contract-level Medium goes back to implement, then one review of
   the fixed files. Low findings ship with the docs pass and do not start a
   second review. Fixes fold into the same commit. A finding that is not
   fixed becomes a checklist item. A large landing splits across review
   agents only when the diff partitions into file sets that do not share a
   write and do not share a contract. Each reviewer gets its file list. The
   main session merges the findings. A shared contract stays with one
   reviewer.
6. **Docs** (`docs-specialist`) after the landing review is clean. It writes
   the owning docs from the landed code and checks off each implementation
   item the live code meets. Leave gate acceptance items open until the
   slice-complete gate. That pass may overlap design of the next scheduled
   unit. It does not run the build or the tests.
7. **Slice-complete gate**, then Status, then one commit. Reuse the latest
   green per-change run when no production or test file changed after it.
   Otherwise run the slice-complete commands. A hot-path slice still runs
   the owning Debug bench once after the last production change. After the
   gate is green, the main session checks off the gate acceptance items and
   sets Status to one line: `Complete. <landed decision>.` No commit hash,
   no gate dump, no review narrative, and no source line numbers. The
   commit holds production, tests, docs, checklist, and Status. Do not make
   a follow-up commit to record the hash; the hash lives in `git log`.
   Leave the section in this file. Completed slices move to
   `docs/framework-implementation-slices-archive.md` only when the user decides
   this roadmap has become too large to use; do not create the archive or move
   sections on slice completion. A residual that can fail a test becomes a
   checklist item on the next slice that touches that contract. An adjudicated
   won't-fix goes in `docs/review-non-issues.md`.

On every spawn, overlap read-only work. Review, design, **docs-specialist**,
and **systems-integrator** do not write production code, so they may run
together when they do not write the same file. While a unit is in review,
start design of the next scheduled unit when that design does not depend on
a finding still open in the review. If the review returns a High or a
contract Medium in files that design read, drop that plan and design again
after the fix commits. Implement of the next unit waits until the previous
unit's production changes are committed. One implement agent is the only
production writer. Do not design and implement the same unit in parallel.
If implement is red, fix before review. Stop at the requested phase. One
commit per unit. The owner pushes.

**cpp-debug-specialist** takes the failing command and the first error
block. **docs-specialist** runs after the landing review is clean and may
overlap the next unit's design. **systems-integrator** maps live contracts
before the design that needs them. It is not a phase of every slice.
**quality-engineer** for a requested gate, for a slice-complete re-run when
production or tests changed after the last green per-change run, and for
the owning Debug bench when slice-complete requires it. Run the Branch/PR
gate once before main, and once before the next feature/controller batch.

### Section shape

| Block | Use |
| --- | --- |
| **Goal** | What “done” means |
| **Current foundation** | What already exists — do not rebuild |
| **Architecture notes** / **Problem** | Constraints and ownership |
| **Checklist** | `[ ]` / `[x]` implementation steps |
| **Acceptance checks** | `[ ]` / `[x]` verification gates — all required |
| **Status** | Open/partial note, or one line before the slice commit: `Complete. <landed decision>.` The commit hash stays in `git log` |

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
death stays dead. Slices 27–93 are scheduled. 27–30 and the later save
tails are one persist chain: world, inventories, clocks, play save, then
the fields later slices add. 31–49 keep the world changing and readable.
50–61 let the player read and act on those facts. Dialogue, fishing,
crafting, cooking, smelting, blacksmithing, building, and the diplomacy
panel land in that range. Cooking, smelting, and blacksmithing are named
recipe files on the crafting domain. Farming lands at 65. World modules
stay world items: tiles, harvestables, settlements, and world load.
World gameplay domains live in `include/controllers/world/`, beside
`HarvestController`, `WeatherController`, and `DayNightController`.
Controllers do not own global data. That data lives in EDM. 57 lands
`LootController` before prey meat. 62 gives cooking a meat source.
65 lets the player plant through `FarmingController`. 63 lets NPCs
produce through the crafting domain commit. 66 lets NPC Farmers tend
the same plots. 64 lets a village building come from the building
domain commit. 93 parks the current world so a dungeon or interior can
load without destroying the resident overworld session. 58 and 73 use
that park and resume the resident play session. 67–92 are the next engine features those owners leave
open: survival, tools, durability, skills, locks, quests, interiors,
stealth, audio cues, taming, companions, markets, caravans, treaties,
faction war, siege, humanoid life, autosave, calendar, weather rows,
loot tables, populate of live classes, alchemy, gemcutting, mana and
abilities, and repair.
These slices share owners, records, and the save slot so a later slice
uses the contract an earlier slice already named. The shared rules name
those contracts. A systems-integrator pass runs once before Slice 27,
once before Slice 31, once before Slice 50, once before Slice 93, and
once before Slice 67.
Each pass maps the live contracts that batch will touch. The Branch/PR
gate runs once before each feature controller batch, and stays on
request otherwise.
Do not pull a later slice forward. Do not rebuild the stance table, the need
sidecar, the harvestable snapshot, or `HarvestCommit` as a second depletion
path. Slice 65 may skip `HarvestRespawn::trackDepleted` for a crop node on
that same commit.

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
| 27 Restore the saved world | 2, 6.1, 20 | 25 |
| 28 Inventories | 20, 27 | 27 |
| 29 Clocks, health, and stance | 5, 21, 27 | 28 |
| 30 Save and load in play | 16, 20, 27, 28, 29 | 29 |
| 31 Weather shelter | 4, 23, 27 | 30 |
| 32 Seasonal herds | 13, 24 | 31 |
| 33 Season and regrowth | 6.1, 22 | 32 |
| 39 Coarse forage shed | 10, 13 | 33 |
| 34 Breeding | 13, 15, 19, 24, 27, 32 | 39 |
| 35 Merchant restock | 6, 10, 28, 39 | 34 |
| 36 Tracked memory | 14, 20 | 35 |
| 37 Minimap marks | 8, 13 | 36 |
| 38 Guards and death facts | 25 | 37 |
| 40 Equipment, stamina, and hotbar | 28 | 38 |
| 41 Ground items and containers | 27, 28 | 40 |
| 42 Wildlife score recovery | 15, 21, 27 | 41 |
| 43 Allied wildlife | 15, 42 | 42 |
| 44 Pups become Adults | 24, 27, 34 | 43 |
| 45 Settlement recovery | 2, 13, 25, 27 | 44 |
| 46 Raid alert | 18, 38 | 45 |
| 47 Temperature | 4, 31 | 46 |
| 48 Load after death | 30 | 47 |
| 49 Hearing | 4, 18, 46 | 48 |
| 50 Dialogue | 13, 36, 42, 43 | 49 |
| 51 Fishing | 6, 27, 33 | 50 |
| 52 Crafting | 28 | 51 |
| 57 Corpse loot | 19, 25, 28, 41 | 52 |
| 62 Prey meat | 25, 41, 57 | 57 |
| 65 Farming | 6, 27, 28, 33 | 62 |
| 53 Cooking | 51, 52, 62, 65 | 65 |
| 54 Smelting | 52 | 53 |
| 55 Blacksmithing | 40, 54 | 54 |
| 63 NPC production | 28, 35, 52, 53, 54, 55, 62, 65 | 55 |
| 66 NPC farming | 6, 27, 33, 35, 65 | 63 |
| 56 Building | 27, 31, 52 | 66 |
| 64 NPC building | 27, 31, 56, 63 | 56 |
| 93 Park and unpark the current world | 27, 30 | 64 |
| 58 Dungeon world | 27, 30, 93 | 93 |
| 59 New settlements | 2, 22, 27, 45 | 58 |
| 60 Diplomacy panel | 16, 21, 42, 43 | 59 |
| 61 Shop stock and economy HUD | 28, 35, 57, 63 | 60 |
| 67 Player needs | 40, 53 | 61 |
| 68 Tools | 51, 52, 55 | 67 |
| 69 Durability | 40, 55 | 68 |
| 70 Skills | 51, 68 | 69 |
| 71 Locks | 41, 70 | 70 |
| 72 Quests | 36, 50, 57 | 71 |
| 73 Interiors | 56, 58, 93 | 72 |
| 74 Stealth | 49 | 73 |
| 75 Audio cues | 49 | 74 |
| 76 Taming | 43, 50 | 75 |
| 77 Companions | 24, 76 | 76 |
| 78 Markets | 35, 61, 63 | 77 |
| 79 Caravans | 59, 78 | 78 |
| 80 Treaties | 21, 60 | 79 |
| 81 Faction war | 18, 21, 46, 80 | 80 |
| 82 Siege | 56, 81 | 81 |
| 83 Humanoid life | 34, 44 | 82 |
| 84 Autosave | 30, 48 | 83 |
| 85 Calendar | 29 | 84 |
| 86 Weather rows | 31, 47 | 85 |
| 87 Loot tables | 57, 58 | 86 |
| 88 Populate live classes | 63, 64, 66 | 87 |
| 89 Alchemy | 52, 53 | 88 |
| 90 Gemcutting | 52, 54 | 89 |
| 91 Mana and abilities | 40, 67, 89 | 90 |
| 92 Repair | 55, 69 | 91 |

## Slices 13–25 share these rules

Later slices slot into these. They do not grow a second id, a second relation, or a second off-screen combat path.

- **Who keeps moving.** Significance `1` (tracked) takes the far coarse step. Spawn writes that for every NPC, every monster, and every predator, name allowed to be empty. Other animals stay anonymous unless a caller passes an identity. Anonymous creatures past the far radius stay at 0 Hz.
- **Motive order.** The Active selector and the coarse step use one order: combat and flee, then hunger, then scarcity travel, then the role schedule, then the assigned home role. Pup Follow is that home role.
- **0 Hz is not a wall.** A witness score or a fear write may touch a 0 Hz creature in radius and does not wake it. An encounter or a hunt includes a 0 Hz creature only while it is in range of a creature on the coarse clock, then it returns to 0 Hz.
- **One harm commit.** Slice 18 is the only off-screen damage commit. It counts as a faction hit for Slice 21. Slice 19 drops predator hunger on that commit when the target is prey. Slice 25 records the death and does not apply hunger a second time. Slice 20 skips a tracked id marked dead.
- **What save keeps.** Slice 16 stores faction standing. Slice 20 stores tracked individuals. Follow targets and scarcity goals are recomputed. Slice 20 did not save anonymous herds. Slice 27 does.

## Slices 27–93 share these rules

Later slices slot into the 13–25 rules and these. They do not grow a second id, a second relation, a second recipe owner, a second crop owner, a second placement owner, or a second off-screen combat path. The framework stays open: a later addition is a data row, a save tail, a named owner, or a caller of an owner this batch already named.

- **Architecture shape.** Managers stay engine services: AI, EDM, world, collision, pathfinding, events, UI, save, time, sound, particles, projectiles, and resource templates. A new manager is added only for that kind of engine service. A controller is a named gameplay domain. It owns that domain's logic and the named items registered to that domain. A state adds the domain controllers it needs. Controllers do not own global data. That data lives in EDM. `include/world/` holds world items only: noise, terrain, tiles, harvestables, settlements, and world load. `HarvestCommit` stays there because a harvestable is a world item. World gameplay domains live in `include/controllers/world/`. Live files there are `HarvestController`, `WeatherController`, and `DayNightController`. `HarvestController` owns player harvest and calls `HarvestCommit`. A new world-facing domain gets a named controller in that same folder. Creature life lives in a named AI module. NPC eligibility and policy live in one AI module under `include/ai/`. Managers do not depend on controllers. AI does not call a play-state controller.
- **Named files.** A developer finds a feature by its file name. A world item lives in a world module named for that item. A domain lives in the named controller for that domain. Cooking, smelting, and blacksmithing are named recipe files on the crafting domain. They are not controllers. Harvest tool rows register to `HarvestController`. Fishing tool rows register to `FishingController`. Farming tool rows register to `FarmingController`. Durability rows live in `include/controllers/ui/Durability.hpp` on the inventory domain. Alchemy, gemcutting, and repair are named recipe files on the crafting domain. `include/controllers/social/RestockController.hpp` owns merchant restock logic and the restock registry. `include/controllers/social/MarketController.hpp` owns NPC market logic and the market registry. Player merchant trade stays `SocialController`. `include/controllers/world/CaravanController.hpp` owns caravan logic and the caravan registry. `include/controllers/world/LootController.hpp` owns loot logic and the loot-table registry. `include/controllers/world/Corpse.hpp` and `include/controllers/world/PreyMeat.hpp` are named files on that loot domain. They are not controllers. `InventoryController` still opens the container and loots. `include/entities/` stays Entity, Player, Resource, and player states. A new crop, recipe, dish, bar, weapon, catch, building, quest, loot table, tool, restock handle, market good, caravan route, meat drop, or line is a data row on that owner.
- **Open by data.** Policy reads authored rows: kind, role, recipe, crop, catch, cost, production, farm, build, schedule, building, sound, dialogue, loot, tool, skill, need, durability, restock, market, caravan, quest, lock, interior, dungeon, taming, treaty, ability, populate, and world config. A missing row means no change. Policy does not special-case a species, recipe, crop, building, or line name. A new kind of content adds a row. It does not add a branch beside the owner.
- **One owner, callers invoke it.** Design names the Feature path for each new type, field, policy, and mutation. Controllers, factories, and the coarse step call that owner. They do not copy its rules. A world module that holds world-scoped state clears on the same transition and unload paths as `HarvestRespawn`. Slice 93 park snapshots that state with the parked world and does not clear it. A domain controller owns that domain's play logic. Authored rows are data. World load and a main-thread AI commit may read those same rows. They do not include the controller. Runtime progress stays in EDM.
- **Play caller and AI queue.** `GamePlayState` adds domain controllers in `enter()` and is the play caller. Live Interact is merchant trade, then container, then pickup, then wild harvest (`src/gameStates/GamePlayState.cpp:823-831`). A later domain inserts into that same chain. The default order after those domains exist is merchant trade, talk, lock and container, pickup, fishing, farming, then wild harvest. Design may swap talk and trade only with a named reason. `GameEngine` updates states before `AIManager` (`src/core/GameEngine.cpp:1142-1158`). AI production, farming, building, forage restock, caravan, and prey-meat work queue on the main thread. The next `GamePlayState::update` drains that queue and calls the domain controller. NPC market ticks on that same `GamePlayState::update`. Managers and AI do not include a controller. A lethal hit records the Slice 25 death and enqueues destroy (`src/managers/EventManager.cpp:904-911`). Frame-end drain frees NPC inventory (`src/managers/EntityDataManager.cpp:620-627`, `src/core/GameEngine.cpp:1263-1264`). Corpse create cannot wait for the next `GamePlayState::update`. The death commit moves that inventory into the corpse before `freeSlot`. Prey meat may drop on the next `GamePlayState::update` because the Slice 25 death record outlives the slot.
- **Save grows by tail.** Each persist slice appends a versioned block to the same `FORGESAVE` slot. An older slot still loads. A later field is a new tail or a reserved byte already on the record. It is not a second save manager.
- **The seed is the map.** Slice 27 regenerates tiles and settlements from the saved generation config. Load uses `populate = false`, does not call `clearDeadTrackedActors()`, restores mutable facts on the main thread, then populates with the restored handles. Mutable world facts ride in that slot: harvestable depletion, harvestable tiles, respawn timers, scarce cells, anonymous herds, inventories, clocks, stance, later building tile deltas, and later farming planted plots. A `worldId` mismatch drops those blocks and starts fresh. Restore writes depletion on EDM and remaining respawn time plus scarce cells on `HarvestRespawn`. `WorldManager` does not own respawn-timer policy. Restore does not call `HarvestCommit::commit`.
- **Anonymous herds persist without an id.** Slice 27 stores a versioned herd record: kind, position, player-relation score, and reserved bytes for later breeding cooldown, quiet timer, and age. A herd animal that died stays gone. A later birth appends to that same record. Populate does not mint an `ActorIdentity` for them. A matching load restores those herds and skips anonymous animal generation. An older slot with no world block still generates them.
- **Crafting is one domain.** `include/controllers/ui/CraftingController.hpp` owns crafting logic and the recipe registry. `include/controllers/ui/Cooking.hpp`, `Smelting.hpp`, `Blacksmithing.hpp`, `Alchemy.hpp`, `Gemcutting.hpp`, and `Repair.hpp` are named recipe files on that domain. They are not controllers. A dish, bar, weapon, potion, cut gem, or repair is a recipe row on the crafting registry. The craft commit writes EDM inventory on the main thread. Slice 63 `include/ai/Production.hpp` queues a recipe id. The next `GamePlayState::update` runs the same crafting domain commit. Managers do not include `CraftingController`. None of these keep a second stock. Recipe rows load with the controller after `ResourceTemplateManager`. Crafting does not tick each frame. There is no crafting manager. Recipes are item work, not world items.
- **Harvest, fishing, and farming are separate domains.** `HarvestController` owns wild harvest logic and the harvest registry. `HarvestCommit` stays the only depletion commit. `include/controllers/world/FishingController.hpp` owns fishing logic and the catch registry. A new catch is a row on that registry. Water nodes may still deplete through `HarvestCommit`. `WorldHarvestInit` skips water tiles today, so Slice 51 adds the water spawn. `include/controllers/world/FarmingController.hpp` owns farming logic and the crop registry: plant, growth, empty plot, and crop harvest. A mature crop still depletes through `HarvestCommit`. Slice 65 adds a farming harvest type, or another harvestable fact `HarvestCommit` can read without including `FarmingController`, and changes that commit so a crop node does not call `HarvestRespawn::trackDepleted`. `HarvestController` does not harvest a crop node or a fishing node. The AI harvestable snapshot and `commitQueuedHarvests` skip those same nodes. Slice 66 `include/ai/Farming.hpp` queues plant and harvest. The next `GamePlayState::update` runs the same farming domain commit. Crop facts live in EDM and the Slice 27 world tail. Growth ticks in `GamePlayState::update` while the farming domain is active. Crop state clears on the same paths as `HarvestRespawn`. World load may spawn a mature crop from the same authored crop rows. That spawn does not require `FarmingController` to exist yet.
- **Building is one domain.** `include/controllers/world/BuildingController.hpp` owns building logic and the cost registry. Placement spends the cost and calls `WorldManager::modifyTile`. Tile deltas are world facts on the Slice 27 world tail. The controller does not store that delta list. A new building is a `world_objects.json` row and a cost row. Slice 64 `include/ai/Building.hpp` queues a place. The next `GamePlayState::update` runs the same building domain commit. Shelter, including a player-built or NPC-built `BUILDING` tile, reads those tiles. `WorldManager` stays the tile write.
- **Dialogue and diplomacy are their own domains.** `include/controllers/social/DialogueController.hpp` owns dialogue rows and the talk domain. Talk memory writes through `AIManager::applySocialInteraction`. `include/controllers/social/DiplomacyController.hpp` owns the read-only diplomacy panel. Slice 80 treaties write through `include/ai/Treaty.hpp`. There is no `include/world/Dialogue.hpp`.
- **Death stays dead.** A replacement settler gets a new Slice 13 id. `include/controllers/world/LootController.hpp` owns the loot domain. Slice 57 lands that domain before Slice 62 prey meat. EDM moves a dead NPC inventory into the corpse container on the death commit, before `freeSlot`. `include/controllers/world/Corpse.hpp` is the named corpse-row file on the loot domain. The death commit reads those rows and does not include `LootController` or `Corpse.hpp`. `include/controllers/world/PreyMeat.hpp` drops a named meat row on a prey death. `InventoryController` loots that container and picks up the drop. A corpse is not a resurrection and not a second death record. A corpse is an entity container, not a world item.
- **Controllers are domains.** `GamePlayState` already owns `WeatherController`, `DayNightController`, `CombatController`, `HudController`, `InventoryController`, `HarvestController`, `ResourceRenderController`, and `SocialController`. A later domain uses those owners when the live contract already covers it. Trade, gifts, and theft stay on `SocialController`. Looting stays on `InventoryController`. Loot tables register to `LootController`. Fill at world or dungeon load reads those same authored loot rows. Minimap marks stay on `HudController`. Persistent gold and stock stay on `HudController`. Controllers live in `controllers/{combat,render,social,ui,world}`. `include/controllers/world/` is the world-controller level: live `HarvestController`, `WeatherController`, and `DayNightController`, then `FishingController`, `FarmingController`, `BuildingController`, `QuestController`, `LocksController`, `TamingController`, `LootController`, `InteriorController`, `DungeonController`, `CalendarController`, and `CaravanController`. `controllers/social/` is people domains: `SocialController`, then `DialogueController`, `DiplomacyController`, `RestockController`, and `MarketController`. `controllers/ui/` is panel and item domains: `HudController`, `InventoryController`, then `CraftingController`, `SurvivalController`, and `SkillsController`. `controllers/combat/` is `CombatController`, then `AbilitiesController`. They read and write EDM facts through the domain logic. They do not write AI behavior, emotion, or a second inventory. Player-only progress stays an EDM fact: quests, skills, player hunger, player mana, and per-instance durability. Those domains do not get an `include/world/` module. A world module exists only for a world item: tiles, harvestables, settlements, or world load. Live durability sits on the shared `Item` template (`include/entities/resources/ItemResources.hpp:33-34`). Inventory slots store handle and quantity only (`include/managers/EntityDataTypes.hpp:527-529`). Slice 69 stores wear on the instance. `include/managers/AudioCues.hpp` binds events to `SoundManager`. It is not an event type.
- **Performance and DOD.** No per-frame allocations. Reuse member buffers: `reserve` when the size is known, `clear` keeps capacity. Occasional facts go in a `SparseSidecar` or a short-lived record. Every-frame fields stay on the hot line. Hot scans reuse the existing radius walk and published caches. Recipe and dialogue lookup is by id, not a string scan on the hot path. Save and load run on the main thread, outside the frame batch. A slice that changes AI, background simulation, harvest, events, or an EDM batch path runs the owning Debug bench at slice-complete and meets the Debug time bar in this file.
- **Motive order holds.** Shelter and season sit under scarcity. Hearing can start combat or flee. It does not add a motive above that order. A new weather, season, or sound adds a row on the existing table. Hearing policy lives in `include/ai/Hearing.hpp`. EDM stores the sound record.
- **Reserved stays reserved.** Slice 13 significance values above `1` stay unset until a later slice names one. A new world, including a dungeon or an interior, is another `worldId` on the existing load path. Slice 93 parks the current world so that load does not destroy the resident session. Park pushes a park record. Unpark pops it. An interior entered from a dungeon parks the dungeon; the overworld stays parked. A full replace clears the park stack. `WorldManager` parks `WorldData` and the populate registry. `HarvestRespawn` snapshots its own depleted timers and scarce cells. EDM keeps parked harvestables, NPCs, ground, and death records. `GamePlayState` parks the player position. `WorldManager` does not own respawn-timer, discovery, ground, or player-position policy. `include/controllers/world/DungeonController.hpp` owns dungeon rows and the enter/leave check. `include/controllers/world/InteriorController.hpp` owns interior rows and the enter/leave check. World load stays `WorldManager`. `GamePlayState` stays the play state and owns `pushState`, `LoadingState`, and `popState`. Controllers do not transition states.
- **One contract per fact.** Save tails, herd records, harvestable state, inventories, scores, death records, recipes, crop plots, building deltas, dialogue rows, quest rows, skill rows, loot tables, and `worldId` each have one owner. A later slice reads or extends that contract. It does not add a second copy. Domain play rows load with the controller in `enter()`. Authored rows that world load or an AI main-thread commit must read stay readable without that controller instance. Runtime progress stays in EDM.
- **The batches fit together.** Persistence lands first so later play has a session to return to. Simulation slices use the existing motive order, harm commit, and harvest path. Player slices use the existing domain controllers, plus the named domain controllers this batch adds. NPC production, NPC farming, NPC building, forage restock, NPC market, and caravan queue work for the same domain commits. `GamePlayState` drains those queues. Shared records stay open: Slice 27's world tail, Slice 30's save caller, Slice 41's ground tail, the crafting recipe registry, and the farming crop registry. Each `worldId` keeps its own tails. Slices 67–92 call those same owners.
- **Live data that stays a later row.** These live ids stay data until a later slice or recipe names them: `mysterious_artifact`, `spectral_arrows`, `cut_stone`, `enchanted_wood`, `crystal_essence`, `void_silk`, `enchanted_stone`, currencies other than gold, jewelry, `large` and `cityhall` cost rows, unused consume effects with no authored items, and NPC Mage ability AI. Harvest already yields the enchanted materials. Slice 52 recipe rows and Slice 56 cost rows may name them. Slice 61 already says a later currency adds a HUD read. Slice 72 leaves `mysterious_artifact` until a quest row names it. Slice 91 leaves NPC ability AI out of scope.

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

## Slice 27: Restore the saved world

Goal: A matching save loads the same map, harvestable state, and anonymous herds. `WorldManager::loadWorld` stops being a stub. A new game still generates. Tracked actors still restore by the Slice 13 id.

Current foundation:

- `WorldGenerationConfig` already carries `seed`. `loadNewWorld` generates tiles, settlements, and harvestables. `WorldManager::loadWorld` logs that saved worlds are not implemented.
- Tests restore discovery, standing, and tracked actors after `loadNewWorld` with `populate = false`. `LoadingState` always calls `loadNewWorld`. `loadNewWorld` with `populate = true` calls `clearDeadTrackedActors()` and populates on the load worker (`src/managers/WorldManager.cpp:172-174`).
- Harvestables regenerate full. Play clears depleted obstacle tiles through the Harvest handler. Respawn timers live on harvestable data. `HarvestRespawn` keeps the process-wide depleted list and scarce cells (`src/world/HarvestRespawn.cpp:38-39`). Anonymous wildlife regenerate. Slice 20 restore leaves `restoredHandles` as tracked actors only, then populate still fills anonymous animals (`src/world/WorldPopulation.cpp:179`, `:310-335`).
- Save version 5 stores player fields, discovery, faction standing, and tracked actors. `WorldManager::loadWorld` takes only `worldId` today (`include/managers/WorldManager.hpp:222`).
- The systems-integrator pass for the persist batch re-runs before design. The saved map at `.cursor/reports/slices-27-92-integrator.md` predates the Slice 25 wrap-up and does not cover Slice 93 park. Slice 31, Slice 50, Slice 93, and Slice 67 still re-run that pass if live owners changed.

Architecture notes:

- Uses: `WorldManager`, `WorldGenerationConfig`, `SaveGameManager`, `WorldResourceManager`, `WorldPopulation`, `HarvestRespawn`. No new manager and no new controller.
- New architecture: a versioned world tail on the existing slot, keyed by `worldId`. It stores the generation config, harvestable depletion, remaining respawn timers, scarce cells, and versioned anonymous herd records of kind, position, player-relation score, and reserved bytes. `loadWorld` regenerates from that config with `populate = false` and does not call `clearDeadTrackedActors()`. Design names the tail layout and may widen `loadWorld` to take the saved `WorldGenerationConfig`. The harvestable record is keyed so a later harvest type, including fishing, uses this same tail. Restore writes depletion on EDM, leaves the depleted obstacle tile clear through the existing harvest tile path, and restores remaining respawn time and scarce cells on `HarvestRespawn`. `WorldManager` does not own respawn-timer policy. Tile restore stays `WorldManager::restoreHarvestObstacle`. Restore does not call `HarvestCommit::commit`. The herd record is the live anonymous population: later births append to it, and later deaths drop from it. Slice 34, Slice 42, and Slice 44 write cooldown, quiet timer, and age into those reserved bytes or a later herd tail. A later building tile delta, a later farming planted plot, and a later founded settlement append to this same world block.
- A herd animal that died is absent from the herd block. Populate does not mint an `ActorIdentity` for an anonymous record. The saved score is the Slice 15 score. Load does not re-seed a saved anonymous score. A matching load restores those herds, then populate skips anonymous animal generation. An older slot with no world block still generates them.
- A `worldId` mismatch drops the world block and generates fresh. An older slot with no world block still loads the player, discovery, standing, and actors onto a generated world. Each `worldId` keeps its own world block.
- Restore stays on the main thread, before populate. Populate then runs with the restored handles. No per-frame allocation. Herd restore reuses the populate handle buffer.
- Out of scope: inventories, clocks, the production save caller, player-built tiles.

Checklist:

- [x] Integrator pass saved before design
- [x] Design: world-tail layout, `loadWorld` with `populate = false`, harvestable tile restore, `HarvestRespawn` timer and scarce-cell restore, and the versioned herd record
- [x] A matching save regenerates the same seed and restores harvestable depletion, tiles, respawn timers, and scarce cells
- [x] Anonymous herds return as kind, position, and score, with no new id
- [x] A matching load does not spawn a second anonymous herd
- [x] A dead herd animal stays gone
- [x] An older slot without the world block still loads and still generates anonymous animals
- [x] Owning docs updated (`docs/managers/WorldManager.md`, `docs/managers/SaveGameManager.md`, `docs/world/WorldPopulation.md`, `docs/managers/WorldResourceManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Save, deplete a node, load: that node stays depleted, its tile stays clear, its remaining respawn time returns, and a scarce cell that was marked stays marked
- [x] An anonymous deer returns at the saved position, with the saved score, is still anonymous, and is not duplicated by populate
- [x] Load does not clear Slice 25 dead tracked ids
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `save_manager_tests`, `world_manager_tests`, `world_population_tests`, `world_resource_manager_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Version-6 world tail, `loadWorld` with `populate = false`, harvest and herd restore. Committed as `30802d2c`.

## Slice 28: Inventories

Goal: The player inventory and each tracked actor inventory return in the same slot. A merchant keeps the stock that trade and forage left.

Current foundation:

- Inventories live in EDM. Slice 20 saves tracked actors and does not save inventories.
- Merchants start from class `startingItems`. Forage and trade mutate that inventory.

Architecture notes:

- Uses: EDM inventory storage, `SaveGameManager`. No new controller.
- New architecture: a versioned inventory tail keyed by player and by Slice 13 id. Slot order is the saved order. Anonymous creatures do not save an inventory.
- Restore writes EDM on the main thread after the actor exists. The save path reuses one capture buffer.
- An older slot without the tail still loads. Starting items apply only when no saved inventory exists.
- Out of scope: equipment slots, stamina, hotbar selection, ground items.

Checklist:

- [x] Design: inventory-tail layout and the restore order
- [x] Player inventory returns with the same slots
- [x] A tracked merchant returns with the saved stock
- [x] An older slot still loads and seeds starting items
- [x] Owning docs updated (`docs/managers/SaveGameManager.md`, `docs/managers/EntityDataManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Trade away a merchant stack, save, load: that stack stays gone
- [x] The player pack returns the saved items
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `save_manager_tests`, `entity_data_manager_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Version-7 inventory tail, ordered EDM replace, capture and restore. Committed as `765e7ef7`.

## Slice 29: Clocks, health, and stance

Goal: Game time, weather, season, tracked health, and the faction stance table return with the slot. An off-screen fight does not reset on load.

Current foundation:

- `GameTimeManager` owns hour, calendar, season, temperature, and weather rolls. It does not store current weather. Current weather is `AIManager::m_lastWeatherType` from the persistent Weather handler (`src/managers/AIManager.cpp:292-301`). `WeatherController` is a state-scoped view and starts at Clear on every `enter()`.
- Tracked actor records store position, relation, need, and the dead bit. They do not store health. The player slot writes position, texture, state, and level. `playerHealth` is reserved metadata and is not written (`include/managers/SaveGameManager.hpp:73`, `docs/managers/SaveGameManager.md:170`).
- Slice 21 recovery clocks and the 16×16 stance cells die with the process. Quiet timers use `getTotalGameTimeSeconds()`. Wildlife scores already save on the actor record.

Architecture notes:

- Uses: `GameTimeManager`, EDM health, `AIManager` stance table and current weather, `SaveGameManager`. No new controller.
- New architecture: a versioned session tail for hour, day, total game seconds, season, and current weather; player health; health on the tracked actor record or a reserved field beside it; a stance tail for the 16×16 cells and quiet timers. Design names the layout. Recovery still belongs to `AIManager`. Restore writes clocks through `setGameHour` / `setGameDay`, writes the AI weather fact, and re-emits Weather so particles and the snapshot match. Live `WeatherController` writes its view only from a WeatherCheck Time event (`src/controllers/world/WeatherController.cpp:47-52`). It does not subscribe to Weather. The status bar and ambient particles read that view (`src/gameStates/GamePlayState.cpp:340`, `:1040`). Restore therefore also writes the `WeatherController` view after `GamePlayState::enter()` creates it. Re-emitting Weather alone leaves that view at Clear.
- Restore runs on the main thread. Defaults apply when a tail is absent.
- Out of scope: memory, emotions, inventories, the production save caller.

Checklist:

- [x] Design: session tail, player health, tracked health field, weather restore, and stance tail
- [x] Time, weather, season, and total game seconds return
- [x] After enter, the `WeatherController` view matches the saved weather. Tests write the view after constructing `WeatherController`. `GamePlayState::enter()` still starts that view at Clear.
- [x] A wounded player returns with the saved health
- [x] A wounded tracked actor returns with the saved health
- [x] A Hostile stance cell and its quiet timer return
- [x] An older slot still loads
- [x] Owning docs updated (`docs/managers/SaveGameManager.md`, `docs/managers/GameTimeManager.md`, `docs/ai/AIManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Save at night in rain, load: the clock and weather match
- [x] A player saved at half health returns at that health
- [x] A wolf saved at half health returns at that health
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `save_manager_tests`, `game_time_manager_tests`, `ai_manager_edm_integration_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Version-8 session, health, and stance tails, clock/weather/health/stance restore. Committed as `b440eee7`.

## Slice 30: Save and load in play

Goal: Play can save and load the current slot. A load uses the Slice 27 world path and the restore order the tests already follow.

Current foundation:

- `SaveGameManager` can write and read the slot. No production caller uses the blob overloads.
- `PauseState` has Resume, Settings, and Main Menu. Pause is an overlay. `LoadingState` always calls `loadNewWorld`.
- `docs/world/WorldPopulation.md` records the matching test restore order: 7-arg load, `loadWorld` with `populate = false`, restore discovery, harvest, tracked actors, tracked inventories, and herds, populate with restored handles and `matchingWorldRestore = true`, create the player, `initializeInventory`, restore the player pack, restore standing. An older slot still uses `matchingWorldRestore = false`.
- `GamePlayState::enter()` always builds a new player at the first settlement and always spawns the starter chest (`src/gameStates/GamePlayState.cpp:90-104`).

Architecture notes:

- Uses: `PauseState`, `LoadingState`, `SaveGameManager`, `WorldManager::loadWorld`. No new controller. Pause chrome stays on the state.
- New architecture: none beyond the save and load actions on the existing pause and load flow. Design names the caller order: save captures every live tail the current slot version knows; load exits play, unloads, enters `LoadingState`, calls `loadWorld` with `populate = false`, restores discovery, tracked actors, tracked inventories, clocks, and tracked health, then populates with the restored handles. `GamePlayState::enter()` still builds a new `Player`, calls `initializeInventory()` with a fresh pack (`src/entities/Player.cpp:454-477`), adds a `WeatherController` that starts at Clear, and creates a fresh HUD. `AIManager::prepareForStateTransition()` also resets current weather to Clear (`src/managers/AIManager.cpp:453`). After that enter, restore writes the saved player pack, place, Slice 29 health, faction standing, and weather. Standing restore requires a live player handle (`src/managers/AIManager.cpp:1836-1850`). Weather restore writes the AI weather fact, re-emits Weather so particles and the snapshot match, and writes the `WeatherController` view. That controller does not subscribe to Weather (`src/controllers/world/WeatherController.cpp:18-52`). Slice 40 later restores hotbar state after HUD create. Slice 41 later skips the starter chest when the ground tail restored one. A later persist slice extends this same caller. It does not add a second save action. This slice's load stays a full replace: it unloads the current world and rebuilds play through `GamePlayState::enter()`. Slice 93 later extends this same caller so a save while a nested world is current captures the current `worldId` and every parked `worldId`. Load of that slot restores the parked stack, then the current world. Pause while a nested world is current still overlays play.
- Capture reuses member buffers. It does not allocate each frame. Save runs on the main thread while play is paused. A new game still generates and keeps the time seed (`src/gameStates/GamePlayState.cpp:248-256`).
- Out of scope: autosave policy beyond the named pause action, a second save manager.

Checklist:

- [x] Design: pause actions and the production restore order, including `populate = false`, populate after restore, and the post-enter restore of player pack, place, health, standing, and weather
- [x] Pause can save the live slot
- [x] Load restores the same world, actors, inventories, clocks, and player health
- [x] Load does not leave the player at the first-settlement spawn or with the fresh starter pack
- [x] Load restores faction standing and weather after `GamePlayState::enter()`
- [x] A new game still generates
- [x] Owning docs updated (`docs/gameStates/PauseState.md`, `docs/gameStates/LoadingState.md`, `docs/gameStates/GamePlayState.md`, `docs/world/WorldPopulation.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Save from pause, leave, load: the player returns to the saved place, saved health, saved pack, saved standing, and saved weather on the saved map
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `save_manager_tests`, `loading_state_tests`, `world_population_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Complete. Pause Save and Pause/Main Menu Load restore slot 1 through the Slice 27 world path. Committed as `f2b407ba`.

## Slice 31: Weather shelter

Goal: Storm and snow send scheduled roles toward buildings. Combat, hunger, and scarcity still outrank shelter.

Current foundation:

- Slice 23 stores a time-period home bias. Weather is not a column.
- Slice 4 scales detection, speed, and caution. Buildings exist as `BUILDING` tiles.
- The coarse step moves in a straight line and does not path.
- The systems-integrator pass for the simulation batch re-runs before this slice. The persist map does not cover Slice 93 park.

Architecture notes:

- Uses: `RoleSchedule`, `EnvironmentSnapshot` period, published settlement centers, Active pathing. No new controller.
- New architecture: `RoleSchedule` owns a weather column on the existing schedule table. A missing column means no change. A new weather type adds a row. The near band may path to a `BUILDING` tile. The coarse step aims at the published settlement and does not path. Any `BUILDING` tile counts, including a later player-built tile. This slice does not place buildings.
- Shelter is the schedule bias. It stays under scarcity in the motive order.
- The coarse publish copies the weather column and the live weather value once per update. `EnvironmentSnapshot` has no weather field today (`include/ai/EnvironmentModifiers.hpp:17-22`). Workers do not query `GameTimeManager`. Design names how the weather column becomes a `BUILDING` destination.
- Hot path: Debug `ai_scaling_benchmark` and `background_simulation_manager_benchmark`.
- Out of scope: a new behavior type, player building.

Checklist:

- [x] Integrator pass saved before design
- [x] Design: `RoleSchedule` weather column and the near-band versus coarse destination
- [x] A scheduled NPC seeks shelter in storm and ignores weather when the column is missing
- [x] Hunger still preempts shelter
- [x] The coarse step does not request a path
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Advancing weather moves a scheduled NPC and leaves an unscheduled NPC unchanged
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`
- [x] Debug benches meet the hot-path bar
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Stormy and Snowy send scheduled Idle/Wander NPCs toward cover; hunger and scarcity still outrank shelter. Committed as `35e1c4e1`.

## Slice 32: Seasonal herds

Goal: Season moves herd wander and home. Pups keep following.

Current foundation:

- `GameTimeManager` already exposes season. `EnvironmentSnapshot` carries detection, speed, caution, and period. It does not carry season.
- Kin follow binds pups to Adults and Alphas.

Architecture notes:

- Uses: `GameTimeManager` season, the existing coarse and Active home targets, `KinFollow`. No new controller.
- New architecture: season rows live on `res/data/animal_roles.json`. `include/ai/SeasonHerd.hpp` owns herd home and wander bias. Public names stay in `Behaviors::`. A missing row means no change. A later season effect adds a row. `EnvironmentSnapshot` stays the detection, speed, and caution publish. Season is read on the main-thread publish, not by workers from `GameTimeManager`.
- Hot path: Debug benches named in Slice 31.
- Out of scope: breeding, harvest respawn.

Checklist:

- [x] Design: `SeasonHerd`, the animal-role season row, and the publish that workers read
- [x] A herd with a season row changes home or wander when the season changes
- [x] A kind with no row does not change
- [x] Pups still follow
- [x] Owning docs updated (`docs/ai/SeasonHerd.md`, `docs/ai/BehaviorModes.md`, `docs/managers/GameTimeManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Changing season moves a herd that has a row
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `background_simulation_manager_tests`
- [x] Debug benches meet the hot-path bar
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Season moves Adult and Alpha herd home through SeasonHerd; pups keep following. Committed as `84850234`.

## Slice 33: Season and regrowth

Goal: Season scales harvest respawn. Slice 22 reads that same reserve.

Current foundation:

- `HarvestRespawn` refills depleted nodes. Slice 22 marks a cell scarce from the live reserve.
- Season does not change respawn time.

Architecture notes:

- Uses: `HarvestRespawn`, `WorldResourceManager`, the scarcity record. No new controller.
- New architecture: `HarvestRespawn` owns a season scale on the existing respawn data. A missing scale means `1`. Winter is a row, not a special case in the respawn loop. A later harvest type, including fishing, uses this same scale. Slice 65 crop growth reads this same scale. `HarvestRespawn` does not refill a crop plot. `WorldManager` does not own respawn-timer policy.
- Respawn stays on the main-thread `WorldResourceManager::update`. No per-frame allocation.
- Hot path: harvest and scarcity already sit on the world resource path. Slice-complete runs `world_resource_manager_tests` and the owning Debug benches.
- Out of scope: new harvest types, fishing.

Checklist:

- [x] Design: `HarvestRespawn` season scale and the missing-row default
- [x] A season row changes respawn time
- [x] A missing row keeps the current respawn
- [x] Scarcity clears when the scaled respawn refills the reserve
- [x] Owning docs updated (`docs/managers/WorldResourceManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] The same depleted node refills sooner in one season than in another when the rows differ
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `world_resource_manager_tests`
- [x] Debug benches meet the hot-path bar
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. HarvestRespawn scales refill by season; Summer refills sooner than Winter. Committed as `7c8e39ea`.

## Slice 39: Coarse forage shed

Goal: Confirm that a far forager whose pack is full already uses the same Material shed as the near band. Close any remaining gap that test finds.

Current foundation:

- Slice 10 sheds Material on an Active harvest miss.
- Coarse forage already enqueues harvest (`src/ai/behaviors/ForageBehavior.cpp:627`). `BackgroundSimulationManager` already calls `commitQueuedHarvests` after the coarse join (`src/managers/BackgroundSimulationManager.cpp:489`). That commit already calls `Behaviors::consumeForHarvest` (`src/managers/AIManager.cpp:2583-2584`).

Architecture notes:

- Uses: `Behaviors::consumeForHarvest`, `AIManager::commitQueuedHarvests`. No new controller and no second shed policy.
- New architecture: none unless the live tests find a remaining gap. Slice 35 restock reads this same commit.
- The shed reuses `m_consumptionChanges`. Workers do not shed.
- Hot path: Debug benches.
- Out of scope: merchant restock, crafting.
- Scheduled after Slice 33 and before Slice 34. The section number stays 39.

Checklist:

- [x] Design: re-read the live coarse shed path and name any remaining gap
- [x] A full far forager sheds and completes a later forage
- [x] The near-band shed is unchanged
- [x] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/managers/BackgroundSimulationManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] A far forager with a full Material pack sheds and harvests
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, `background_simulation_manager_tests`
- [x] Debug benches meet the hot-path bar
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Far tracked Hibernated full-pack forage uses the existing `commitQueuedHarvests` shed. Committed as `911a2d1a`.

## Slice 34: Breeding

Goal: A fed adult pair can produce a pup inside the 256 cap. Kin follow binds the pup.

Current foundation:

- Populate spawns Adult animals only. Pups exist as a role. Slice 24 binds Follow.
- The world cap is 256. Predators have hunger. Non-predator animals do not.

Architecture notes:

- Uses: `WorldPopulation` spawn path, `createAnimal`, `KinFollow`. No new controller and no new manager. Need is seeded for civilians, predators, and `hunts` monsters. Herd deer are non-predators and have no need sidecar.
- New architecture: `include/ai/Breeding.hpp` owns the breeding row and the birth commit: eligible roles, fed check, cooldown, pup role, and an optional season mask. Public names stay in `Behaviors::`. A missing row means no birth. A missing season mask means any season. Slice 32's season publish is the season this mask reads. Design names the fed check without seeding need onto every animal and without special-casing a species name. The birth call is the existing factory. A tracked parent writes a tracked pup. An anonymous herd pup stays anonymous and appends to the Slice 27 herd record. `WorldPopulation` calls `Breeding`. It does not copy the eligibility rules.
- Birth runs on the main thread, not in the AI worker batch. The cooldown lives on a sparse record, not on hot data. Save writes that cooldown on the parent actor or on the Slice 27 herd record reserved bytes.
- The 256 cap refuses a birth the same way populate refuses a spawn.
- Hot path: Debug benches. Birth itself is not a per-frame scan of every pair; design names the cadence.
- Out of scope: aging, humanoid birth, a new behavior type.

Checklist:

- [x] Design: `Breeding`, breeding row, cadence, and tracked versus anonymous pup
- [x] A fed eligible pair can produce a pup
- [x] A species with no row does not breed
- [x] The cap refuses a birth
- [x] Owning docs updated (`docs/ai/Breeding.md`, `docs/world/WorldPopulation.md`, `docs/ai/BehaviorModes.md`)
- [x] Tests updated in the same change
- [x] Birth creates the authored `pupsPerBirth` count
- [x] Species loader rejects or clamps a non-finite or out-of-range breeding number
- [x] World population fixture deletes only Slice 34 files a test writes

Acceptance checks:

- [x] A pup appears and binds to a nearby Adult or Alpha
- [x] Save and load keep that pup, and an anonymous pup stays on the herd record
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `world_population_tests`, `behavior_functionality_tests`, `save_manager_tests`
- [x] Debug benches meet the hot-path bar
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Breeding owns the birth row; WorldPopulation ticks birth on the main thread; KinFollow binds the pup. Committed as `ec798ac0`.

## Slice 35: Merchant restock

Goal: Village forage refills merchant stock through the existing inventory. Trade still reads that inventory.

Current foundation:

- Merchants forage on a leash and shed Material when the pack is full. Gold is not spent or credited by the shed.
- `SocialController` trades from the merchant EDM inventory.

Architecture notes:

- Uses: merchant inventory, forage yield, `SocialController`. No new manager and no shop ledger. `SocialController` stays player merchant trade.
- New architecture: `include/controllers/social/RestockController.hpp` owns restock logic and the restock registry, in the same bucket as `SocialController`. A restock row names which harvested handles a merchant accepts, and the stock ceiling. A missing row means no restock. Transfer is an inventory move on the main thread after harvest, fishing, or farming commit. The forage commit is `AIManager::commitQueuedHarvests`. That main-thread path queues the restock. The next `GamePlayState::update` runs `RestockController`. Player fishing and farming commits queue the same restock after the yield lands. A later good, including a fish, a crop yield, a crafted handle, or a Slice 63 production output, adds a row. `SocialController` still reads the live merchant inventory. Managers do not include `RestockController`. `GamePlayState` adds `RestockController` in `enter()`.
- Restock does not run on a worker. It reuses the harvest commit path, including the Slice 39 coarse shed. A far villager and a near villager restock the same way.
- Hot path: restock sits on the harvest commit path. Slice-complete runs the owning Debug benches.
- Out of scope: price UI, economy HUD, NPC-to-NPC trade.

Checklist:

- [x] Design: `RestockController` in `controllers/social/`, restock row, and the commit that moves the yield
- [x] A merchant below the ceiling receives village forage of an accepted handle
- [x] A merchant with no row does not restock
- [x] Trade still reads the live inventory
- [x] `GamePlayState` adds `RestockController` in `enter()`
- [x] Owning docs updated (`docs/controllers/RestockController.md`, `docs/controllers/SocialController.md`, `docs/ai/BehaviorModes.md`, `docs/gameStates/GamePlayState.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] After a villager forages an accepted good, the merchant stock rises
- [x] A far villager whose pack was full still restocks after the Slice 39 shed
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `behavior_functionality_tests`, restock controller tests, `social_controller_tests`
- [x] Debug benches meet the hot-path bar
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. RestockController owns the village_merchant row; harvest commit queues the landed yield; the next play update moves accepted stock. Committed as `717e8a5e`.

## Slice 36: Tracked memory

Goal: A tracked humanoid's memory and emotions return, so gifts, theft, and witnessed harm survive a load. Relationship stays the value derived from that memory.

Current foundation:

- `NPCMemoryData` stores emotions and interaction memories. `Behaviors::getRelationshipLevel` derives relationship from them.
- Slice 20 does not save memory. Wildlife keep the per-creature score.

Architecture notes:

- Uses: EDM memory, `SaveGameManager`, the Slice 13 id. No new controller.
- New architecture: a versioned memory tail for tracked humanoids. Wildlife do not write this tail. Design names which memory fields persist. A later memory field appends to the tail.
- Restore runs on the main thread after the actor exists. Capture reuses one buffer.
- Out of scope: dialogue, a second relationship score.

Checklist:

- [x] Design: memory-tail layout
- [x] A gift survives save and load
- [x] Wildlife scores still restore from the actor record
- [x] An older slot still loads
- [x] Owning docs updated (`docs/ai/NPCMemory.md`, `docs/managers/SaveGameManager.md`)
- [x] Tests updated in the same change

Acceptance checks:

- [x] Gift a named villager, save, load: that memory is present
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `save_manager_tests`, `npc_memory_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit

Status: Complete. Version-10 memory tail restores tracked humanoid facts after the live player exists; relationship stays derived. Committed as `ff852c8e`.

## Slice 37: Minimap marks

Goal: Tracked individuals show on the existing minimap.

Current foundation:

- `HudController` owns the minimap: discovery cells, player marker, settlement dots.
- Slice 13 `ActorIdentity` is the individual record. Slice 8 left NPC dots out of scope.

Architecture notes:

- Uses: `HudController`, `ActorIdentity`, discovery. No new controller.
- New architecture: a mark pool on the existing minimap, sized to the tracked cap. Anonymous creatures do not mark. A later mark kind adds a row, not a second minimap.
- Marks update on the existing `applyMinimap` path. No per-frame allocation. Unchanged marks skip UI writes.
- Out of scope: click-to-ping, zoom, anonymous herd dots.

Checklist:

- [x] Design: mark pool and who is drawn
- [x] A tracked villager in a discovered cell shows a mark
- [x] An anonymous deer does not
- [x] Pause still hides the minimap
- [x] Owning docs updated (`docs/ui/Minimap.md`, `docs/controllers/HudController.md`)
- [x] Tests updated in the same change
- [x] Second resume in `TestMinimapWidgetsAndPauseVisibility` re-checks unused marks
- [x] `HudController.hpp` class comment names the mark pool

Acceptance checks:

- [x] The mark follows a tracked actor and stays off an anonymous one
- [x] `ninja -C build` passes
- [x] Targeted Boost.Test: `hud_controller_tests`
- [x] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive visual confirmation in `VoidLight_Template`

Status: Complete. HudController draws tracked individuals on the existing minimap; anonymous creatures stay unmarked. Committed as `0cbb77bc`. Interactive visual confirmation remains.

## Slice 38: Guards and death facts

Goal: A nearby guard can raise the existing alert from a fresh death record.

Current foundation:

- Slice 25 stores a short-lived death record. Guards already raise `RAISE_ALERT` through the existing help scan.
- The record is not an entity and not a harvestable.

Architecture notes:

- Uses: death records, Guard alert, `scanAlliedInRadius`. No new controller.
- New architecture: the existing Guard alert path reads a fresh death record in the existing alert radius. The record stays the fact. A missing guard role means no alert. The scan reuses the published radius walk and does not allocate. This slice does not add a second alert path.
- Hot path: Debug benches.
- Out of scope: corpse loot, a carcass mesh.

Checklist:

- [ ] Design: the Guard alert read of the death record and the alert write
- [ ] A guard near a fresh death raises the existing alert
- [ ] An expired record does not
- [ ] Owning docs updated (`docs/ai/BehaviorModes.md`, `docs/managers/EntityDataManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Kill a villager beside a guard: that guard alerts
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 40: Equipment, stamina, and hotbar

Goal: Equipped slots, player stamina, and the selected hotbar slot return with the slot.

Current foundation:

- Equipment lives on the character. `InventoryController` displays gear. `HudController` owns the nine hotbar assignments and the selected index (`include/controllers/ui/HudController.hpp:75`, `:125-126`).
- Slice 28 saves inventories and does not save equipment, stamina, or hotbar assignments.
- Slice 29 saves player health. The live player slot stores position. `GamePlayState::enter()` rebuilds a fresh HUD.

Architecture notes:

- Uses: EDM equipment, player stamina, `HudController` hotbar, `SaveGameManager`. No new controller.
- New architecture: a versioned gear tail. Equipment is stored by slot name and item handle. A later slot name adds a row. Restore equips through the existing equip path. The same tail stores the nine hotbar handles and the selected index. Restore writes those after HUD create.
- Out of scope: crafting, corpse loot, per-instance durability.

Checklist:

- [ ] Design: gear-tail layout, including hotbar assignments
- [ ] Equipped items return equipped
- [ ] Stamina, hotbar assignments, and hotbar selection return
- [ ] An older slot still loads
- [ ] Owning docs updated (`docs/managers/SaveGameManager.md`, `docs/controllers/InventoryController.md`, `docs/controllers/HudController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Equip a sword, save, load: the sword is still equipped
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `save_manager_tests`, `inventory_controller_tests`, `hud_controller_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 41: Ground items and containers

Goal: Dropped harvest and the starter chest return with their contents. A load does not refill the chest.

Current foundation:

- `HarvestController` can drop a yield. `GamePlayState` spawns a starter chest on enter.
- `InventoryController` already opens a container. The save does not store dropped items or containers.

Architecture notes:

- Uses: EDM dropped items and containers, `WorldResourceManager` spatial index, `InventoryController`, `SaveGameManager`. No new controller.
- New architecture: a versioned ground tail keyed by `worldId`: dropped items and containers with inventory contents and looted flags. Restore recreates them through the existing create paths. `GamePlayState` skips the starter chest when the tail already restored one. Later `FishingController` and `FarmingController` use that same dropped-item path. Slice 93 later parks ground with the parked `worldId` and restores it on unpark.
- Capture reuses one buffer. Spatial registration stays on the existing world index.
- Out of scope: corpse containers.

Checklist:

- [ ] Design: ground-tail layout and the starter-chest skip
- [ ] A dropped item returns
- [ ] A looted chest returns looted
- [ ] An older slot still spawns the starter chest
- [ ] Owning docs updated (`docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`, `docs/controllers/InventoryController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Loot the starter chest, save, load: the chest stays empty
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `save_manager_tests`, `inventory_controller_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 42: Wildlife score recovery

Goal: A creature score steps back toward its kind seed after quiet.

Current foundation:

- Slice 15 seeds the score. Incidents and witnesses move it. Nothing steps it back.
- Slice 21 recovers NPC-versus-NPC stance cells. It does not write wildlife scores.

Architecture notes:

- Uses: `PlayerCreatureRelation`, kind seed, `AIManager` main-thread tick. No new controller.
- New architecture: `AIManager` owns wildlife score recovery, beside stance recovery. A quiet interval and step live on that owner. Data holds the interval. A missing interval means no recovery. The tick walks the creature-score sidecar. It does not scan every entity, and it does not allocate. Save writes the quiet timer with the score: tracked scores stay on the actor record, anonymous scores stay on the Slice 27 herd record.
- Humanoid faction standing stays unchanged. Witness writes from Slice 17 still move the same score this slice recovers.
- Hot path: Debug `ai_scaling_benchmark`.
- Out of scope: Allied behavior, diplomacy UI.

Checklist:

- [ ] Design: interval, step, and the seed target
- [ ] A Hostile wolf steps toward its seed after quiet
- [ ] A fresh incident restarts the quiet timer
- [ ] Faction standing does not move
- [ ] Owning docs updated (`docs/ai/AIManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] After the quiet interval, that wolf is no longer Hostile if the step crosses the threshold
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `ai_manager_edm_integration_tests`
- [ ] Debug `ai_scaling_benchmark` meets the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 43: Allied wildlife

Goal: Pin that a score at Allied or above does not treat the player as a threat. Close any remaining player-threat path that still does. The creature still uses its own hunger, flee, and home role.

Current foundation:

- Relation is derived from the score: Hostile at or below `-50`, Allied at or above `+50`.
- `hostileTowardPlayer` is published only for Hostile (`src/managers/AIManager.cpp:2246`, `:3233`). Collision already follows Hostile only. Neutral and Allied already skip player Attack. Allied has no behavior of its own.

Architecture notes:

- Uses: the creature score, `hostileTowardPlayer`, existing flee and hunt. No companion controller.
- New architecture: none unless a live player-threat test still treats Allied as hostile. A later Allied behavior adds a row on this same relation. It does not add a pet flag.
- Workers keep reading the published hostile bit. The publish already walks the score sidecar.
- Hot path: Debug benches.
- Out of scope: Follow of the player, taming UI.

Checklist:

- [ ] Design: re-read every player-threat test and name any remaining Allied gap
- [ ] An Allied deer does not Attack the player
- [ ] A Neutral deer still flees when harmed
- [ ] Hunger and home role still run
- [ ] Owning docs updated (`docs/ai/AIManager.md`, `docs/ai/BehaviorModes.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Gift a deer to Allied: it does not treat the player as a threat
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `ai_manager_edm_integration_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 44: Pups become Adults

Goal: After a data age, a Pup becomes Adult and kin follow turns off. Alpha stays the authored role.

Current foundation:

- Pup, Adult, and Alpha are animal roles. Kin follow requires the Pup Follow role.
- Nothing ages a pup.

Architecture notes:

- Uses: animal role data, `assignBehavior`, `KinFollow`. No new controller and no new manager.
- New architecture: `include/ai/Aging.hpp` owns the age row and the role change: duration and the Adult role id. Public names stay in `Behaviors::`. A missing row means no aging. Age lives on a sparse record. The role change runs on the main thread through the existing assign path. A later life stage adds a row. Save writes age or birth time on the tracked actor record, or on the Slice 27 herd record for an anonymous pup. Load does not restart the age.
- Hot path: Debug benches. The age tick is not a per-frame walk of every animal unless design shows the cadence stays inside the bar.
- Out of scope: Alpha promotion, humanoid aging.

Checklist:

- [ ] Design: `Aging`, age row, and the role change
- [ ] A pup becomes Adult after the authored age
- [ ] Kin follow turns off
- [ ] A role with no age row stays
- [ ] Owning docs updated (`docs/ai/Aging.md`, `docs/ai/BehaviorModes.md`, `docs/world/WorldPopulation.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Advance time past the age: that pup is Adult and no longer follows
- [ ] Save mid-age, load, and finish the age: the pup does not restart as a newborn
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `world_population_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 45: Settlement recovery

Goal: A settlement that lost a merchant, guard, or villager can spawn a replacement after a quiet interval, inside the 256 cap. The dead id stays dead.

Current foundation:

- Populate fills settlement roles once. A dead tracked id is not restored.
- Slice 13 assigns a new id at creation.

Architecture notes:

- Uses: `WorldPopulation`, settlement records, `ActorIdentity`, death facts. No new controller and no new manager.
- New architecture: `include/world/SettlementRecovery.hpp` owns the recovery row and the replacement spawn: quiet interval and which roles refill. A missing row means no replacement. The spawn uses the existing populate helper and a new Slice 13 id. The 256 cap still holds. Save writes the quiet timer on the Slice 27 world tail.
- Recovery runs on the main thread. It does not resurrect the dead id. A replacement merchant starts from class `startingItems`. Slice 35 restock can refill that stock later.
- Out of scope: new settlements, dialogue.

Checklist:

- [ ] Design: `SettlementRecovery`, recovery row, and the spawn
- [ ] A missing villager is replaced after quiet
- [ ] The dead id does not return
- [ ] The cap refuses a replacement
- [ ] Owning docs updated (`docs/world/SettlementRecovery.md`, `docs/world/WorldPopulation.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Kill a villager, advance quiet time: a new villager id is present and the dead id is absent
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `world_population_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 46: Raid alert

Goal: A coarse hit inside a settlement raises the existing guard alert for nearby same-faction guards.

Current foundation:

- Slice 18 commits one coarse fight or flee. Guards already raise alert on the Active path.
- Slice 38 lets a guard read a death record.

Architecture notes:

- Uses: Slice 18 commit, Guard alert, settlement query. No new controller and no second combat path.
- New architecture: the coarse commit, when the victim is inside a settlement, calls the existing alert owner for nearby guards. The fight stays the Slice 18 commit.
- The alert runs on the main thread after the coarse joins. It reuses the allied scan.
- Hot path: Debug benches.
- Out of scope: formation combat, siege.

Checklist:

- [ ] Design: when the coarse commit raises alert
- [ ] A far raid alerts a nearby guard
- [ ] A wilderness hit does not use the settlement alert
- [ ] Owning docs updated (`docs/managers/BackgroundSimulationManager.md`, `docs/ai/BehaviorModes.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] A tracked monster hits a villager in the far band: a nearby guard alerts
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `background_simulation_manager_tests`, `behavior_functionality_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 47: Temperature

Goal: Cold and heat scale need growth and the shelter column. Detection, speed, and caution stay on the existing snapshot.

Current foundation:

- `GameTimeManager::getCurrentTemperature` feeds the HUD. AI does not read it.
- Slice 31 adds the weather shelter column. Need grows on the existing tick.

Architecture notes:

- Uses: `GameTimeManager` temperature, need tick, Slice 31 shelter. No new controller.
- New architecture: `include/ai/Temperature.hpp` owns the temperature band rows and the main-thread publish. Public names stay in `Behaviors::`. A band row scales need growth and can select the shelter column. `CreatureNeed` reads the published need scale. `RoleSchedule` reads the published shelter select. A missing row means scale `1`. Workers read the published value. `EnvironmentSnapshot` stays detection, speed, and caution.
- Hot path: Debug benches.
- Out of scope: a temperature HUD change, new weather types.

Checklist:

- [ ] Design: `Temperature`, band rows, need-scale publish, and shelter-select publish
- [ ] A cold band raises need growth or selects shelter when the row says so
- [ ] A missing row leaves need and shelter unchanged
- [ ] Owning docs updated (`docs/ai/Temperature.md`, `docs/ai/BehaviorModes.md`, `docs/managers/GameTimeManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] The same NPC grows need faster in a band whose row says so
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `game_time_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 48: Load after death

Goal: Game over can load the last save. Retry is no longer only a new run.

Current foundation:

- `GameOverState` unloads the world. Retry returns through Loading as a new run.
- Slice 30 adds the play save and load caller.

Architecture notes:

- Uses: `GameOverState`, `LoadingState`, the Slice 30 load path. No new controller.
- New architecture: a Load action on the existing game-over screen when a slot exists. It calls the same Slice 30 load path, including every tail that path already captures and the post-enter restore of player pack, place, health, standing, and weather. Retry stays a new run. This slice's load stays a full replace. After Slice 93, game over drops the park stack before that load or retry.
- Out of scope: autosave on death, resurrection.

Checklist:

- [ ] Design: game-over Load action
- [ ] Load returns to the last save
- [ ] Retry still starts a new run
- [ ] Owning docs updated (`docs/gameStates/GameOverState.md`, `docs/gameStates/LoadingState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Die after a save, Load: the saved session returns
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `loading_state_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 49: Hearing

Goal: Combat, harvest, and alarm write a short sound fact. Nearby creatures can react when vision is blocked.

Current foundation:

- Detection is vision, scaled by `EnvironmentSnapshot`. There is no hearing.
- Combat, harvest, and alert already emit events. Later fishing and farming commits use that same harvest event path when they deplete a node.

Architecture notes:

- Uses: existing events, the radius walk, combat and flee. No new controller and no new manager. `SoundManager` stays playback.
- New architecture: a short-lived sound record in EDM: kind, position, radius, time. A sound row sets radius and lifetime. A missing row means that event writes no sound. Hearing policy lives in `include/ai/Hearing.hpp`, public names in `Behaviors::`. Combat, harvest, alarm, a Slice 18 coarse hit, a Slice 46 raid, and a death can each have a row. Hearing can start combat or flee. It does not add a motive above the existing order. The record expires on a timer. The scan reuses the existing radius walk and does not allocate. `AIManager` publishes live sounds into the batch contract. Workers do not scan EDM as a second hearing path.
- Vision stays the detection path. Weather still scales vision.
- Hot path: Debug benches.
- Out of scope: audio playback, stealth UI.

Checklist:

- [ ] Design: sound record, rows, and `Hearing`
- [ ] A nearby creature reacts to a sound it cannot see
- [ ] An event with no sound row writes nothing
- [ ] The record expires
- [ ] Owning docs updated (`docs/ai/Hearing.md`, `docs/managers/EntityDataManager.md`, `docs/ai/BehaviorModes.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] A harvest behind an obstacle alerts a creature inside the hearing radius
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `entity_data_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 50: Dialogue

Goal: The player can talk to a tracked individual. The talk reads identity, memory, and relation.

Current foundation:

- `SocialController` owns trade, gifts, theft, and relationship flow. It notes a future conversation path. Live Interact is merchant trade, then container, then pickup, then wild harvest (`src/gameStates/GamePlayState.cpp:823-831`).
- `MemoryType::Interaction` already covers talk. `AIManager::SocialInteractionType` has `Greeting`, not Talk (`include/managers/AIManager.hpp:58-65`). `ActorIdentity` holds the id and name. Talk memory writes through `AIManager::applySocialInteraction`.
- The systems-integrator pass for this controller batch re-runs before this slice. The saved map at `.cursor/reports/slices-27-92-integrator.md` predates the Slice 25 wrap-up and does not cover Slice 93 park. The Branch/PR gate runs once before this batch.

Architecture notes:

- Uses: `ActorIdentity`, memory, relation, `AIManager::applySocialInteraction`. `SocialController` stays trade, gifts, and theft.
- New architecture: `include/controllers/social/DialogueController.hpp` owns dialogue rows and the talk domain, in the same bucket as `SocialController`. A missing row means no talk. A later line adds a row. A row may require a memory, a standing, a creature score, or a recent death or raid fact. The controller reads those facts and picks the line. It does not write emotion, behavior, EDM memory, or a second relation. After a successful talk it calls `AIManager::applySocialInteraction`. Design names the talk write type, including whether Greeting is that write. There is no `include/world/Dialogue.hpp`.
- Lookup is by id. Dialogue rows load with the controller in `enter()`. The session reuses one line buffer. `GamePlayState` adds `DialogueController` in `enter()`. `GamePlayState` Interact is the talk caller. Default order is merchant trade, then talk, then container, pickup, and harvest. Design may swap talk and trade only with a named reason.
- Out of scope: quests, a second relationship score.

Checklist:

- [ ] Integrator pass saved before design
- [ ] Design: `DialogueController` in `controllers/social/`, dialogue rows, the talk domain, and the Interact caller
- [ ] Talk to a tracked NPC with a row
- [ ] A creature with no row does not open talk
- [ ] Talk writes the existing memory interaction through `AIManager`
- [ ] `GamePlayState` Interact calls `DialogueController`
- [ ] `GamePlayState` adds `DialogueController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/DialogueController.md`, `docs/controllers/SocialController.md`, `docs/ai/NPCMemory.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Talk to a named villager: the line shows and memory records talk
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: dialogue controller tests, `npc_memory_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 51: Fishing

Goal: Water can yield a catch. Fishing is its own domain.

Current foundation:

- `HarvestType::Fishing` has a duration. `HarvestConfig` maps `fish`, `salmon`, `trout`, and `carp` to that type.
- Those items do not exist in `res/data`. `WorldHarvestInit` skips water tiles. `HarvestController::findNearestHarvestable` takes the nearest live harvestable and does not filter by type. The AI harvestable snapshot stores position, handle, and `staticIndex` (`include/ai/BehaviorExecutors.hpp:50-54`).

Architecture notes:

- Uses: `HarvestCommit`, `WorldHarvestInit`, `WorldResourceManager`. `HarvestController` stays wild harvest.
- New architecture: `include/controllers/world/FishingController.hpp` owns fishing logic and the catch registry. This slice authors the `fish`, `salmon`, `trout`, and `carp` item rows. A new catch adds a row. Tool requirements, if authored, are a row on that registry. Water nodes may deplete through `HarvestCommit`. `HarvestController` skips `HarvestType::Fishing` nodes. The AI harvestable snapshot and `commitQueuedHarvests` skip those same fishing nodes.
- `WorldHarvestInit` reads the same authored catch rows and spawns water nodes at load. That spawn does not require `FishingController` to exist yet. Respawn uses Slice 33. Depletion saves on the Slice 27 harvestable tail. `GamePlayState` adds `FishingController` in `enter()`. `GamePlayState` Interact calls `FishingController` after pickup and before wild harvest.
- A catch can be a Slice 53 cook input and a Slice 35 restock handle when those rows name it.
- Hot path: water spawn and fishing depletion sit on the harvest path. Slice-complete runs the owning Debug benches.
- Out of scope: cooking, a new harvest manager.

Checklist:

- [ ] Design: `FishingController` in `controllers/world/`, catch item rows, water spawn, and the forage skip
- [ ] A water harvestable can be fished
- [ ] The catch enters inventory
- [ ] `HarvestController` skips a fishing node
- [ ] Forage does not take a fishing node through wild harvest
- [ ] `GamePlayState` Interact calls `FishingController`
- [ ] `GamePlayState` adds `FishingController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/FishingController.md`, `docs/controllers/HarvestController.md`, `docs/managers/WorldManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Fish a water node: the catch is in the player inventory
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: fishing controller tests, `harvest_controller_tests`, `world_resource_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 52: Crafting

Goal: A recipe consumes inventory materials and produces an item.

Current foundation:

- `Player::canCraft` and `craftItem` always return false. Crafting components and wood already exist.
- No recipe table exists. `InventoryController` owns the pack UI.

Architecture notes:

- Uses: EDM inventory, `InventoryController` for the pack, `ResourceTemplateManager` item handles. No new manager.
- New architecture: `include/controllers/ui/CraftingController.hpp` owns crafting logic and the recipe registry. A recipe row names inputs, output, and category `craft`. A later recipe adds a row. Lookup is by recipe id. Recipe rows load with the controller after `ResourceTemplateManager`. The craft commit writes EDM inventory. The controller does not store stock and does not tick each frame.
- `Player::canCraft` and `craftItem` are removed. They do not stay as a second craft path.
- Craft runs on the main thread. It does not allocate per frame.
- Slice 63 `include/ai/Production.hpp` queues a recipe id. The next `GamePlayState::update` runs this same crafting domain commit. Managers do not include `CraftingController`. This slice is the player path. `GamePlayState` adds `CraftingController` in `enter()`. Design names the player craft caller that opens the crafting domain and commits a recipe.
- Out of scope: cooking, smelting, blacksmithing, building, NPC production.

Checklist:

- [ ] Design: `CraftingController` in `controllers/ui/`, recipe registry, the craft commit, and the player craft caller
- [ ] A craft recipe consumes inputs and adds the output
- [ ] A missing recipe fails
- [ ] The player craft caller commits a recipe through `CraftingController`
- [ ] `GamePlayState` adds `CraftingController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/CraftingController.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Craft a recipe whose inputs are in the pack: the output is present and the inputs are gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: crafting controller tests, `entity_data_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 53: Cooking

Goal: Cooking uses the Slice 52 recipe table. Bread, cooked meat, and cooked fish are consumables.

Current foundation:

- Bread and cooked meat already heal through `Player::consumeItem`. There is no cook step. The cooked item id is `meat`. No raw-meat item exists yet. No cooked-fish item exists yet. `ale` and `wine` already restore stamina and are not cook rows unless a later recipe names them.
- Slice 65 wheat and vegetables, Slice 51 fish, and Slice 62 raw meat can be inputs. `CraftingController` exists.

Architecture notes:

- Uses: `CraftingController`, `consumeItem`. No new manager.
- New architecture: `include/controllers/ui/Cooking.hpp` is the named cook recipe file on the crafting domain. It is not a controller. A cook row is a recipe row with category `cook` on the crafting registry. `CraftingController` runs the cook commit. A missing row means that dish cannot be cooked. This slice authors the cooked-fish item row. Raw inputs are item rows. Slice 51 fish, Slice 62 raw meat, and Slice 65 wheat and vegetables are cook inputs when a row names them. Eating stays `consumeItem`. Cooked output enters the same inventory trade, loot, and save already use. Slice 63 lets an NPC run these same rows.
- Out of scope: player hunger, a cooking minigame.

Checklist:

- [ ] Design: `Cooking`, cook rows, cooked-fish item, and the crafting domain commit
- [ ] Cook a dish whose inputs are present
- [ ] Eating the dish uses `consumeItem`
- [ ] Owning docs updated (`docs/controllers/Cooking.md`, `docs/controllers/CraftingController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Cook meat or fish: the cooked item is in the pack and eating it applies the authored effect
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: cooking tests, crafting controller tests
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 54: Smelting

Goal: Ore and coal become bars through the recipe table.

Current foundation:

- Mining already yields `iron_ore`, `copper_ore`, `gold_ore`, `mithril_ore`, and `coal`.
- `iron_bar`, `copper_bar`, `gold_bar`, and `mithril_bar` exist. Nothing produces them.

Architecture notes:

- Uses: `CraftingController`. No new manager.
- New architecture: `include/controllers/ui/Smelting.hpp` is the named smelt recipe file on the crafting domain. It is not a controller. A smelt row is a recipe row with category `smelt` on the crafting registry. `CraftingController` runs the smelt commit. A new metal adds ore, bar, and recipe rows. Slice 63 lets an NPC run these same rows.
- Out of scope: blacksmithing, building.

Checklist:

- [ ] Design: `Smelting`, smelt rows, and the crafting domain commit
- [ ] Smelt iron ore and coal into an iron bar
- [ ] A missing row fails
- [ ] Owning docs updated (`docs/controllers/Smelting.md`, `docs/controllers/CraftingController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Smelt: the bar is in the pack and the ore and coal are gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: smelting tests, crafting controller tests
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 55: Blacksmithing

Goal: Bars become weapons and armor that already exist.

Current foundation:

- `iron_sword`, `iron_armor`, `steel_sword`, `iron_axe`, `iron_helmet`, `iron_shield`, and `leather_armor` already exist. Equip stays on the existing equipment path.
- Slice 54 produces bars. Slice 40 saves equipment.

Architecture notes:

- Uses: `CraftingController`, existing equip. No new manager.
- New architecture: `include/controllers/ui/Blacksmithing.hpp` is the named smith recipe file on the crafting domain. It is not a controller. A smith row is a recipe row with category `smith` on the crafting registry. `CraftingController` runs the smith commit. Live smithable gear gets a smith row. A new weapon adds an item row and a recipe row. Equip stays on the existing equip path. Slice 63 lets an NPC run these same rows.
- Out of scope: durability, a new combat formula.

Checklist:

- [ ] Design: `Blacksmithing`, smith rows for live gear, and the crafting domain commit
- [ ] Smith an iron sword from bars
- [ ] Smith one other live gear row, including armor or `iron_axe`
- [ ] The sword can be equipped through the existing path
- [ ] Owning docs updated (`docs/controllers/Blacksmithing.md`, `docs/controllers/CraftingController.md`, `docs/controllers/InventoryController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Smith: the weapon is in the pack and the bars are gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: blacksmithing tests, crafting controller tests, `inventory_controller_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 56: Building

Goal: The player places a hut or house by spending materials. Shelter can use that `BUILDING` tile.

Current foundation:

- `world_objects.json` already defines hut, house, large, and cityhall. `WorldManager::modifyTile` writes `buildingId` and invalidates the chunk.
- Slice 27 saves the world. Slice 31 seeks `BUILDING` tiles. No player placement exists.

Architecture notes:

- Uses: `WorldManager` tile write, collision and path rebuild already tied to tile updates, Slice 27 world tail, Slice 31 shelter. No new manager.
- New architecture: `include/controllers/world/BuildingController.hpp` owns building logic and the cost registry: spend and legal-tile check. It calls `WorldManager::modifyTile`. Tile deltas are world facts on the Slice 27 world tail. The controller does not store that delta list and does not keep a second tile grid. A new building adds a `world_objects.json` row and a cost row. Hut and house are the first placeable rows. Large and cityhall stay live building rows a later cost row may name. A cost may name wood, stone, or a Slice 52–55 output. Slice 31 shelter reads the placed `BUILDING` tile. Building deltas save on the Slice 27 world tail and clear on `WorldManager` transition and `unloadWorld`. Slice 93 park keeps those deltas with the parked world.
- Placement runs on the main thread. Chunk invalidation stays on the existing tile update.
- Path and collision tests cover the new obstacle. Slice-complete runs the owning Debug benches for collision and pathfinding.
- Slice 64 `include/ai/Building.hpp` queues a place. The next `GamePlayState::update` runs this same building domain commit. Managers do not include `BuildingController`. This slice is the player path. `GamePlayState` adds `BuildingController` in `enter()`. Design names the player place input that calls `BuildingController`.
- Out of scope: interiors, multi-world building, NPC building.

Checklist:

- [ ] Design: `BuildingController` in `controllers/world/`, cost rows, tile deltas, and the player place input
- [ ] Place a hut on a legal tile
- [ ] Save and load keep the hut
- [ ] Shelter can use the placed building
- [ ] The player place input calls `BuildingController`
- [ ] `GamePlayState` adds `BuildingController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/BuildingController.md`, `docs/managers/WorldManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Place a hut, save, load: the hut is still there
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: building controller tests, `world_manager_tests`, `collision_pathfinding_integration_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 57: Corpse loot

Goal: A death can leave a corpse container holding that creature's inventory. The existing inventory UI loots it.

Current foundation:

- `ContainerType::Corpse` exists. Nothing creates one on death.
- `InventoryController` already opens a container and loots it. Slice 25 records the death and creates no item. Slice 41 saves other containers.

Architecture notes:

- Uses: death path, EDM containers, `InventoryController`, the Slice 41 ground tail. No new manager.
- New architecture: `include/controllers/world/LootController.hpp` owns the loot domain, in the same bucket as `HarvestController`. `include/controllers/world/Corpse.hpp` is the named corpse-row file on that domain. It is not a controller. A death with an inventory creates a corpse container. EDM creates that container and moves the inventory into it on the death commit, before `freeSlot`. NPC destroy currently frees that inventory (`src/managers/EntityDataManager.cpp:620-627`) at frame-end drain (`src/core/GameEngine.cpp:1263-1264`). The next `GamePlayState::update` is too late. The death commit is the main-thread caller on the existing lethal path. It reads authored corpse rows and does not include `LootController` or `Corpse.hpp`. Managers do not include a controller. EDM stores the corpse fact and does not decide loot policy. The container expires with the death-record timer. Slice 41's tail saves a corpse that has not expired. The death record stays the fact Slice 20 skips. `InventoryController` loots the container. `GamePlayState` adds `LootController` in `enter()`.
- Slice 19 consume still reads the death record. It does not read the corpse inventory, and it does not drop hunger a second time. The player looting the corpse and a predator consuming the record can both happen while the record is fresh.
- Out of scope: a carcass mesh, resurrection.

Checklist:

- [ ] Design: `LootController` in `controllers/world/`, `Corpse` rows, the EDM inventory move on the death commit before `freeSlot`, when a corpse container is created, and when it expires
- [ ] Loot a corpse through `InventoryController`
- [ ] The NPC inventory is still present when the corpse move runs
- [ ] An AI death still leaves a lootable corpse after frame-end destroy
- [ ] The container expires with the death record
- [ ] Save and load keep an unexpired corpse
- [ ] `GamePlayState` adds `LootController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/LootController.md`, `docs/controllers/Corpse.md`, `docs/controllers/InventoryController.md`, `docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Kill a merchant, loot the corpse: the stock moves to the player
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: loot controller tests, `inventory_controller_tests`, `entity_data_manager_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 93: Park and unpark the current world

Goal: Play can park the current world, make a second `worldId` current, and unpark the first. The parked session stays resident. Leave resumes that same session.

Current foundation:

- `WorldManager` holds one `m_currentWorld`. `loadNewWorld` unloads that world before the next one becomes current (`src/managers/WorldManager.cpp:140-146`). `unloadWorldLocked` destroys that world's harvestables, populated NPCs, and WRM registry, and calls `HarvestRespawn::clear()` (`src/managers/WorldManager.cpp:253-276`). Public `unloadWorld` then drains destruction and calls `clearDeathRecords()` (`src/managers/WorldManager.cpp:242-245`).
- `HarvestRespawn` keeps process-wide depleted and scarce lists (`src/world/HarvestRespawn.cpp:38-39`). Those lists are not keyed by `worldId`.
- `GamePlayState::pause()` keeps the world, player, and controllers. `pushState` pauses the top state and does not call `exit()` (`src/managers/GameStateManager.cpp:46-70`). Pause uses that path and then `setGlobalPause(true)`.
- `GamePlayState` enters `LoadingState` with `changeState` (`src/gameStates/GamePlayState.cpp:266`). That exit unloads the world (`src/gameStates/GamePlayState.cpp:396-397`). `LoadingState` returns with `changeState` to the target (`src/gameStates/LoadingState.cpp:127`) and `enter()` clears UI (`src/gameStates/LoadingState.cpp:71`). An abandoned `LoadingState` exit unloads the live world (`src/gameStates/LoadingState.cpp:187`). `GamePlayState::enter()` rebuilds the player, starter pack, and starter chest (`src/gameStates/GamePlayState.cpp:90-104`).
- `WorldResourceManager` already keys registries by `worldId`. Pathfinder holds one grid. Collision rebuilds statics from the current world. AI and background simulation tick live EDM NPCs with no `worldId` filter. Discovery lives on `WorldData`. `WorldManager` only locks and forwards discovery. Ground items and containers live in EDM. Death records are a process-wide EDM list with no `worldId` (`include/managers/EntityDataTypes.hpp:178-186`). The minimap reads the current world's discovery. The player lives on `GamePlayState`.
- Slice 27 loads a saved world by `worldId`. Slice 30 is the play save and load caller, and that load stays a full replace. A full replace, including main menu, a new game, and game over, still unloads.
- The systems-integrator pass for this park slice re-runs before design. The saved map at `.cursor/reports/slices-27-92-integrator.md` does not cover park, nested load return, or parked-NPC tick skip.

Architecture notes:

- Uses: `WorldManager`, `WorldResourceManager`, `HarvestRespawn`, `LoadingState`, `GameStateManager`, `GamePlayState`, `PathfinderManager`, `CollisionManager`, EDM, the Slice 30 save caller. No new manager and no new controller.
- New architecture: park pushes a park record. Unpark pops it. `WorldManager` parks the current `WorldData` and populate registry, then loads the next `worldId` as current. Discovery parks with that `WorldData`. `HarvestRespawn` snapshots and restores its own depleted timers and scarce cells. EDM keeps parked harvestables, NPCs, ground items, containers, and death records for that `worldId`. `GamePlayState` parks and restores the player position. `WorldManager` does not own respawn-timer, discovery, ground, or player-position policy. Park does not call `unloadWorld`, `unloadWorldLocked`, `HarvestRespawn::clear()`, or `clearDeathRecords()`. Unpark makes the parked world current again and drops the nested world. An interior entered from a dungeon parks the dungeon; the overworld stays parked. A full replace clears the park stack and still unloads. Design names the park record layout.
- Parked NPCs stay in EDM. They do not tick on `AIManager` or `BackgroundSimulationManager` while another `worldId` is current. Design names hibernate or a world filter. Slice 18 stays the off-screen harm path for the current world only. Current-world death reads follow the current `worldId`. Design names that death-record filter.
- WRM keeps the parked world's registry and sets the nested `worldId` active. Pathfinder, collision statics, tile render, settlement queries, discovery, minimap, and ground queries follow the current `worldId`. Unpark rebuilds those from the parked world.
- A nested load uses `LoadingState` without destroying the parked world. Nested load does not `exit()` `GamePlayState`, and `LoadingState` does not unload the parked world. `GamePlayState` stays the play state. Design names the stack path: push Loading, or another return that resumes the paused play state. `LoadingState` does not `changeState` back into a fresh `GamePlayState::enter()`. Leave unparks and resumes the same player, pack, HUD, controllers, and parked player position. Nested enter places the player at that world's enter point. `GamePlayState::enter()` rebuild and `GamePlayState::exit()` unload stay the full-replace path.
- The Slice 30 save caller extends here. A save while a nested world is current captures the current `worldId` and every parked `worldId`. Load of that slot restores the parked stack, then the current world. Pause while nested still overlays play. Game over drops the park stack before load or retry.
- Nested load still uses the Loading exclusive window. Park and unpark run on the main thread around that window. No per-frame allocation.
- Hot path: if the AI or background tick gains a parked-world skip, slice-complete runs the owning Debug benches.
- Out of scope: dungeon rows, interior rows, overworld coarse simulation while a nested world is current, a second player.

Checklist:

- [ ] Integrator pass saved before design
- [ ] Design: park-stack record, nested load return, parked-NPC tick skip, `HarvestRespawn` snapshot, player-position park, death-record world filter, and the unpark rebuild of path, collision, WRM, tiles, discovery, and ground
- [ ] Park keeps the current world's tiles, harvestables, actors, respawn timers, scarce cells, discovery, ground, and death records
- [ ] Park does not call `unloadWorld`, `HarvestRespawn::clear()`, or `clearDeathRecords()`
- [ ] Nested load does not `exit()` `GamePlayState` and does not unload the parked world
- [ ] A nested `worldId` becomes current without destroying the parked world
- [ ] Parked NPCs do not tick
- [ ] Unpark restores the parked world as current, with the same actors, tiles, respawn timers, discovery, and player position
- [ ] A second park pushes; unpark pops; a full replace clears the stack and still unloads
- [ ] Nested load resume does not rebuild the player or the starter pack
- [ ] Save while nested captures the current `worldId` and every parked `worldId`
- [ ] Owning docs updated (`docs/managers/WorldManager.md`, `docs/gameStates/LoadingState.md`, `docs/gameStates/GamePlayState.md`, `docs/managers/GameStateManager.md`, `docs/managers/WorldResourceManager.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Park, load a second `worldId`, unpark: the first world's tiles, actors, respawn timers, and discovery match the parked session
- [ ] Resume after that nested load keeps the same player handle, pack, and parked player position
- [ ] Park a second nested `worldId`, unpark twice: the overworld session returns
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `world_manager_tests`, `loading_state_tests`, `world_population_tests`, `world_resource_manager_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar when the AI or background tick changes
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 58: Dungeon world

Goal: A dungeon is a second `worldId` on the Slice 93 park path. Enter parks the overworld and loads the dungeon. Leave unparks and resumes the same overworld session.

Current foundation:

- Play unloads one world before another. Populate is keyed by `worldId`. Slice 2 left a dungeon world out of scope.
- Slice 27 loads a saved overworld by `worldId`. Slice 30 is the play caller. Slice 93 parks and unparks the current world.
- Live `LoadingState` returns with `changeState`, and `GamePlayState::enter()` rebuilds the player. Slice 93 changes that nested-load return.

Architecture notes:

- Uses: Slice 93 park, `LoadingState`, `WorldManager`, `GamePlayState`, the existing save slot keyed by `worldId`. No new manager.
- New architecture: `include/controllers/world/DungeonController.hpp` owns dungeon logic and the dungeon registry, in the same bucket as `HarvestController`. A dungeon row names the `worldId` and the enter/leave check. A new dungeon adds a row. `GamePlayState` stays the play state and owns the transition: park, nested load, and unpark. `DungeonController` does not call `changeState`, `pushState`, or `WorldManager`. `WorldManager` stays the load. Enter parks the overworld player position. Nested enter places the player at the dungeon enter point. Leave restores the parked overworld position. Each `worldId` keeps its own world, actor, inventory, and ground tails for quit and load. Entering the dungeon does not overwrite the overworld tails. Leaving resumes the resident overworld. It does not restore that session from the save slot. Save while the dungeon is current uses the Slice 93 extension of the Slice 30 caller. `GamePlayState` adds `DungeonController` in `enter()`.
- Out of scope: dungeon loot tables beyond existing containers, a second player, overworld simulation while the dungeon is current.

Checklist:

- [ ] Design: `DungeonController` in `controllers/world/`, dungeon rows, the `GamePlayState` transition, and the Slice 93 park caller
- [ ] Enter the dungeon: the overworld parks and the dungeon `worldId` becomes current
- [ ] Leave: the same overworld session resumes, with the same actors, tiles, and player position
- [ ] `GamePlayState` adds `DungeonController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/DungeonController.md`, `docs/managers/WorldManager.md`, `docs/gameStates/LoadingState.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Enter and leave the dungeon: overworld actors and tiles match the parked session, and the player handle and parked position stay the same
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: dungeon controller tests, `world_manager_tests`, `loading_state_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 59: New settlements

Goal: A scarce or emptied region can found a settlement through the existing settlement record and populate path.

Current foundation:

- Settlements are generated with the world. Slice 22 moves civilians. Slice 45 replaces a lost role. Neither adds a village.
- The 256 cap still holds.

Architecture notes:

- Uses: `SettlementRecord`, `WorldPopulation`, `WorldManager`. No new controller and no new manager.
- New architecture: `include/world/SettlementFounding.hpp` owns the founding row and the populate that fills a new `SettlementRecord`. A founding row may read Slice 22 scarcity or a Slice 45 emptied settlement. A later founding condition adds a row. The new settlement gets the next settlement id. Save stores it on the Slice 27 world tail. A Slice 56 player building or a Slice 64 NPC building does not found a settlement unless a founding row says so.
- Founding runs on the main thread.
- Out of scope: player-built villages beyond Slice 56 buildings, caravans.

Checklist:

- [ ] Design: `SettlementFounding`, founding row, and the populate
- [ ] A founding condition adds a settlement and its roles
- [ ] The cap still holds
- [ ] Save and load keep the new settlement
- [ ] Owning docs updated (`docs/world/SettlementFounding.md`, `docs/world/WorldPopulation.md`, `docs/managers/WorldManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Trigger founding: a new settlement id exists and populate filled its roles
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `world_population_tests`, `world_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 60: Diplomacy panel

Goal: The player can read faction standing, the stance table, and wildlife scores. The panel does not write them.

Current foundation:

- Standing, stance, and creature scores already exist. Slice 21 and Slice 42 recover them.
- `SocialController` already reads relationship and standing. No diplomacy UI exists.

Architecture notes:

- Uses: `AIManager` reads for standing, stance, and wildlife scores. Gifts, theft, and combat stay the writers.
- New architecture: `include/controllers/social/DiplomacyController.hpp` owns the read-only panel, in the same bucket as `SocialController`. The panel reads Slice 42 recovery and Slice 43 Allied as the live score and relation. A later relation adds a read on this panel. `GamePlayState` adds `DiplomacyController` in `enter()`.
- The panel refreshes from canonical state and skips UI writes when values are unchanged.
- Out of scope: treaties, a write from the panel.

Checklist:

- [ ] Design: `DiplomacyController` in `controllers/social/`, reads, and refresh
- [ ] The panel shows standing, one stance cell, and one wildlife score
- [ ] Opening the panel does not change those values
- [ ] `GamePlayState` adds `DiplomacyController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/DiplomacyController.md`, `docs/ai/AIManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] After a gift, the panel shows the new standing or score
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: diplomacy controller tests
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 61: Shop stock and economy HUD

Goal: The player can see gold and merchant stock. Prices and trade stay on `SocialController`.

Current foundation:

- Trade already prices from relationship and standing. Merchant stock is the EDM inventory. Slice 35 restocks it. Slice 28 saves it.
- `HudController` owns the persistent action HUD. There is no economy readout.

Architecture notes:

- Uses: `HudController` for the persistent gold and stock readout, `SocialController` for prices and trade. No new controller and no second ledger.
- New architecture: HUD labels that read player gold and, while trade is open, the merchant stock `SocialController` already shows. Gold and stock change through trade, Slice 57 loot, recipe costs, and Slice 63 production. The HUD reads the live inventory after those writes. A later currency adds a read. The HUD does not cache a second stock.
- Unchanged values skip UI writes.
- Out of scope: NPC-to-NPC markets, a price editor.

Checklist:

- [ ] Design: HUD reads and the trade stock read
- [ ] Gold on the HUD matches the player inventory
- [ ] Trade stock matches the merchant inventory after a restock
- [ ] Owning docs updated (`docs/controllers/HudController.md`, `docs/controllers/SocialController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Buy an item: HUD gold and merchant stock both match the inventories
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `hud_controller_tests`, `social_controller_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 62: Prey meat

Goal: A prey death with a meat row drops raw meat as a ground item. Cooking has a meat source.

Current foundation:

- Slice 25 records the death and creates no item. A hungry predator can consume that record.
- `items.json` already has cooked `meat`. No raw-meat item exists. Slice 41 saves dropped items. Slice 57 lands `LootController` before this slice.

Architecture notes:

- Uses: the Slice 25 death path, EDM dropped items, the Slice 41 ground tail, `LootController`. No new manager.
- New architecture: `LootController` owns the loot domain. `include/controllers/world/PreyMeat.hpp` is the named meat-row file on that domain. It is not a controller. This slice authors the raw-meat item row. A missing row means that death drops no meat. The death path that writes the Slice 25 record queues the drop. The next `GamePlayState::update` runs `LootController`, which reads the meat rows and drops the named item through the existing dropped-item create path. The Slice 25 death record outlives the slot, so this drop may wait for that next update. It does not write a second death record. A later prey kind adds a row. Managers do not include `LootController`.
- Slice 19 consume still reads the death record. It does not read the dropped meat, and it does not drop hunger a second time. Slice 53 cook rows may name the raw-meat handle. Slice 57 corpse loot stays the inventory container.
- The drop runs on the main thread. It does not allocate per frame.
- A player kill uses that same death path and the same meat row.
- Out of scope: cooking, corpse loot, a carcass mesh.

Checklist:

- [ ] Design: `PreyMeat` rows on `LootController`, raw-meat item, and the death drop
- [ ] A prey death with a meat row leaves raw meat on the ground
- [ ] A player kill of that prey uses the same drop
- [ ] A death with no meat row drops nothing
- [ ] A predator still consumes the death record
- [ ] Save and load keep an unpicked drop
- [ ] Owning docs updated (`docs/controllers/PreyMeat.md`, `docs/controllers/LootController.md`, `docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/ai/BehaviorModes.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Kill a prey with a meat row: raw meat is on the ground and the death record is still the Slice 25 fact
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: loot controller tests, `entity_data_manager_tests`, `behavior_functionality_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 63: NPC production

Goal: An NPC whose class or role has a production row can run a Slice 52–55 recipe. The output stays in that NPC inventory.

Current foundation:

- Classes already include Blacksmith, Armourer, Innkeeper, Farmer, Alchemist, Jeweler, Miner, Woodcutter, and TavernKeeper. Populate currently places merchants, guards, and villagers. Farmer crop work is Slice 66. `ale` and `wine` already exist; TavernKeeper stocks them. A production row may name those handles when a recipe produces them.
- Slices 52–55 give the player the crafting domain, plus `Cooking`, `Smelting`, and `Blacksmithing` recipe files. NPC inventories exist. Slice 28 saves them. Slice 35 restocks named handles.

Architecture notes:

- Uses: crafting domain commit, EDM inventory, `AIManager` command commit. No new controller, no new manager, and no second recipe table.
- New architecture: a production row on class or role naming the recipe ids that role may run. A missing row means no production. `include/ai/Production.hpp` owns eligibility and recipe pick. Public names stay in `Behaviors::`. AI queues the recipe id. The next `GamePlayState::update` runs the crafting domain commit on that NPC inventory. Cook, smelt, and smith rows use the same crafting registry. Managers do not include `CraftingController`. Workers do not mutate inventory. The coarse clock may enqueue the same commit. Lookup is by recipe id.
- Output stays in that NPC inventory. Slice 35 restock may name a produced handle. Slice 57 loot and Slice 61 HUD read that same inventory. A later recipe adds a row. Production sits under combat, flee, hunger, and scarcity in the motive order.
- Populate may later spawn a class that already has a production row. This slice does not require that populate change.
- Hot path: Debug `ai_scaling_benchmark` and `background_simulation_manager_benchmark`.
- Out of scope: NPC building, NPC farming, NPC-to-NPC markets, a new controller.

Checklist:

- [ ] Design: production row, `Production`, the queue, and the `GamePlayState` crafting domain commit
- [ ] An NPC with a production row and the inputs produces the recipe output
- [ ] An NPC with no production row does not produce
- [ ] A far NPC on the coarse clock can enqueue the same commit
- [ ] Workers do not mutate inventory
- [ ] Owning docs updated (`docs/ai/Production.md`, `docs/controllers/CraftingController.md`, `docs/gameStates/GamePlayState.md`, `docs/ai/BehaviorModes.md`, `docs/managers/AIManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Give a Blacksmith the smith inputs: the output is in that NPC inventory and the inputs are gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `entity_data_manager_tests`, `background_simulation_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 64: NPC building

Goal: An NPC whose class or role has a build row can place a building through the same building domain commit as Slice 56.

Current foundation:

- Slice 56 lets the player place a hut through `BuildingController`. Slice 31 seeks `BUILDING` tiles. Slice 27 saves tile deltas.
- Slice 63 lets an NPC produce. No NPC placement exists.

Architecture notes:

- Uses: building domain commit, Slice 56 cost rows, Slice 27 world tail, Slice 31 shelter, `AIManager` command commit. No new controller, no new manager, and no second tile grid.
- New architecture: a build row on class or role naming the building ids that role may place. A missing row means no build. `include/ai/Building.hpp` owns eligibility. Public names stay in `Behaviors::`. AI queues the place. The next `GamePlayState::update` runs the building domain commit, which spends the cost from that NPC inventory and writes the tile through `WorldManager`. Managers do not include `BuildingController`. Workers do not write tiles. The coarse clock may enqueue that commit. It does not grow a coarse tile path.
- A player hut and an NPC hut are the same `BUILDING` fact. Slice 31 shelter reads both. Slice 59 founding stays the settlement owner: an NPC building does not found a settlement unless a founding row says so. A later building adds a `world_objects.json` row and a cost row.
- Hot path: Debug benches if the AI owner runs on the batch or the coarse clock.
- Out of scope: interiors, founding a settlement, a new controller.

Checklist:

- [ ] Design: build row, AI `Building`, the queue, and the `GamePlayState` building domain commit
- [ ] An NPC with a build row and the cost places the building
- [ ] An NPC with no build row does not place
- [ ] Save and load keep the NPC-placed building
- [ ] Shelter can use that `BUILDING` tile
- [ ] Owning docs updated (`docs/ai/Building.md`, `docs/controllers/BuildingController.md`, `docs/gameStates/GamePlayState.md`, `docs/managers/WorldManager.md`, `docs/ai/BehaviorModes.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] An NPC with a build row places a hut: the tile is `BUILDING` and the cost is gone from that inventory
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `world_manager_tests`, `behavior_functionality_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 65: Farming

Goal: The player plants and harvests crops. Wheat and vegetables enter inventory through the farming domain.

Current foundation:

- `wheat` and `vegetables` already exist as materials. Farmer starting stock already holds both. Slice 53 cook rows may name those handles. No seed item exists.
- `WorldHarvestInit` does not spawn crop nodes. `HarvestType` has no farming type. No plant action exists. The AI harvestable snapshot stores position, handle, and `staticIndex`.
- `HarvestCommit::commit` always calls `HarvestRespawn::trackDepleted` (`src/world/HarvestCommit.cpp:69`). A crop harvest that used that path unchanged would refill the plot.

Architecture notes:

- Uses: `HarvestCommit` for crop-node depletion, the Slice 27 world tail, Slice 33 season scale. No new manager. `HarvestController` stays wild harvest. `FishingController` stays fishing.
- New architecture: `include/controllers/world/FarmingController.hpp` owns farming logic and the crop registry: plant, growth, empty plot, and crop harvest. This slice authors the seed item rows. A crop row names seed handle, yield handle, growth time, and legal tile. A missing row means that crop cannot be planted. A later crop adds a row. World or settlement init may spawn a mature crop node from those same authored crop rows at load. That spawn does not require `FarmingController` to exist yet. Crop harvest calls `HarvestCommit::commit`. Slice 65 adds `HarvestType` farming, or another harvestable fact `HarvestCommit` can read without including `FarmingController`, and changes that commit so a crop node does not call `HarvestRespawn::trackDepleted`. The plot stays empty. `HarvestController` skips crop nodes. The AI harvestable snapshot and `commitQueuedHarvests` skip those same crop nodes.
- Planting spends the seed on a legal tile, runs on the main thread, and creates the harvestable through the existing create path. Growth uses the Slice 33 season scale and ticks in `GamePlayState::update` while the farming domain is active. Crop facts live in EDM. WRM transition and clean, and `WorldManager` transition and unload, clear crop state with the respawn clear. Slice 93 park keeps crop state with the parked world.
- Planted plots and growth save on the Slice 27 world tail. Generation does not recreate a player-planted plot. Slice 53 cook rows and Slice 35 restock may name the yield. Slice 66 AI `Farming` queues plant and harvest. The next `GamePlayState::update` runs this same farming domain commit. Managers do not include `FarmingController`. This slice is the player path. `GamePlayState` adds `FarmingController` in `enter()`. `GamePlayState` Interact calls `FarmingController` after fishing and before wild harvest.
- Growth and harvest stay on the main thread. They do not allocate per frame.
- Hot path: harvest commit changes sit on the world resource path. Slice-complete runs `world_resource_manager_tests` and the owning Debug benches.
- Out of scope: cooking, NPC farming.

Checklist:

- [ ] Design: `FarmingController` in `controllers/world/`, seed item rows, crop registry, the crop fact `HarvestCommit` reads, the forage skip, and the world-tail save
- [ ] Plant a crop whose seed is in the pack
- [ ] Harvest a mature crop through the farming domain
- [ ] `HarvestCommit::commit` depletes a crop node and does not call `HarvestRespawn::trackDepleted`
- [ ] `HarvestController` does not harvest a crop node
- [ ] Forage does not take a crop node through wild harvest
- [ ] A missing crop row cannot be planted
- [ ] Save and load keep a planted plot and its growth
- [ ] `GamePlayState` Interact calls `FarmingController`
- [ ] `GamePlayState` adds `FarmingController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/FarmingController.md`, `docs/controllers/HarvestController.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Plant wheat, wait for growth, harvest: wheat is in the pack and the plot is empty
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: farming controller tests, `harvest_controller_tests`, `world_resource_manager_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 66: NPC farming

Goal: An NPC whose class or role has a farm row can plant and harvest the same crop plots as Slice 65.

Current foundation:

- Slice 65 `FarmingController` owns crop rows, planting, growth, and harvest. Forage already walks to harvestables.
- The Farmer class exists. Populate currently places merchants, guards, and villagers.

Architecture notes:

- Uses: farming domain commit, EDM inventory, `AIManager` command commit. No new controller, no new manager, and no second crop table.
- New architecture: a farm row on class or role naming the crop ids that role may tend. A missing row means no farm work. `include/ai/Farming.hpp` owns eligibility. Public names stay in `Behaviors::`. AI queues plant and harvest. The next `GamePlayState::update` runs the farming domain plant and crop harvest. Managers do not include `FarmingController`. Workers do not mutate harvestables or inventory. The coarse clock may enqueue the same commit. A crop node does not deplete through `AIManager::commitQueuedHarvests`. Crop forage queues the farming domain crop harvest.
- Yield stays in that NPC inventory. Slice 35 restock may name a crop yield. Slice 53 cook rows may name that same handle. Farm work sits under combat, flee, hunger, and scarcity in the motive order. A later crop adds a row.
- Populate may later spawn a class that already has a farm row. This slice does not require that populate change.
- Hot path: Debug `ai_scaling_benchmark` and `background_simulation_manager_benchmark`.
- Out of scope: NPC recipe production, NPC building, a new controller.

Checklist:

- [ ] Design: farm row, AI `Farming`, the queue, and the `GamePlayState` farming domain plant and harvest
- [ ] An NPC with a farm row and a seed plants the crop
- [ ] That NPC harvests the mature crop into its inventory
- [ ] An NPC with no farm row does not plant
- [ ] A far NPC on the coarse clock can enqueue the same commit
- [ ] Workers do not mutate harvestables or inventory
- [ ] Owning docs updated (`docs/ai/Farming.md`, `docs/controllers/FarmingController.md`, `docs/gameStates/GamePlayState.md`, `docs/ai/BehaviorModes.md`, `docs/managers/AIManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Give a Farmer wheat seed: the plot is planted, then the yield is in that NPC inventory
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `world_resource_manager_tests`, `background_simulation_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 67: Player needs

Goal: The player has hunger. Eating a cooked dish or other authored food lowers it. `HudController` reads the live need.

Current foundation:

- Creature hunger exists. The player has health and stamina. Slice 53 cooks food. `Player::consumeItem` already applies authored eat effects.
- Slice 53 left player hunger out of scope.
- The systems-integrator pass for this later batch re-runs before this slice. The saved map at `.cursor/reports/slices-27-92-integrator.md` predates the Slice 25 wrap-up and does not cover Slice 93 park.

Architecture notes:

- Uses: `HudController`, EDM player facts, `Player::consumeItem`. No new manager and no world module.
- New architecture: `include/controllers/ui/SurvivalController.hpp` owns survival logic and the need and food registry. Player hunger is an EDM player fact. Creature hunger stays `CreatureNeed`. A need row names growth and the eat change. A missing row means no player hunger. `SurvivalController` grows the fact on the main thread. A successful `Player::consumeItem` notifies `SurvivalController`, which writes the EDM hunger fact. `HudController` reads the live value. The need saves on the player record or a reserved field. `GamePlayState` adds `SurvivalController` in `enter()`.
- Out of scope: NPC hunger changes, a cooking minigame.

Checklist:

- [ ] Integrator pass saved before design
- [ ] Design: `SurvivalController` in `controllers/ui/`, player hunger fact, growth tick, eat write, and HUD read
- [ ] Hunger grows over time
- [ ] A successful `consumeItem` of an authored food lowers hunger through `SurvivalController`
- [ ] The HUD shows the live hunger
- [ ] Save and load keep hunger
- [ ] `GamePlayState` adds `SurvivalController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/SurvivalController.md`, `docs/managers/EntityDataManager.md`, `docs/controllers/HudController.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Wait, eat cooked meat: hunger falls and the HUD matches
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: survival controller tests, `entity_data_manager_tests`, `hud_controller_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 68: Tools

Goal: Chopping, mining, quarrying, fishing, and farming require the authored tool. A missing tool refuses that harvest, catch, or crop work.

Current foundation:

- `HarvestType` already names axe, pickaxe, and fishing rod as future requirements (`include/world/HarvestType.hpp:20-29`).
- `iron_axe` exists as a weapon. No pickaxe, fishing rod, or farming tool exists in `res/data`. No harvest tool check exists. Miner starting stock has ore and coal and no pickaxe (`res/data/classes.json:352-356`). Farmer starting stock has wheat, vegetables, bread, and gold, and no farming tool (`res/data/classes.json:327-330`). Woodcutter already carries `iron_axe`. Miner, Farmer, and Woodcutter are merchants. `createNPCWithRaceClass` auto-equips only non-merchants (`src/managers/EntityDataManager.cpp:911-913`), so a merchant tool stays in inventory.

Architecture notes:

- Uses: `HarvestController`, `FishingController`, `FarmingController`, equipment, class starting stock. No new manager.
- New architecture: this slice authors the pickaxe, fishing rod, and farming-tool item rows. Harvest tool rows register to `HarvestController`. Fishing tool rows register to `FishingController`. Farming tool rows register to `FarmingController`. A missing row means that harvest, catch, or crop work needs no tool. The player check reads equipped gear. The main-thread AI forage commit reads the same authored harvest tool rows from inventory or equipped gear, because merchant NPCs are not auto-equipped. This slice adds the pickaxe to Miner starting stock and the farming tool to Farmer starting stock. Miner forage needs the pickaxe when a mining row names it. Managers do not include `HarvestController` or `FarmingController`. A new tool adds a row on that domain.
- Hot path: harvest and AI forage sit on the harvest path. Slice-complete runs the owning Debug benches.
- Out of scope: durability, skills.

Checklist:

- [ ] Design: harvest, fishing, and farming tool rows, the authored pickaxe, rod, and farming-tool items, Miner and Farmer starting stock, and the player equipped check versus the NPC inventory-or-equipped check
- [ ] Chopping without the authored axe fails
- [ ] Chopping with the axe succeeds
- [ ] A harvest type with no tool row still harvests
- [ ] Fishing without the authored rod fails
- [ ] Farming without the authored farming tool fails
- [ ] Mining without the authored pickaxe fails when a mining tool row names it
- [ ] A Woodcutter with `iron_axe` in inventory can chop
- [ ] Owning docs updated (`docs/controllers/HarvestController.md`, `docs/controllers/FishingController.md`, `docs/controllers/FarmingController.md`, `docs/ai/BehaviorModes.md`, `docs/world/WorldPopulation.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Harvest wood with and without the axe: only the equipped axe yields wood
- [ ] Fish with and without the rod: only the equipped rod yields a catch
- [ ] Plant or harvest a crop with and without the farming tool: only the equipped tool succeeds when a row names it
- [ ] A Miner with the authored pickaxe in inventory can mine when a mining tool row names it
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `harvest_controller_tests`, fishing controller tests, farming controller tests, `behavior_functionality_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 69: Durability

Goal: An authored tool or weapon loses durability on use and breaks at zero.

Current foundation:

- Equipment exists. Live durability sits on the shared `Item` template (`include/entities/resources/ItemResources.hpp:33-34`). Inventory slots store handle and quantity only (`include/managers/EntityDataTypes.hpp:527-529`). Slice 40 saves slot name and handle. Slice 55 smiths gear. Slice 68 requires tools. Nothing wears a per-instance value on use.

Architecture notes:

- Uses: equipment facts in EDM, `HarvestController`, `FishingController`, `FarmingController`, `CombatController`, `CraftingController`. No new manager.
- New architecture: `InventoryController` owns the inventory domain. `include/controllers/ui/Durability.hpp` is the named durability-row file on that domain. It is not a controller. Durability becomes a per-instance EDM fact on the pack slot, the equipped handle, and the NPC inventory slot. Wearing the shared template is not allowed. A durability row names wear and break. A missing row means that item does not wear. Harvest, fishing, farming, combat, and craft call the inventory-domain wear commit on use. The main-thread AI forage commit queues wear. The next `GamePlayState::update` runs that same wear commit. Managers do not include a controller. Callers do not copy the wear rules. Save writes per-instance durability for equipped gear, the player pack, and tracked NPC inventories.
- Hot path: harvest, combat, and AI forage wear sit on those paths. Slice-complete runs the owning Debug benches.
- Out of scope: a new combat formula.

Checklist:

- [ ] Design: `Durability` rows on `InventoryController`, per-instance durability storage, wear, break, the `GamePlayState` wear drain, and save
- [ ] Use wears an authored item
- [ ] Zero durability breaks the item
- [ ] An item with no row does not wear
- [ ] Two copies of the same item id wear independently
- [ ] Save and load keep durability
- [ ] Owning docs updated (`docs/controllers/Durability.md`, `docs/controllers/InventoryController.md`, `docs/controllers/HarvestController.md`, `docs/controllers/FishingController.md`, `docs/controllers/FarmingController.md`, `docs/controllers/CombatController.md`, `docs/controllers/CraftingController.md`, `docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Chop until the axe breaks: the axe is gone and wood stops
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `inventory_controller_tests`, `entity_data_manager_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 70: Skills

Goal: The player has authored skills that rise from use. Harvest, fishing, farming, craft, and locks read the live skill.

Current foundation:

- No skill table exists. Slice 71 locks need a skill read. Harvest, fishing, farming, and craft also raise a skill when a row says so. Slice 68 left skills out of scope.

Architecture notes:

- Uses: player facts. No new manager and no world module.
- New architecture: `include/controllers/ui/SkillsController.hpp` owns skills logic and the skill registry, plus the skill panel. Skill rows load with the controller in `enter()`. EDM stores skill facts. A missing row means no skill. A completed harvest, fishing, farming, craft, or lock use notifies `SkillsController`, which writes the EDM fact. Those domains read the live skill. They do not keep a second skill store. Skills save on a versioned tail.
- `GamePlayState` adds `SkillsController` in `enter()`.
- Out of scope: a class tree, NPC skills.

Checklist:

- [ ] Design: `SkillsController` in `controllers/ui/`, skill rows, and EDM skill facts
- [ ] Use raises the authored skill
- [ ] A missing row grants no skill
- [ ] Save and load keep skills
- [ ] `GamePlayState` adds `SkillsController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/SkillsController.md`, `docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Harvest with a skill row: the skill rises and the panel matches
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: skills controller tests, `entity_data_manager_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 71: Locks

Goal: A container with a lock level opens only when the authored skill or key check passes.

Current foundation:

- `createContainer` stores `lockLevel` and sets `FLAG_IS_LOCKED` when `lockLevel > 0` (`src/managers/EntityDataManager.cpp:1559-1560`). `InventoryController` already refuses a locked container (`src/controllers/ui/InventoryController.cpp:223-226`). Play never creates a locked container.
- `ancient_key` already exists as a quest item. Nothing unlocks with it.
- Slice 70 skills exist. `InventoryController` opens containers. Slice 41 saves looted flags, not lock flags.

Architecture notes:

- Uses: container `lockLevel` and `FLAG_IS_LOCKED`, EDM skill facts, `InventoryController`. No new manager and no world lock module.
- New architecture: `include/controllers/world/LocksController.hpp` owns lock logic and the lock check, in the same bucket as `HarvestController`. A lock level of 0 opens as today. A lock row may name a skill, a key handle, or both. `ancient_key` is a key row when authored. `GamePlayState` interact asks `LocksController` before `InventoryController` opens a locked container. After a skill or key success, unlock clears `FLAG_IS_LOCKED`. `InventoryController` then opens the container. The lock level stays the container fact. Unlock saves on the Slice 41 ground tail or a later lock tail.
- `GamePlayState` adds `LocksController` in `enter()`.
- Out of scope: trapped chests, NPC lockpicking.

Checklist:

- [ ] Design: `LocksController` in `controllers/world/`, the live `isLocked()` gate, the skill check, the key check, and unlock save
- [ ] A locked container stays shut below the skill
- [ ] The authored skill opens it and clears `FLAG_IS_LOCKED`
- [ ] The authored key opens it and clears `FLAG_IS_LOCKED`
- [ ] An unlocked container still opens
- [ ] Save and load keep an unlocked chest unlocked
- [ ] `GamePlayState` interact asks `LocksController` before opening a locked container
- [ ] `GamePlayState` adds `LocksController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/LocksController.md`, `docs/controllers/InventoryController.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Open a locked chest below and at the skill: only the skill opens it
- [ ] Open a key-locked chest with and without `ancient_key`: only the key opens it
- [ ] Unlock a chest, save, load: that chest stays unlocked
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: locks controller tests, `inventory_controller_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 72: Quests

Goal: The player can take, track, and complete an authored quest. `QuestItem` already exists.

Current foundation:

- `QuestItem` stores a quest id. `ancient_key` authors `questId` `ancient_temple_quest`. `mysterious_artifact` has an empty quest id. No quest runtime exists.
- Dialogue, memory, death, and inventory already record the facts a quest can read.

Architecture notes:

- Uses: `DialogueController`, memory, death records, inventory, `QuestItem`, EDM. No new manager. No world quest module.
- New architecture: `include/controllers/world/QuestController.hpp` owns quest logic and the quest registry: take, track, and completion. That is the same controller bucket as `HarvestController`. Quest rows load with the controller in `enter()`. A missing row means no quest. A later quest adds a row. The first authored quest may use `ancient_temple_quest`. `mysterious_artifact` stays a quest item until a row names it. EDM stores quest progress facts. `QuestController` reads and writes those facts. Quest state saves on a versioned tail. `DialogueController` stays the talk domain. A talk row may offer a quest id that `QuestController` accepts.
- `GamePlayState` adds `QuestController` in `enter()`.
- Out of scope: a quest editor, NPC quest runtimes.

Checklist:

- [ ] Design: `QuestController` in `controllers/world/`, quest rows, EDM progress, and the save tail
- [ ] Take a quest with a row
- [ ] Complete the authored condition
- [ ] A missing row starts no quest
- [ ] Save and load keep quest progress
- [ ] `GamePlayState` adds `QuestController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/QuestController.md`, `docs/controllers/DialogueController.md`, `docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Take and finish one quest: the reward is in the pack and the quest is complete
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: quest controller tests, `entity_data_manager_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 73: Interiors

Goal: Entering an authored building parks the current world and loads that interior `worldId`. Leaving unparks and resumes that same parked session.

Current foundation:

- Slice 56 places `BUILDING` tiles. Slice 93 parks the current world. Slice 58 uses that park for a dungeon `worldId`.
- No interior exists.

Architecture notes:

- Uses: building domain, Slice 93 park, Slice 58 nested-load return, Slice 27/30 save. No new manager.
- New architecture: `include/controllers/world/InteriorController.hpp` owns interior logic and the interior registry, in the same bucket as `HarvestController`. A missing row means that building has no interior. An interior is another `worldId` on the Slice 93 park path. `GamePlayState` stays the play state and owns the transition. `InteriorController` does not call `changeState`, `pushState`, or `WorldManager`. `WorldManager` stays the load. Enter parks the current world, including player position. Nested enter places the player at the interior enter point. Leave restores the parked position of the world that was current. An interior entered from a dungeon parks the dungeon; the overworld stays parked. Leave from that interior unparks the dungeon. Leave from the dungeon then unparks the overworld. Each interior `worldId` keeps its own world, actor, inventory, and ground tails for quit and load, the same way Slice 58 keeps a dungeon. Entering does not overwrite the parked world's tails. Leaving resumes the resident parked session. Save while an interior is current uses the Slice 93 extension of the Slice 30 caller. `GamePlayState` adds `InteriorController` in `enter()`.
- Out of scope: furniture placement.

Checklist:

- [ ] Design: `InteriorController` in `controllers/world/`, interior rows, and the `GamePlayState` transition on the Slice 93 park path
- [ ] Enter an authored hut interior
- [ ] Leave: the same parked session resumes, with the same player position
- [ ] An interior entered from a dungeon parks the dungeon and leaves the overworld parked
- [ ] A building with no row has no interior
- [ ] Save and load keep the interior `worldId` tails
- [ ] `GamePlayState` adds `InteriorController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/InteriorController.md`, `docs/controllers/BuildingController.md`, `docs/managers/WorldManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Enter and leave a hut: parked-world tiles and actors match the parked session, and the player returns to the parked position
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: interior controller tests, `world_manager_tests`, `save_manager_tests`, `loading_state_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 74: Stealth

Goal: A creature uses hearing and vision together. The player can read a stealth state. Detection policy stays in AI.

Current foundation:

- Slice 49 hearing exists. Vision already scales with `EnvironmentSnapshot`.
- Slice 49 left stealth UI out of scope.

Architecture notes:

- Uses: `Hearing`, vision, `HudController`. No new manager.
- New architecture: `include/ai/Stealth.hpp` owns stealth eligibility and the detection combine. Public names stay in `Behaviors::`. `HudController` reads the published stealth fact. EDM stores the fact.
- Hot path: Debug benches.
- Out of scope: a new behavior type.

Checklist:

- [ ] Design: `Stealth` and the HUD read
- [ ] A hidden player outside vision and hearing is not detected
- [ ] A sound still alerts through `Hearing`
- [ ] Owning docs updated (`docs/ai/Stealth.md`, `docs/ai/Hearing.md`, `docs/controllers/HudController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Stand unseen and silent: the creature does not aggro; make a sound: it reacts
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `hud_controller_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 75: Audio cues

Goal: Authored gameplay events play a sound through `SoundManager`.

Current foundation:

- `SoundManager` plays loaded SFX and music. Slice 49 writes hearing facts and left playback out of scope.

Architecture notes:

- Uses: `SoundManager`, existing events, Slice 49 sound rows. No new manager and no new controller.
- New architecture: `include/managers/AudioCues.hpp` owns cue rows that bind an event kind to a `SoundManager` id. That file is the named bind beside playback. It is not an event type, not world simulation, and not a gameplay domain. A missing row plays nothing. Hearing facts stay the AI record. Playback stays `SoundManager`. Design names the play caller that fires the bind.
- Out of scope: a new audio engine.

Checklist:

- [ ] Design: `AudioCues` beside `SoundManager`, the play caller, and the bind
- [ ] An event with a cue row plays that sound
- [ ] An event with no row plays nothing
- [ ] Owning docs updated (`docs/managers/AudioCues.md`, `docs/managers/SoundManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Harvest with a cue row: the authored sound plays
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: audio cue tests
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 76: Taming

Goal: An Allied creature with a taming row can be tamed. Allied wildlife otherwise stays Slice 43.

Current foundation:

- Slice 43 Allied stops treating the player as a threat. Slice 50 dialogue exists.
- No taming exists.

Architecture notes:

- Uses: creature score, `DialogueController`, `AIManager`. No new manager.
- New architecture: `include/ai/Taming.hpp` owns taming eligibility. `include/controllers/world/TamingController.hpp` owns taming logic and the taming registry. A missing row means that kind cannot be tamed. A successful tame writes through `AIManager`. Public names stay in `Behaviors::`. The tame fact stays in EDM and saves on a versioned tail so Slice 77 Follow survives load.
- `GamePlayState` adds `TamingController` in `enter()`.
- Hot path: Debug benches.
- Out of scope: companions.

Checklist:

- [ ] Design: `Taming` and `TamingController` in `controllers/world/`, and the tame save tail
- [ ] Tame an Allied creature with a row
- [ ] A kind with no row cannot be tamed
- [ ] Save and load keep the tame fact
- [ ] `GamePlayState` adds `TamingController` in `enter()`
- [ ] Owning docs updated (`docs/ai/Taming.md`, `docs/controllers/TamingController.md`, `docs/ai/AIManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Tame an Allied deer with a row: the tame fact is set
- [ ] Save and load keep that tame fact
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: taming tests, taming controller tests, `behavior_functionality_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 77: Companions

Goal: A tamed creature can follow the player. Kin follow stays the pup path.

Current foundation:

- Slice 76 tames. Slice 24 Follow binds pups to Adults and Alphas.
- Follow of the player was left out of scope.

Architecture notes:

- Uses: `Taming`, Follow, `KinFollow`. No new manager and no new controller.
- New architecture: `include/ai/Companion.hpp` owns companion follow eligibility. Public names stay in `Behaviors::`. A tamed creature with a companion row may Follow the player. Kin follow stays pups.
- Hot path: Debug benches.
- Out of scope: companion combat orders.

Checklist:

- [ ] Design: `Companion` and the player Follow bind
- [ ] A tamed creature with a row follows the player
- [ ] A pup still follows its Adult
- [ ] Owning docs updated (`docs/ai/Companion.md`, `docs/ai/Taming.md`, `docs/ai/BehaviorModes.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Tame a deer with a companion row: it follows the player
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 78: Markets

Goal: NPCs can trade with each other through authored market rows. Player trade stays `SocialController`.

Current foundation:

- Slice 35 restocks merchants. Slice 61 shows player gold and stock. Slice 63 produces goods.
- NPC-to-NPC trade was left out of scope.

Architecture notes:

- Uses: inventories, `RestockController`, `SocialController`. No new manager. Player merchant trade stays `SocialController`.
- New architecture: `include/controllers/social/MarketController.hpp` owns NPC market logic and the market registry, in the same bucket as `SocialController`. A missing row means no NPC market. Inventories stay EDM facts. The market tick runs on the main thread in `GamePlayState::update`. It is a domain tick, not an AI queue. Managers do not include `MarketController`. `GamePlayState` adds `MarketController` in `enter()`.
- Hot path: the market tick sits on `GamePlayState::update`. Slice-complete runs the owning Debug benches.
- Out of scope: a price editor, a player market domain.

Checklist:

- [ ] Design: `MarketController` in `controllers/social/`, market rows, and the NPC trade commit
- [ ] Two NPCs with a market row exchange an authored good
- [ ] A missing row trades nothing
- [ ] Player merchant trade still uses `SocialController`
- [ ] `GamePlayState` adds `MarketController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/MarketController.md`, `docs/controllers/SocialController.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Run one NPC market tick: stock moves and gold or goods match the row
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: market controller tests, `social_controller_tests`, `entity_data_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 79: Caravans

Goal: An authored caravan moves goods between settlements on the coarse clock.

Current foundation:

- Slice 59 founds settlements. Slice 78 markets exist. Slice 22 moves civilians.
- Caravans were left out of scope.

Architecture notes:

- Uses: `MarketController`, settlement records, coarse clock. No new manager. `SettlementFounding` stays the world-item owner.
- New architecture: `include/controllers/world/CaravanController.hpp` owns caravan logic and the caravan registry, in the same bucket as `HarvestController`. A missing row means no caravan. The coarse step may enqueue the commit. The next `GamePlayState::update` runs `CaravanController`. Main thread moves inventory. Managers do not include `CaravanController`. `GamePlayState` adds `CaravanController` in `enter()`.
- Hot path: Debug `background_simulation_manager_benchmark`.
- Out of scope: player-owned caravans.

Checklist:

- [ ] Design: `CaravanController` in `controllers/world/`, caravan rows, and the goods move
- [ ] A caravan with a row moves an authored good between settlements
- [ ] A missing row moves nothing
- [ ] `GamePlayState` adds `CaravanController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/CaravanController.md`, `docs/controllers/MarketController.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Advance the caravan clock: the destination stock rises and the source stock falls
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: caravan controller tests, `background_simulation_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 80: Treaties

Goal: The player can offer or accept an authored treaty. Standing writes stay on `AIManager`.

Current foundation:

- Slice 60 diplomacy panel reads standing, stance, and scores. It does not write.
- Treaties were left out of scope.

Architecture notes:

- Uses: `DiplomacyController`, `AIManager` standing. No new manager.
- New architecture: `include/ai/Treaty.hpp` owns treaty rows and the write. `DiplomacyController` calls `Treaty`. `Treaty` calls `AIManager`. A missing row means no treaty. Public names stay in `Behaviors::`.
- Out of scope: faction war.

Checklist:

- [ ] Design: `Treaty` and the diplomacy write
- [ ] Accept an authored treaty: standing changes through `AIManager`
- [ ] A missing row writes nothing
- [ ] Owning docs updated (`docs/ai/Treaty.md`, `docs/controllers/DiplomacyController.md`, `docs/ai/AIManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Accept a treaty: the panel shows the new standing
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: treaty tests, diplomacy controller tests, `ai_manager_edm_integration_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 81: Faction war

Goal: Hostile factions can enter an authored war state. Slice 18 stays the off-screen harm commit.

Current foundation:

- Stance, recovery, raids, and treaties exist. Scripted wars were left out of early slices.

Architecture notes:

- Uses: stance table, Slice 18 harm commit, Slice 46 raid, `Treaty`. No new manager and no new controller.
- New architecture: `include/ai/FactionWar.hpp` owns war rows and the war state. A missing row means no war. Harm stays Slice 18. Public names stay in `Behaviors::`. War state saves on a versioned tail. Slice 29 stance save does not carry that war bit.
- Hot path: Debug benches.
- Out of scope: siege.

Checklist:

- [ ] Design: `FactionWar`, the war row, and the war save tail
- [ ] A war row starts authored hostile pressure
- [ ] A missing row leaves stance as it is
- [ ] Off-screen harm still uses Slice 18
- [ ] Save and load keep the war state
- [ ] Owning docs updated (`docs/ai/FactionWar.md`, `docs/ai/AIManager.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Start a war row: the named factions fight through the existing harm commit
- [ ] Save and load keep that war state
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `background_simulation_manager_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 82: Siege

Goal: A war can target an authored building. Placement stays the building domain. Tiles stay `WorldManager`.

Current foundation:

- Slice 56/64 place buildings. Slice 81 war exists. Siege was left out of scope.

Architecture notes:

- Uses: `FactionWar`, building domain, `WorldManager` tiles, Slice 18 harm. No new manager and no new controller.
- New architecture: `include/ai/Siege.hpp` owns siege eligibility and the building hit. Public names stay in `Behaviors::`. Tile damage writes through `WorldManager` on the main thread. Placement stays the building domain. Managers do not include `BuildingController`. Workers do not write tiles. The damaged building fact saves on the Slice 27 world tail beside Slice 56 tile deltas.
- Hot path: Debug benches.
- Out of scope: destructible interiors.

Checklist:

- [ ] Design: `Siege`, the building hit, and the world-tail save
- [ ] A siege row damages an authored building
- [ ] A missing row sieges nothing
- [ ] Save and load keep the damaged building fact
- [ ] Owning docs updated (`docs/ai/Siege.md`, `docs/controllers/BuildingController.md`, `docs/managers/WorldManager.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Siege a hut: the building fact changes and shelter reads the result
- [ ] Save and load keep that damaged building
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `behavior_functionality_tests`, `world_manager_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 83: Humanoid life

Goal: Humanoids can age and, when a birth row exists, produce a child. Animal breeding stays `Breeding`.

Current foundation:

- Slice 34 breeds animals. Slice 44 ages pups. Humanoid birth and aging were left out of scope.

Architecture notes:

- Uses: `Aging`, `Breeding`, `WorldPopulation`, identity. No new manager and no new controller.
- New architecture: `include/ai/Birth.hpp` owns humanoid birth rows and the birth commit. Public names stay in `Behaviors::`. `Aging` grows a humanoid age row. A missing row means no humanoid birth or aging. The 256 cap still holds. A child gets a new Slice 13 id. Age and the child record save on the tracked actor record or a later tail. Slice 44 already saves pup age.
- Hot path: Debug benches.
- Out of scope: family UI.

Checklist:

- [ ] Design: `Birth`, humanoid age rows, the cap, and the age and child save
- [ ] A humanoid age row advances a life stage
- [ ] A birth row can produce a child inside the cap
- [ ] A missing row changes nothing
- [ ] Save and load keep humanoid age and a born child
- [ ] Owning docs updated (`docs/ai/Birth.md`, `docs/ai/Aging.md`, `docs/world/WorldPopulation.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Advance a humanoid age row and trigger a birth row: the stage changes and a new id exists
- [ ] Save and load keep that age and that child
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: birth tests, aging tests, `world_population_tests`, `save_manager_tests`
- [ ] Debug benches meet the hot-path bar
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 84: Autosave

Goal: Play can autosave on the authored trigger. The Slice 30 caller stays the save path.

Current foundation:

- Slice 30 saves from pause. Slice 48 loads after death. Autosave was left out of scope.

Architecture notes:

- Uses: Slice 30 save caller, `SaveGameManager`, `PauseState`. No new manager, no new controller, and no world module.
- New architecture: autosave rows and the trigger live on the Slice 30 save caller. A missing row means no autosave. The write is that same caller. After Slice 93, that caller already captures the current `worldId` and every parked `worldId`. Pause chrome stays on the state.
- Out of scope: a second save slot manager.

Checklist:

- [ ] Design: autosave rows on the Slice 30 caller
- [ ] An authored trigger writes the slot
- [ ] A missing row does not autosave
- [ ] Owning docs updated (`docs/gameStates/PauseState.md`, `docs/gameStates/LoadingState.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Fire the autosave trigger, load: the session returns
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `save_manager_tests`, `loading_state_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 85: Calendar

Goal: The player can read the live calendar. `GameTimeManager` already owns months, days, and seasons.

Current foundation:

- `GameTimeManager` tracks calendar state. No calendar UI exists. Slice 29 saves clocks.

Architecture notes:

- Uses: `GameTimeManager`. No new manager.
- New architecture: `include/controllers/world/CalendarController.hpp` owns calendar logic and the calendar domain, in the same bucket as `DayNightController`. It reads `GameTimeManager`. It does not keep a second clock.
- `GamePlayState` adds `CalendarController` in `enter()`.
- Out of scope: a new calendar model.

Checklist:

- [ ] Design: `CalendarController` in `controllers/world/` and the `GameTimeManager` read
- [ ] The panel shows the live day, month, and season
- [ ] `GamePlayState` adds `CalendarController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/CalendarController.md`, `docs/managers/GameTimeManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Advance a day: the calendar panel matches `GameTimeManager`
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: calendar controller tests, `game_time_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 86: Weather rows

Goal: A new weather type is a data row. Shelter and temperature already read weather.

Current foundation:

- `GameTimeManager` has a fixed weather set. Slice 31 shelter and Slice 47 temperature read weather.
- New weather types were left out of early slices.

Architecture notes:

- Uses: `GameTimeManager`, `WeatherController`, Slice 31, Slice 47. No new manager and no new controller.
- New architecture: weather rows on the existing `GameTimeManager` table. A missing row means that weather does not occur. `WeatherController` stays the weather domain.
- Out of scope: a temperature HUD change.

Checklist:

- [ ] Design: weather rows and the missing-row default
- [ ] A new weather row can occur
- [ ] Shelter and temperature read that row when authored
- [ ] Owning docs updated (`docs/managers/GameTimeManager.md`, `docs/controllers/WeatherController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Author a weather row: that weather can run and the existing readers see it
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `game_time_manager_tests`, `weather_controller_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 87: Loot tables

Goal: An authored loot table fills a container or drop. Looting stays `InventoryController`.

Current foundation:

- Slice 57 adds `LootController` and corpse loot. Slice 58 dungeons use existing containers. Slice 62 adds prey-meat rows on that same loot domain. Dungeon loot tables were left out of scope.

Architecture notes:

- Uses: `LootController`, EDM containers and drops, `InventoryController`, Slice 41 ground tail. No new manager.
- New architecture: `LootController` gains the loot-table registry. A missing row means that source fills nothing. A later table adds a row. Fill at world or dungeon load reads those same authored loot rows and does not include `LootController`. `InventoryController` still opens the container and loots. Inventories stay EDM facts.
- Out of scope: a second loot UI.

Checklist:

- [ ] Design: loot-table rows on `LootController`, and the fill commit
- [ ] A table fills the named container
- [ ] A missing row fills nothing
- [ ] Save and load keep the filled contents
- [ ] Owning docs updated (`docs/controllers/LootController.md`, `docs/controllers/InventoryController.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Open a table-filled container: the authored items are present
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: loot controller tests, `inventory_controller_tests`, `entity_data_manager_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 88: Populate live classes

Goal: World populate can spawn the classes that already exist in `classes.json`. A missing row keeps the current fill.

Current foundation:

- Farmer, Blacksmith, Armourer, Innkeeper, Alchemist, TavernKeeper, Jeweler, Miner, Woodcutter, Rogue, Mage, and Ranger exist in `classes.json`. Populate currently places merchants, guards, and villagers. Wilderness Warriors already spawn.
- Slices 63, 64, and 66 do not require this populate change.

Architecture notes:

- Uses: `WorldPopulation`, class rows, Slices 63, 64, and 66. No new manager and no new controller.
- New architecture: a populate row names which settlement or wilderness roles spawn. Live unspawned classes get a row: Farmer, Blacksmith, Armourer, Innkeeper, Alchemist, TavernKeeper, Jeweler, Miner, Woodcutter, Rogue, Mage, and Ranger. A later live class adds a row. A missing row keeps the current merchant, guard, villager, and wilderness Warrior fill. The 256 cap still holds. Slice 91 stays player abilities; NPC Mage play does not require ability AI.
- Out of scope: new classes.

Checklist:

- [ ] Design: populate rows for every live unspawned class
- [ ] A settlement with a Farmer populate row spawns a Farmer
- [ ] A settlement with a Miner or Woodcutter populate row spawns that class
- [ ] A populate row can spawn Rogue, Mage, or Ranger
- [ ] A missing row keeps the current fill
- [ ] The cap still holds
- [ ] Owning docs updated (`docs/world/WorldPopulation.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Load a world with a Farmer populate row: a Farmer is present
- [ ] Load a world with a Mage populate row: a Mage is present
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: `world_population_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit

Status: Not started

## Slice 89: Alchemy

Goal: Alchemy uses the Slice 52 recipe table. Health potions and mana elixir are craftable consumables.

Current foundation:

- `health_potion`, `super_health_potion`, and `mana_elixir` already exist. `Player::consumeItem` already applies `HealHP`. `RestoreMP` is authored on `mana_elixir` and is not a supported consume effect yet (`src/entities/Player.cpp:91-98`).
- Alchemist exists in `classes.json`. Nothing produces those potions.
- `CraftingController` exists. Slice 63 lets an NPC run crafting rows.

Architecture notes:

- Uses: `CraftingController`, `consumeItem`. No new manager.
- New architecture: `include/controllers/ui/Alchemy.hpp` is the named alchemy recipe file on the crafting domain. It is not a controller. An alchemy row is a recipe row with category `alchemy` on the crafting registry. `CraftingController` runs the alchemy commit. Live potions get recipe rows: `health_potion`, `super_health_potion`, and `mana_elixir`. A missing row means that potion cannot be made. A new potion adds an item row and a recipe row. Slice 63 lets an NPC run these same rows. Slice 91 makes `RestoreMP` write the player mana fact. Until Slice 91, drinking a brewed `mana_elixir` still fails the live consume check.
- Out of scope: a new consume path, mana HUD.

Checklist:

- [ ] Design: `Alchemy`, alchemy rows, and the crafting domain commit
- [ ] Brew a health potion whose inputs are present
- [ ] Brew `super_health_potion` whose inputs are present
- [ ] Drinking the potion uses `consumeItem`
- [ ] A missing row fails
- [ ] Owning docs updated (`docs/controllers/Alchemy.md`, `docs/controllers/CraftingController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Brew a health potion: the potion is in the pack and the inputs are gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: alchemy tests, crafting controller tests
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 90: Gemcutting

Goal: Rough gems become cut gems through the recipe table.

Current foundation:

- `rough_emerald`, `rough_ruby`, `rough_sapphire`, and `rough_diamond` already exist. `emerald`, `ruby`, `sapphire`, and `diamond` already exist. Nothing cuts them.
- Jeweler exists in `classes.json`. Slice 54 produces bars. `CraftingController` exists.

Architecture notes:

- Uses: `CraftingController`. No new manager.
- New architecture: `include/controllers/ui/Gemcutting.hpp` is the named gem recipe file on the crafting domain. It is not a controller. A gem row is a recipe row with category `gem` on the crafting registry. `CraftingController` runs the gem commit. A new gem adds rough, cut, and recipe rows. Slice 63 lets an NPC run these same rows.
- Out of scope: jewelry equipment, a new trade path.

Checklist:

- [ ] Design: `Gemcutting`, gem rows, and the crafting domain commit
- [ ] Cut a rough emerald into an emerald
- [ ] A missing row fails
- [ ] Owning docs updated (`docs/controllers/Gemcutting.md`, `docs/controllers/CraftingController.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Cut: the cut gem is in the pack and the rough gem is gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: gemcutting tests, crafting controller tests
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 91: Mana and abilities

Goal: The player has mana. An authored ability spends mana. `mana_elixir` restores mana. Melee and ranged attacks stay `CombatController`.

Current foundation:

- Player facts already store health and stamina. There is no mana fact.
- `mana_elixir` authors `RestoreMP`. `Player::consumeItem` rejects that effect today (`src/entities/Player.cpp:91-98`).
- `CombatController` owns attack, stamina, and hit detection. Mage exists in `classes.json`. Abilities are a named controller domain (`AGENTS.md` Feature paths, `.cursor/rules/controllers.mdc`).
- Slice 67 `SurvivalController` owns player hunger. Slice 89 can brew `mana_elixir`.

Architecture notes:

- Uses: EDM player facts, `HudController`, `CombatController`, `consumeItem`. No new manager.
- New architecture: player mana is an EDM player fact. `include/controllers/combat/AbilitiesController.hpp` owns ability logic and the ability registry, in the same bucket as `CombatController`. An ability row names cost, cooldown, and effect. A missing row means that ability cannot fire. `CombatController` stays attack and stamina. `Player::consumeItem` applies `RestoreMP` to the mana fact. `HudController` reads the live mana. Mana saves on the player record or a reserved field. `GamePlayState` adds `AbilitiesController` in `enter()`.
- Out of scope: NPC ability AI, a new combat formula for melee.

Checklist:

- [ ] Design: `AbilitiesController` in `controllers/combat/`, mana fact, ability rows, and `RestoreMP`
- [ ] An authored ability spends mana
- [ ] A missing row fires nothing
- [ ] Drinking `mana_elixir` raises mana
- [ ] Melee still uses `CombatController`
- [ ] Save and load keep mana
- [ ] `GamePlayState` adds `AbilitiesController` in `enter()`
- [ ] Owning docs updated (`docs/controllers/AbilitiesController.md`, `docs/controllers/CombatController.md`, `docs/controllers/HudController.md`, `docs/managers/EntityDataManager.md`, `docs/managers/SaveGameManager.md`, `docs/gameStates/GamePlayState.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Fire an ability: mana falls and the HUD matches
- [ ] Drink `mana_elixir`: mana rises
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: abilities controller tests, `combat_controller_tests`, `hud_controller_tests`, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started

## Slice 92: Repair

Goal: An authored repair restores durability on a worn item. Break at zero stays Slice 69.

Current foundation:

- Slice 69 stores per-instance durability, wears it, and breaks at zero. Slice 55 smiths gear. Nothing repairs a worn item.
- `CraftingController` exists.

Architecture notes:

- Uses: `CraftingController`, EDM durability facts, Slice 69 rows. No new manager.
- New architecture: `include/controllers/ui/Repair.hpp` is the named repair recipe file on the crafting domain. It is not a controller. A repair row names the item, the inputs, and the restored durability. `CraftingController` runs the repair commit. A missing row means that item cannot be repaired. Durability stays the Slice 69 per-instance EDM fact. Slice 63 lets an NPC run these same rows.
- Out of scope: a new durability model.

Checklist:

- [ ] Design: `Repair`, repair rows, and the crafting domain commit
- [ ] Repair a worn authored item
- [ ] A missing row fails
- [ ] Save and load keep the repaired durability
- [ ] Owning docs updated (`docs/controllers/Repair.md`, `docs/controllers/CraftingController.md`, `docs/controllers/Durability.md`, `docs/managers/SaveGameManager.md`)
- [ ] Tests updated in the same change

Acceptance checks:

- [ ] Repair a worn axe: durability rises and the inputs are gone
- [ ] `ninja -C build` passes
- [ ] Targeted Boost.Test: repair tests, crafting controller tests, `save_manager_tests`
- [ ] Slice reviewed (`game-systems-architect`) before commit
- [ ] Interactive confirmation in `VoidLight_Template`

Status: Not started


