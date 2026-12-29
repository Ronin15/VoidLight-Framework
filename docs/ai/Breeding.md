# Breeding

**Code:** `include/ai/Breeding.hpp`, `src/ai/Breeding.cpp`

`Behaviors::` in that module owns the breeding row and the birth request: eligible parent roles, fed check, cooldown, pup role, `pupsPerBirth`, and the optional season mask. Public names stay in `Behaviors::`. EDM stores the authored `breeding` object on `SpeciesInfo` and a sparse cooldown sidecar. Callers invoke Breeding. They do not copy its eligibility, fed check, cooldown, pup role, `pupsPerBirth`, or season mask. There is no new behavior type, controller, or manager. KinFollow stays pup follow ([Behavior Modes](BehaviorModes.md#kin-follow)). `VoidLight::tickBreeding` is the production birth caller ([World Population](../world/WorldPopulation.md)). Cadence is not owned here.

| Constant | Value | Meaning |
| --- | --- | --- |
| `BREEDING_FED_PRESSURE_MAX` | `0.7` | default sidecar fed line; same numeric line as `FORAGE_ENTER_THRESHOLD` |
| `BREEDING_DEFAULT_PAIR_RADIUS` | `512 px` | default mate acquire radius |
| `BREEDING_DEFAULT_COOLDOWN_SECONDS` | `180` | default remaining written on both parents after a birth |
| `BREEDING_DEFAULT_PUPS_PER_BIRTH` | `1` | stored default when the authored count is 0 |

## Authored row

Breeding rows live on `res/data/species.json`. The species loader writes `SpeciesInfo` breeding storage (`src/managers/EntityDataManager.cpp:128-198`, `:5664`). EDM stores the row only. The loader checks authored breeding numbers with `VoidLight::isFiniteFloat` before Breeding copies the row.

- A missing `"breeding"` object leaves `hasBreedingRow` false. That species does not birth.
- A present object sets `hasBreedingRow`. Missing keys keep Adult/Alpha parents, pup role `Pup`, radius `512`, cooldown `180`, and pups `1`.
- `pairRadius` is kept when finite and `> 0`; otherwise the loader keeps `512`.
- `cooldownSeconds` is kept when finite and `>= 0`; otherwise the loader keeps `180`.
- `pupsPerBirth` is kept in `1..255`; `0` or an out-of-range value becomes `1`.
- `"seasons"` sets `hasBreedingSeasonMask`. Bits are Spring=`1`, Summer=`2`, Fall=`4`, Winter=`8`. A missing mask means any season.
- `"fedPressureMax"` sets `hasBreedingFedMax` when the authored value is finite, then clamps that value to `[0, 1]`. A missing or non-finite key leaves `hasBreedingFedMax` false and uses `BREEDING_FED_PRESSURE_MAX`.
- Fallback Wolf, Bear, Deer, and Rabbit rows after a failed `species.json` load leave `hasBreedingRow` false (`:5677-5696`).

Shipped rows:

| Species | Breeding row |
| --- | --- |
| Wolf | Adult/Alpha parents, Pup, radius 512, cooldown 180, pups 1, any season |
| Bear | same as Wolf |
| Deer | same as Wolf, plus Spring only |
| Rabbit | no row |

`pupsPerBirth` is stored on the row. `tryCommitBirth` copies that count onto `BirthRequest`. `WorldPopulation` creates that many pups. Shipped rows author `1`.

## Rebuild and eligibility

`AIManager::init` calls `Behaviors::rebuildBreedingSpeciesTables()` after `rebuildSeasonHerdRoleTables()` (`src/managers/AIManager.cpp:319-320`). The rebuild walks the EDM species registry into a dense `typeId` table. After that rebuild the table is immutable until the next AI init. If EDM is not initialized, the rebuild clears the table and returns. An unknown parent role name is skipped. An empty parent-role list after that walk leaves no allowed parent.

A living Animal is an eligible parent only when all of these hold:

- the species row is present
- `subtypeId` is one of the authored parent roles
- the animal is fed
- cooldown remaining is `<= 0`
- the season mask allows the published season

A Pup is never a shipped parent. Sex is not read. Humanoids and monsters never qualify.

**Fed:** no `NpcNeedData` sidecar means fed. A sidecar is fed when `pressure <` the row's fed line. Breeding reads `hasNpcNeed` and `getNpcNeedPressure`. It does not call hunt-ready, and it does not seed need. Need seed stays civilians, predator animals, and `hunts` monsters (`src/ai/CreatureNeed.cpp:448-461`). Deer and Rabbit stay without a sidecar. Either parent at or above the fed line refuses the pair.

**Season:** a missing mask allows any season. A present mask reads `AIManager::getPublishedSeason()`. Breeding does not call `GameTimeManager`. Play cadence runs in `GamePlayState::update` before `AIManager::update`, so the mask reads the previous publish. A season change can lag one frame.

## Birth request

`Behaviors::tryCommitBirth` walks live NPCs in stable EDM index order, finds the first eligible parent, and walks `walkLiveNpcInRadius` for a same-`typeId` mate inside the row's pair radius. The mate must also be eligible, and its index must be greater than the first parent. The smaller candidate index wins. The request carries species name, pup role, pose at the first parent, whether either parent has `ActorIdentity`, both parent indices, the row cooldown, and `pupsPerBirth` from the Breeding row. `tryCommitBirth` does not spawn. False means no pair qualifies.

At most one request is returned per call. `WorldPopulation` creates `pupsPerBirth` pups from that request.

## Cooldown

EDM stores `BreedingCooldownData { float remaining }` in `SparseSidecar`. Absent means clear. `getBreedingCooldownRemaining` returns `0` when the sidecar is absent.

- `Behaviors::tickBreedingCooldowns` decrements remaining and removes entries at `<= 0`. A non-positive delta is a no-op.
- After at least one pup is kept, the birth caller writes the row cooldown on both parents through `Behaviors::restoreBreedingCooldown`.
- Restore writes a sidecar only when remaining is finite and `> 0`. Otherwise it removes the entry.

Cooldown lives on the sparse sidecar, not on `EntityHotData` or `NpcNeedData`. Active and coarse batches do not read it.

## Threads and callers

Rebuild, cooldown tick, birth request, cooldown write, capture helpers, and restore helpers run on the main thread. Birth does not run in `AIManager` worker batches or `BackgroundSimulationManager` coarse batches.

`VoidLight::tickBreeding` ticks cooldowns, calls `tryCommitBirth`, refuses when populated count plus `pupsPerBirth` exceeds 256, calls `createAnimal` that many times, writes parent cooldown after at least one pup is kept, and appends each kept handle to the populate registry. It does not copy eligibility. Play cadence lives on `GamePlayState` ([GamePlayState](../gameStates/GamePlayState.md)).

Anonymous herd capture writes remaining onto reserved bytes `0..3` as IEEE-754 `float` bits through `writeAnonymousBreedingCooldown`. Restore reads those bytes through `readAnonymousBreedingCooldown`. Bytes `4..15` stay unused. Tracked cooldown saves on the actor record ([SaveGameManager](../managers/SaveGameManager.md)).

## Related docs

- [Behavior Modes](BehaviorModes.md#kin-follow)
- [World Population](../world/WorldPopulation.md)
- [GamePlayState](../gameStates/GamePlayState.md)
- [EntityDataManager](../managers/EntityDataManager.md)
- [SaveGameManager](../managers/SaveGameManager.md)
- [SeasonHerd](SeasonHerd.md)
