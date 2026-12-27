# SeasonHerd

**Code:** `include/ai/SeasonHerd.hpp`, `src/ai/SeasonHerd.cpp`

`Behaviors::` in that module owns seasonal herd home and wander bias. Public names stay in `Behaviors::`. EDM stores the authored `seasonHome` row on `AnimalRoleInfo`. Callers invoke SeasonHerd. They do not copy its eligibility, offsets, or arrival radius. There is no new behavior type, controller, or manager. KinFollow stays pup follow ([Behavior Modes](BehaviorModes.md#kin-follow)). RoleSchedule weather shelter stays the Slice 31 NPC column ([Behavior Modes](BehaviorModes.md#role-schedules)).

| Constant | Value | Meaning |
| --- | --- | --- |
| `SEASON_HERD_ARRIVAL_RADIUS` | `48 px` | Active wander and coarse arrival hold around live seasonal home |

## Authored row

Season rows live on `res/data/animal_roles.json`. The animal-role loader writes `AnimalRoleInfo::hasSeasonRow` and `seasonHomeOffset[4]` (Spring=0 .. Winter=3). EDM stores the row only.

- A missing `"seasonHome"` object leaves `hasSeasonRow` false. That role does not change.
- A present object sets `hasSeasonRow`. Missing season keys leave that slot `(0,0)`.
- A present row whose current-season offset is `(0,0)` means no movement change. `seasonHerdOwns` is false when that offset length is 0.
- Fallback Pup, Adult, and Alpha rows after a failed `animal_roles.json` load leave `hasSeasonRow` false.

Shipped rows:

| Role | `seasonHome` |
| --- | --- |
| Adult | Spring `(0,0)`, Summer `(256,0)`, Fall `(0,256)`, Winter `(-256,0)` |
| Alpha | same offsets as Adult |
| Pup | no row |

Offset length 256 px stays inside `KIN_FOLLOW_BIND_RADIUS` 512. Default clock is Spring, so existing Adult coast, random wander, and Guard post stay on the zero offset.

## Rebuild and eligibility

`AIManager::init` calls `Behaviors::rebuildSeasonHerdRoleTables()` after `rebuildKinFollowRoleTables()`. The rebuild walks the EDM animal-role registry into a dense `subtypeId` table. After that rebuild the table is immutable until the next AI init. Workers read it. If EDM is not initialized, the rebuild clears the table and returns. The rebuild also clears the stored un-offset home slots.

`Behaviors::seasonHerdOwns(edmIndex, season)` is true only when all of these hold:

- `CreatureCategory::Animal`
- `subtypeId` in the table and the row is present
- current behavior Idle, Wander, or Guard
- `seasonHomeOffset[season]` length squared is greater than 0
- current type is not Flee, Chase, or Attack
- `Behaviors::hungerOwnsMotive(edmIndex)` is false

Humanoids and monsters never qualify. Pup has no present row. Hunt still outranks seasonal wander: live hunger keeps `seasonHerdOwns` false, and the coarse visit still runs hunt close before the Idle/Wander/Guard switch.

## Live home and un-offset anchor

Live home is the un-offset behavior anchor plus `offset[publishedSeason]`:

- Guard: `assignedPosition`
- Idle: `originalPosition`
- Wander: `homeAnchor`

Those anchors stay the spawn / zero-offset home. SeasonHerd does not rewrite them to the seasonal pose.

`Behaviors::seasonHerdInitAnchor` is the Idle/Wander/Guard init write. Idle uninitialized fallback also calls it. First spawn of a season-row handle records the live pose. Later inits for the same handle reuse that stored un-offset home, so a hunt or flee return does not re-anchor at the seasonal pose. A role with no season row returns the live pose.

`trySeasonHerdHome` returns false when SeasonHerd does not own. `tryCoarseSeasonHerdGoal` reads `AIManager::getPublishedSeason()` and does not request a path.

## Active callers

Active Idle, Wander, and Guard read `ctx.publishedSeason`.

- **Wander:** after scarcity and shelter, `tryActiveSeasonHerdWander` writes `currentDirection` toward live home while the animal is outside `SEASON_HERD_ARRIVAL_RADIUS`. Wander also calls that helper after movement direction changes. Inside that radius, existing random wander resumes around the seasonal home. After movement has started, `keepActiveSeasonHerdHome` runs every tick and rewrites velocity toward live home while the animal is still outside the arrival radius, so a throttled wander coast cannot open a pup-follow gap.
- **Idle:** burst origin is live home when SeasonHerd owns. `originalPosition` stays the spawn/init anchor.
- **Guard:** post, return-to-post, empty patrol fallback, and roam center use live home. Investigation and threat movement stay on their current targets. `assignedPosition` stays the spawn post.

Follow is not a SeasonHerd caller. Pups keep Active Follow and coarse `tryCoarseKinFollowGoal` on the live leader.

## Coarse callers

After hunt close, scarcity travel, and shelter travel, the coarse Idle, Wander, and Guard cases ask `tryCoarseSeasonHerdGoal`. On true, `BackgroundSimulationManager` `integrateToward`s that goal with `SEASON_HERD_ARRIVAL_RADIUS` and does not request a path. On false:

- Guard keeps `assignedPosition`
- Idle keeps `originalPosition`
- Wander keeps `coarseWanderUsesNeedHome`, then coast

Coarse Follow stays KinFollow. Slice 31 coarse shelter still aims at the published settlement and does not path.

## Publish and threads

`GameTimeManager` owns the clock season. `AIManager::publishCoarseFrameCaches()` copies `GameTimeManager::getSeason()` into `m_publishedSeason` on the main thread, beside `EnvironmentSnapshot` and `m_publishedWeather`. `EnvironmentSnapshot` stays detection, speed, caution, and period.

`update()` copies that published season into `processBatch` with weather. BSM coarse and forage context fill `ai.getPublishedSeason()`. Workers read `ctx.publishedSeason` or `getPublishedSeason()` after publish. `src/ai/` does not include `GameTimeManager`.

`clearHarvestableSnapshot()`, which `clean()` and `prepareForStateTransition()` already call, resets published season to Spring beside published weather Clear.

Season can change on the play clock this frame. AI and BSM see it after the next publish. When Active is empty, `AIManager::update` returns before publish, and far herds depend on the BSM publish, same as weather.

## Save and restore

Capture still stores live `posX`/`posY`. Wander internals and the un-offset home are not saved. There is no save tail.

Persist restore recreates animals at the saved live pose. When the session `worldId` matches, `GamePlayState::enter` restores the session clock first. After animals exist, and after that optional clock restore, it calls `Behaviors::restoreSeasonHerdHome` with `GameTimeManager::getSeason()` for each restored handle. When the session tail matches, that season is the restored clock. When the tail is absent or its `worldId` does not match, that season is the live in-process clock. SeasonHerd writes `livePose - offset[season]` into the stored home and the current Idle/Wander/Guard anchor. Callers pass `getSeason()`. They do not copy the offset row. A Summer save taken at `(856, 600)` restores home `(600, 600)` and live Summer home `(856, 600)`. Spring restore subtracts `(0,0)`.

That un-offset is exact when the save was taken at the seasonal home. A save taken mid-wander or mid-hunt has no stored original anchor.

## Related docs

- [Behavior Modes](BehaviorModes.md#seasonal-herds)
- [AIManager](AIManager.md#environment-snapshot)
- [BackgroundSimulationManager](../managers/BackgroundSimulationManager.md)
- [GameTimeManager](../managers/GameTimeManager.md)
- [World Population](../world/WorldPopulation.md)
