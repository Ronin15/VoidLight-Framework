# Controllers

## Overview

A controller is a named gameplay domain. It owns that domain's logic and the named items registered to that domain. Controllers do not own global data. That data lives in EDM. `ControllerRegistry` holds the domains a GameState selected. The state adds the controllers it needs in `enter()` and clears them in `exit()`.

Current controller families:

- `controllers/combat/`
- `controllers/ui/`
- `controllers/social/`
- `controllers/world/`
- `controllers/render/`

## Current Controller Set

| Controller | Role | Notes |
|-----------|------|-------|
| [CombatController](CombatController.md) | Player melee/ranged combat, stamina timing, ammo use, and melee fallback | Emits damage/projectiles through current gameplay paths; logs player combat feedback |
| [HudController](HudController.md) | State-scoped action HUD: vitals, target frame, optional hotbar, harvest progress, minimap | Creates widgets via UIManager; `setVisible()` hides the minimap with the rest of the subtree |
| [InventoryController](InventoryController.md) | Player inventory overlay, container UI, gear UI, pickup, slot reordering, loot/store transfers, and hotbar assignment | Syncs from ResourceChange events; uses EDM ordered slots; hands hotbar writes to HudController |
| [WeatherController](WeatherController.md) | Weather state tracking | Event-driven |
| [DayNightController](DayNightController.md) | Time-of-day visuals and GPU lighting | Requires `update(dt)` each frame |
| [HarvestController](HarvestController.md) | Progress-based harvesting of WRM/EDM harvestables | Cancels on movement, emits resource/harvest events |
| [RestockController](RestockController.md) | Village merchant restock after a landed forage yield | Owns the restock registry; drains EDM pending facts on the main thread |
| [SocialController](SocialController.md) | Merchant trading, gifts, theft, relationship/memory updates | Builds trade UI through `UIManager`; reads live merchant inventory |
| `ResourceRenderController`, `NPCRenderController`, `ProjectileRenderController` (`controllers/render/`) | GPU vertex recording for resources, NPCs, and projectiles | No dedicated doc; `ResourceRenderController` is registry-managed, NPC/Projectile render controllers are state members |

## Ownership Pattern

```cpp
bool GamePlayState::enter() {
    m_controllers.add<CombatController>(mp_player);
    m_controllers.add<HudController>(mp_player);
    m_controllers.add<InventoryController>(mp_player);
    m_controllers.add<HarvestController>(mp_player);
    m_controllers.add<RestockController>();
    m_controllers.add<SocialController>(mp_player);
    m_controllers.add<WeatherController>();
    m_controllers.add<DayNightController>();
    m_controllers.subscribeAll();
    return true;
}

void GamePlayState::update(float dt) {
    m_controllers.updateAll(dt);
}

bool GamePlayState::exit() {
    m_controllers.clear();
    return true;
}
```

## Rules

- Controllers may subscribe to events, but GameStates still own overall teardown order.
- A controller owns its domain logic and that domain's named-item registry. Controllers do not own global data. That data lives in EDM.
- A new named item registers on the domain that owns it. A state does not reimplement that domain.
- Controllers must not directly mutate AI behavior state in EDM. Queue behavior messages instead.
- UI-facing values are fine, but GameStates should remain responsible for deciding when and how to render UI. Reusable gameplay HUD flow (vitals, target, hotbar, harvest widget) belongs on `HudController`; session chrome stays on the state.
- Render-focused controllers such as `ResourceRenderController` live in `controllers/render/`; state-owned render helpers should still follow the same registry lifecycle when they are registry-managed.
