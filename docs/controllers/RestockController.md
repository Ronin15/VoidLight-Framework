# RestockController

**Code:** `include/controllers/social/RestockController.hpp`, `src/controllers/social/RestockController.cpp`

## Overview

`RestockController` owns restock logic and the restock registry. A restock row names which harvested handles a merchant accepts and the stock ceiling. `SocialController` stays player merchant trade and still reads the live merchant inventory ([SocialController](SocialController.md)).

EDM stores the short-lived pending facts ([EntityDataManager](../managers/EntityDataManager.md)). Managers write those facts after a landed forage yield. They do not include `RestockController`. Drain, merchant match, ceiling, and transfer run on this controller, on the main thread.

There is no new manager and no shop ledger. Stock is the merchant EDM inventory.

## Registry

`subscribe()` loads `res/data/restock.json` through `JsonReader`. Each row needs a string `id`. Ceiling entries resolve through `ResourceTemplateManager::getHandleById`. An invalid handle or a non-positive quantity is skipped. A missing file leaves the registry empty. `setSubscribed(true)` still runs.

The live authored row is `village_merchant`:

| Handle | Ceiling |
| --- | --- |
| `wood` | 25 |
| `iron_ore` | 20 |

Lookup is by row id. Drain applies `village_merchant` to a live `isNPCMerchant` in the forager settlement. It does not key by class id or actor handle, and it does not branch on `GeneralMerchant`. A missing row means no restock. A later merchant type that needs different handles adds another named row. Tests may replace or clear rows in memory with `setRows` / `clearRows`.

## Drain

`RestockController` implements `IUpdatable`. `GamePlayState::update` runs `m_controllers.updateAll` ([GamePlayState](../gameStates/GamePlayState.md)). `update` copies EDM pending records into `m_pendingScratch` and returns immediately when that copy is empty. Otherwise it clears the EDM queue, walks NPCs once, and processes each record.

Drain is main-thread only. Workers do not restock. An empty queue does no NPC walk.

For each pending record:

1. Generation-check the forager handle. A stale or dead forager drops the record.
2. Settlement is `WorldManager::findSettlementAtPixel` at the forager's current position. If that misses and a need entry exists, the same query uses `need.home`. No settlement drops the record. The yield stays with the forager.
3. `collectSettlementMerchants` walks `getIndicesByKind(EntityKind::NPC)` once per non-empty drain and keeps live `isNPCMerchant` indices in `m_merchantScratch`, including Background and Hibernated merchants.
4. `merchantForSettlement` keeps merchants whose position is inside that settlement (`SettlementRecord::containsPixel`) and picks the lowest EDM index.
5. If that merchant handle equals the forager, skip. The yield is already in that pack.
6. If the registry has no `village_merchant` row, skip.
7. If the yielded handle is not on that row (`ceilingFor` returns 0), skip.

Merchant identity is `EDM::isNPCMerchant`: NPC, `CharacterData::isMerchant()`, and `hasInventory()`.

## Transfer

Transfer uses existing EDM inventory APIs. Gold is untouched.

```text
moveQty = min(landed, ceiling - merchant stock, forager held)
```

A non-positive `moveQty` skips. `canAddToInventory` must accept `moveQty` on the merchant pack. Then `transferInventoryItem` moves that quantity. A failed add or a merchant already at the ceiling leaves the yield with the forager. A partial ceiling transfer moves only the room under the ceiling and leaves the remainder on the forager.

A successful transfer dispatches deferred `ResourceChangeEvent` reason `"restocked"` for the forager and the merchant when the quantity actually changed.

Shed units already left the forager before the yield landed. Drain moves the landed yield only ([Behavior Modes](../ai/BehaviorModes.md)).

## Lifecycle

`GamePlayState::enter` adds this controller immediately before `SocialController`, then enables EDM restock recording. `subscribeAll` loads the rows. The next play `update` drains records queued by that frame's harvest commits.

Both `GamePlayState::exit` paths disable recording and `clearRestockPending` before `m_controllers.clear()`. EDM `prepareForStateTransition` / `clean` and `AIManager::prepareForStateTransition` / `clean` also clear leftover records.

Pause stacks `PauseState`, so play `update` does not run. The queue waits. Resume drains on the next play update.

Player wild harvest stays `HarvestController` and does not queue restock ([HarvestController](HarvestController.md)). Fishing and farming domains do not exist yet; later commits can append the same EDM records.

## Related Docs

- [SocialController](SocialController.md)
- [GamePlayState](../gameStates/GamePlayState.md)
- [EntityDataManager](../managers/EntityDataManager.md)
- [AIManager](../ai/AIManager.md)
- [Behavior Modes](../ai/BehaviorModes.md)
