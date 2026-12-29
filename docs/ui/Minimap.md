# Minimap

**Code:** `include/controllers/ui/HudController.hpp`, `src/controllers/ui/HudController.cpp`, `include/world/WorldData.hpp`, `src/world/WorldDiscovery.cpp`

`HudController` owns the gameplay minimap. Cells are ordinary `UIManager` panels. `docs/ui/Minimap_Implementation.md` is a historical `MinimapWidget` plan and is not this system.

## Widgets

`initializeMinimap()` is idempotent and separate from `initializeActionHUD()`. `GamePlayState::enter` calls it once, immediately after `initializeHotbarUI()`. Pause and resume are the existing `HudController::setVisible()` call. `setVisible(false)` hides the panel, and child visibility follows, including marks. `setVisible(true)` shows the panel and then `applyMinimap()` hides cells outside the grid, dots whose center chunk is outside the window or unexplored, and marks that fail the same window and discovery gates. In-window unexplored cells stay visible. Creating the minimap while the HUD is already hidden still builds the widgets and hides the panel.

- View: 9×9 chunks. Panel `hud_minimap_panel` is 144×144, `TOP_RIGHT`, 12 px from the right, top at `UIConstants::STATUS_BAR_HEIGHT + 12` (52).
- Cells are 16×16. They do not move when the player moves. Every minimap widget uses `UIPositionMode::TOP_RIGHT`. Marker, dots, and marks move by `setComponentPositioning` (`offsetX` / `offsetY`). Do not round-trip `getBounds` into `setComponentBounds`.
- The panel is the parent. `setComponentVisible` on the panel cascades to children.
- Border width is 0 on cells, dots, marks, and the marker. The panel border width is 1. The 81 cells fill that same 144×144 rectangle and draw at z-order 1, above the panel at z-order 0, so the inset border is covered. `highlightOnMouseHover` is false and `hoverColor` equals `backgroundColor`, so a hover does not replace fog. Widgets stay enabled. `m_blocksInputBelow` is left false.
- Z-order after `linkToParent`: cells 1, dots 2, marks 3, player 4.

Colors:

- Panel `(8, 10, 16, 220)`, border `(160, 160, 160, 255)`.
- Unexplored `(18, 22, 32, 255)`. Explored `(78, 120, 72, 255)`.
- Player marker `(255, 255, 255, 255)`, 4×4. It steps 2 px per tile from the cell's top-left. Local tile 7 starts at 14 px, so the marker extends to 18 px, 2 px past the 16×16 cell.
- Dots 6×6, centered in the settlement chunk's cell (5 px inset). Neutral `(220, 200, 70, 255)`, Allied `(70, 170, 90, 255)`, Hostile `(200, 60, 60, 255)`.
- Marks 4×4, fill `(64, 196, 220, 255)`. They use the same tile formula as the player marker: `offsetX = cellOffsetX(col) + (16 - 4) - localX * 2`, `offsetY = cellOffsetY(row) + localY * 2`.

`applyMinimap()` returns unless the minimap exists and the HUD is visible. The player tile is `floor(pixel / TILE_SIZE)`. `GamePlayState` marks that tile through `WorldManager::markPlayerDiscovery` after the player updates, independently of HUD visibility. The HUD copies discovery bits for the view and refreshes when the player tile or chunk changed. With no world, every cell stays unexplored, the marker still moves, and every mark hides. Play `update` runs before `AIManager::update`, so marks read the last committed NPC pose.

The window origin is `playerChunk - 4`. It is clamped into the grid only when that axis is larger than 9 chunks. Chunks outside the grid are hidden.

`UIManager::isComponentVisible` reports that component's `m_visible` only. It does not walk parents. Missing ids are not visible.

## Marks

`HudController` owns one 256-widget mark pool on `hud_minimap_panel`. Ids are `hud_minimap_mark_000` … `hud_minimap_mark_255`. Each mark starts hidden. Style is written once at init. Apply uses the prebuilt ids and does not format them.

`applyMinimap()` walks `EntityDataManager::actorIdentitySidecar()` after the settlement dots and before the player marker. A mark is drawn for a live tracked individual: sidecar present, `isTrackedActor`, a valid handle whose `getIndex` matches the owner, and `isAlive`. The tile is `floor(pixel / TILE_SIZE)` from `getTransformByIndex`. The chunk must sit inside the 9×9 window and be set in the HUD discovery copy. Unexplored or out-of-window chunks hide the mark. Anonymous creatures do not mark, including `createAnimal(..., "Deer", "Adult")`. The player has no `ActorIdentity`; `hud_minimap_player` stays the player widget. Hibernated tracked actors still mark when they pass the window and discovery gates. Dead, invalid, or generation-mismatched owners do not.

The HUD reads identities and transforms. It does not write identities, discovery bits, or a second tracked list. Who receives a tracked identity stays on spawn and restore ([EntityDataManager](../managers/EntityDataManager.md)).

More than 256 eligible actors keep the 256 smallest squared tile-distances to the player tile, with the lower `ActorIdentity::id` first on a tie. Selection uses a stack array of 256. An unchanged visible mark skips `setComponentVisible` and `setComponentPositioning`. Unused slots hide when the sample was visible or `setVisible(true)` forced a refresh.

## Discovery

Chunk edge is 8 tiles. `chunksX = (tileWidth + 7) / 8`, same for Y. A 200×200 world is 25×25 chunks, 625 bits, 79 bytes. Bit `chunkIndex % 8` of byte `chunkIndex / 8` is least-significant first. `chunkIndex = chunkY * chunksX + chunkX`.

`WorldData` stores `discoveryChunksX`, `discoveryChunksY`, and `std::vector<uint8_t> discovery`.

- `allocateDiscovery` sizes and zeroes the vector. `WorldGenerator::generateNoiseMaps` calls it immediately after `grid.resize`.
- `clearDiscovery` zeroes bytes and keeps capacity and dimensions.
- `markExploredNeighborhood` marks the player's chunk and the eight in-grid neighbors. It does not allocate. Out of grid returns false. True means at least one bit flipped.
- `restoreDiscovery`: an empty `worldId` returns false and leaves the bits (a version-1 save). A mismatched id, chunk size, or byte length clears the bits and returns false. A match copies the bytes and returns true.

`WorldManager` only locks and forwards: `markPlayerDiscovery` (exclusive), `copyDiscovery` (shared), `restoreDiscovery` (exclusive). `unloadWorldLocked` clears discovery and then destroys the world. Pause does not unload.

`HudController` copies the packed bytes when `WorldManager::getWorldVersion()` changes, the centered chunk changes, or the mark flipped a bit. `getWorldVersion()` increments on a tile change (`fireTileChangedEvent`) and on world load (`fireWorldLoadedEvent`), including a load that reuses the same `worldId`. `copyDiscovery` reserves the HUD vector when its capacity is shorter than the packed bytes, then `assign`s, so a stable grid does not allocate on that copy. `getSettlements()` runs only when the world id string changes. One dot is drawn per settlement whose center chunk is inside the window and explored. More than 16 keeps the 16 smallest squared chunk-distances, with the lower `SettlementRecord::id` first on a tie. Unexplored settlements stay hidden.

Dot color is `AIManager::getPlayerRelation(settlement.faction)`, read again when the dots are applied. `setStyle` runs only when that color key changes. An uninitialized `AIManager` draws Neutral.

## Save

Persistence is the discovery tail on the existing `FORGESAVE` slot. The header layout, version rules, byte limit, and save/load overloads are in [SaveGameManager](../managers/SaveGameManager.md). `SaveGameManager` returns the blob and does not call `WorldManager`. Applying it is `WorldManager::restoreDiscovery`.
