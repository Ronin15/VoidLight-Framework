# HudController

## Role

`HudController` is a **state-scoped** owner of the gameplay **action HUD**: player HP/SP bars, combat target frame, optional hotbar, harvest progress, and the gameplay minimap.

- Creates vitals, target, and harvest widgets in `initializeActionHUD()` via `UIManager` primitives
- Owns the hotbar UI: 9 slot buttons + key labels/icons/counts created in `initializeHotbarUI()`
- Tracks selected hotbar slot, polls keyboard hotbar input each frame, applies selection highlighting
- Subscribes to `EventTypeId::Combat` to populate the transient target display when the player deals damage
- Subscribes to `EventTypeId::ResourceChange` so hotbar item counts stay current
- Updates widgets with dirty-flag `setValue` / `setText` / visibility (no unconditional per-frame writes)
- Exposes `setVisible(bool)` for pause/resume of **its** subtree (vitals + logical target/harvest + hotbar + minimap). One call hides the minimap; pause does not list minimap ids
- Exposes `setHarvestProgress(bool, float)` so the state can feed `HarvestController` samples without making this controller a harvest owner

Session chrome (`event_log`, `time_label`, fps) stays on `GamePlayState`. Inventory and trade stay on their controllers. `UIManager` is the widget service only.

The target display is transient and auto-expires after `TARGET_DISPLAY_DURATION`. Widget mutations run only when `m_actionHUDCreated` is true. Hotbar polling is gated on `m_hotbarUICreated`.

## Public Widget IDs

Stable `hud_*` IDs are `std::string_view`. Production pause/resume must not enumerate them; use `setVisible()`.

- `HEALTH_LABEL_ID` / `HEALTH_BAR_ID`
- `STAMINA_LABEL_ID` / `STAMINA_BAR_ID`
- `TARGET_NAME_ID` / `TARGET_HP_LABEL_ID` / `TARGET_HEALTH_BAR_ID`
- `HARVEST_LABEL_ID` / `HARVEST_BAR_ID`
- `MINIMAP_PANEL_ID` / `MINIMAP_PLAYER_ID`
- `minimapCellId(index)` (`hud_minimap_cell_00` … `80`), `minimapDotId(index)` (`hud_minimap_dot_00` … `15`), and `minimapMarkId(index)` (`hud_minimap_mark_000` … `255`). An index outside that range returns an empty view.

Target state is not a public getter. Tests read the target widgets through `UIManager` (`isComponentVisible`, `getText`, `getValue`). `hasActiveTarget()` is private. The controller applies target widgets itself; production states do not push those values into UI.

## Minimap

`initializeMinimap()` builds a 9×9 chunk panel (`hud_minimap_panel`, 144×144, top-right) plus 81 cells, up to 16 settlement dots, a 256-widget mark pool, and a player marker. It is idempotent and separate from `initializeActionHUD()`. `GamePlayState::enter` calls it once, immediately after `initializeHotbarUI()`. Cells are ordinary panels. Discovery bits, settlement queries, faction colors, and `ActorIdentity` are read from their owners. `GamePlayState` advances discovery after the player updates; the HUD copies those bits and does not write them. The HUD does not write identities. See [Minimap](../ui/Minimap.md).

`setVisible(false)` hides the panel, and child visibility follows. `setVisible(true)` shows the panel and then `applyMinimap()` hides cells outside the grid, dots whose center chunk is outside the window or unexplored, and marks that fail those same gates. In-window unexplored cells stay visible. `initializeMinimap()` while the HUD is already hidden creates the widgets and hides the panel.

## Typical Usage (GamePlayState)

- Add it in `enter()` via `ControllerRegistry` with the shared player pointer: `m_controllers.add<HudController>(mp_Player)`
- Call `initializeActionHUD()`, `initializeHotbarUI()`, and `initializeMinimap()` after inventory init (all three are idempotent)
- After `mp_Player->update(dt)`, mark the player tile with `WorldManager::markPlayerDiscovery` when WorldManager is initialized
- Call `m_controllers.updateAll(dt)` each frame, then `setHarvestProgress(harvestCtrl.isHarvesting(), harvestCtrl.getProgress())`
- Call `handleHotbarInput()` from state input handling after command state has been refreshed
- Toggle `setVisible(false)` on pause, `true` on resume. `setVisible(true)` restores player vitals, hotbar, and the minimap panel, then applies current logical target/harvest visibility (it does not force-show target/harvest) and runs `applyMinimap()`
- Let `InventoryController` assign and reorder items through `assignHotbarItem()`, `moveHotbarItem()`, and `clearHotbarItem()` instead of mutating UI components directly

`GamePlayState` is the production HUD consumer. Target-state-only tests may add the controller without either init. Hotbar tests may call `initializeHotbarUI()` only.

## Rules

- Controllers remain **state-scoped**; they must not become shadow managers.
- Prefer event-driven updates; only poll EDM for small, transient UI state (like current target health).
- Do not mutate widgets from combat event handlers; `update()` applies the target frame.
- `m_actionHUDCreated` / `m_hotbarUICreated` must stay in lockstep with the existence of those components in `UIManager`.
- Player HP/SP bars are 0..100 percent of max, not raw stat values.
- Harvest widgets are a static "Harvest" label plus a 0..1 bar, hidden unless `setHarvestProgress(true, ...)`.
- Hotbar assignment stores `ResourceHandle`s and refreshes icons/counts from player inventory state.

## Related Docs

- [Controllers Overview](README.md)
- [ControllerRegistry](ControllerRegistry.md)
- [CombatController](CombatController.md)
- [HarvestController](HarvestController.md)
- [InventoryController](InventoryController.md)
- [Minimap](../ui/Minimap.md)
- [EventManager](../events/EventManager.md)
