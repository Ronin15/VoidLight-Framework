# Dev loop

This file owns the agent loop and the gates. Slice intent and records live in
`docs/framework-implementation-slices.md`. Read the named `## Slice N` section
and any shared-rules section that names that slice. Do not load the whole
records file.

A numbered slice is done when its required checklist and acceptance items are
`[x]`, production and tests landed, the landing was reviewed, owning docs were
written from that landed code, the slice-complete gate passed, and Status is
one line in that same commit.

Do not implement from chat notes. Code wins over stale slice prose. Durable
contracts live in `AGENTS.md` and subsystem docs.

## Loop

Core loop for one unit: map if needed → design if open → implement → review →
docs → commit. Each agent stays in its lane and reads only the context that
lane needs. The main session coordinates. It does not design the change or
walk the module. It rejects a hot-path plan that does not name the remaining
cost with `file:line`. It rejects a plan that does not name the owning path
for each new type, field, policy, and mutation.

1. **Open or add** the slice with goal, foundation, constraints, checklist,
   and acceptance. Do not put the design in the records file.
2. **Map** (`systems-integrator`) before design of the first slice in a
   scheduled batch, and before a slice that crosses systems one landing
   review will not see together. Re-run it when live owners changed, or when
   the next slice touches a contract that map did not cover. A one-file fix
   with no ownership or contract change skips this pass.
3. **Design** (`cpp-design-specialist`) once for a commit-sized unit whose
   ownership, lifecycle, or structure is open. A one- or two-file fix with no
   open design goes straight to implement. A plan that omits the path table,
   puts NPC policy in a controller, spreads one feature's rules across
   callers, or starts without a required map goes back to design.
4. **Implement** (`game-engine-specialist`) writes production and tests, runs
   the commands the plan lists, and writes the landing. Doc notes go in the
   landing. It does not write owning docs or set Status.
5. **Review** (`game-systems-architect`) the production and test landing
   before commit. A High or a contract-level Medium goes back to implement,
   then one review of the fixed files. Low findings ship with the commit.
   Fixes fold into the same commit.
6. **Docs** (`docs-specialist`) after the landing review is clean. It writes
   the owning docs from the landed code and checks off each implementation
   item the live code meets. Leave gate acceptance items and Status open.
   That pass may overlap design of the next scheduled unit. It does not run
   the build or the tests.
7. **Slice-complete gate**, then Status, then one commit. Reuse the latest
   green per-change run when it already covered the slice and no production
   or test file changed after it. Otherwise run the covering commands. A
   hot-path slice runs the owning Debug bench once after the last production
   change. After the gate is green, check off the gate acceptance items and
   set Status to `Complete. <landed decision>.` The commit holds production,
   tests, docs, checklist, and Status. The hash lives in `git log`.

On every spawn, overlap read-only work. Review, design, docs, and the
integrator do not write production code, so they may run together when they
do not write the same file. While a unit is in review, start design of the
next scheduled unit when that design does not depend on a finding still open
in the review. If the review returns a High or a contract Medium in files
that design read, drop that plan and design again after the fix commits.
Implement of the next unit waits until the previous unit's production
changes are committed. One implement agent is the only production writer.
Do not design and implement the same unit in parallel. If implement is red,
fix before review. Stop at the requested phase. One commit per unit. The
owner pushes.

**docs-specialist** writes owning docs from landed code. That is its lane.
**quality-engineer** is on request, when the covering tests were not in the
landing proof, and for the owning Debug bench when slice-complete requires
it. **cpp-debug-specialist** takes a failing command. Run the Branch/PR gate
once before main, and once before the next feature/controller batch.

Reports go under `.cursor/reports/` (gitignored). Scratch logs go in
`.cursor/tmp/`. Write `.cursor/reports/handoffs.md` only to resume a paused
unit in a later session.

## Gates

Do not mix these.

| Gate | When | What |
| --- | --- | --- |
| **Per-change** | Every edit while implementing | Targeted `ninja -C build` or `ninja -C build app` plus the named Boost.Test executable. Not cppcheck, clang-tidy, ASan, TSan, or the core-only suite. |
| **Slice complete** | Before the slice commit | Required items `[x]`; owning docs and tests updated. Reuse the landing proof when it already covered the slice. Otherwise `ninja -C build`, then the covering Boost.Test executables. A hot-path slice also runs the owning Debug bench once after the last production change. No core suite. No Release build. |
| **Landing review** | Before committing a landing | `game-systems-architect` on the production and test landing. A second pass covers the fixed files only after a High or a contract-level Medium. |
| **Branch / PR** | Before main, and once before the next feature/controller batch | `ctest --test-dir build --output-on-failure -LE benchmark`; cppcheck, clang-tidy, ASan, TSan; Release benches. Slice 6S thread-sanitizer acceptance is part of that run. |

Interactive `./bin/<cfg>/VoidLight_Template` is display-gated. Visual/GPU
residuals may stay `[ ]`; they do not block slice-complete.

### Debug time bar

A slice that changes AI, background simulation, collision, pathfinding, events, particles, projectiles, threading, GPU, SIMD, or an EDM batch path runs the owning Debug bench at slice-complete. Production-frame average stays within the 10 ms manager budget and production-frame max stays within the 20 ms hitch threshold, at every scale count that bench already runs. A rate-limited step that lands on one frame uses that same max bar. The dev cycle measures Debug. Release benches run at the Branch/PR gate before main. A miss fails the slice: fix it in that slice, or schedule a performance slice before the next feature slice. A measurement slice may land; it does not mark the measured system ready for the next feature while the Debug times miss the bar. Hot-path design traces the live callers of the timed path and names the remaining cost with `file:line` before implement. A plan that keeps the time bar and does not show how the change meets it at the bench scale counts goes back to design. After a bench miss, trace the remaining cost in the landed code before another design pass. Design does not relax the time bar.

### Sanitizer builds

ASan and TSan are mutually exclusive. Delete `build/CMakeCache.txt` when switching.

```bash
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=address -fno-omit-frame-pointer -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" -DUSE_MOLD_LINKER=OFF && ninja -C build
cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=thread -fno-omit-frame-pointer -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread" -DUSE_MOLD_LINKER=OFF && ninja -C build
export TSAN_OPTIONS="suppressions=$(pwd)/tests/tsan_suppressions.txt"
```
