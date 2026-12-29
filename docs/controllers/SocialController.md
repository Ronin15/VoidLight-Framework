# SocialController

**Code:** `include/controllers/social/SocialController.hpp`, `src/controllers/social/SocialController.cpp`

## Overview

`SocialController` owns player-facing social interactions with NPCs. It has two major roles:

- merchant trading
- relationship, memory, and crime reporting flows

It is state-scoped and updateable because trade UI pricing and the open merchant list refresh while a session is open. Restock of that merchant pack is `RestockController` ([RestockController](RestockController.md)). This controller stays player merchant trade.

## Trading API

### Session Management

```cpp
bool openTrade(EntityHandle npcHandle);
void closeTrade();
void handleTradeInput(const InputManager& inputMgr);
bool isTrading() const;
EntityHandle getMerchantHandle() const;
```

### Selection and Transactions

```cpp
void selectMerchantItem(size_t index);
void selectPlayerItem(size_t index);
void setQuantity(int qty);
TradeResult executeBuy();
TradeResult executeSell();
```

### Price / Relationship Queries

```cpp
float getCurrentBuyPrice() const;
float getCurrentSellPrice() const;
std::string getCurrentTradeRelationshipDescription() const;
float getCurrentTradePriceModifier() const;
float getRelationshipLevel(EntityHandle npcHandle) const;
int8_t getPlayerFactionStanding(uint8_t faction) const;
float getPriceModifier(EntityHandle npcHandle) const;
bool willRefuseTrade(EntityHandle npcHandle) const;
std::string getRelationshipDescription(EntityHandle npcHandle) const;
```

## Social / Crime API

```cpp
bool tryGift(EntityHandle npcHandle, ResourceHandle itemHandle, int quantity = 1);
void recordInteraction(EntityHandle npcHandle, InteractionType type, float value = 0.0f);
void reportTheft(EntityHandle thief, EntityHandle victim, ResourceHandle stolenItem, int quantity = 1);
void alertNearbyGuards(const Vector2D& location, EntityHandle criminal);
```

## Runtime Behavior

- `openTrade()` validates that the NPC exists, is a merchant, and is willing to trade.
- Merchant and player inventories are read from EDM-backed inventory indices.
- Trade UI is created through `UIManager`; price display and selection highlights are controller-managed.
- Buying and selling update inventory, gold, and relationship/memory state. `tryBuy` / `trySell` read and write the live merchant pack.
- While a trade session is open, `update` closes the session if the merchant handle is stale. With a live merchant inventory it copies merchant slots into reusable `m_merchantSlotScratch` (`getInventorySlots`) and compares summed live quantities to `m_merchantItems`. Unchanged stock skips the rebuild. A restock that changes that merchant pack rebuilds `m_merchantItems`, the trade list UI, and the current selection. `closeTrade` `clear()`s the scratch and keeps capacity.
- Theft reporting records negative interaction state, fires event traffic, and alerts nearby guards.
- After the existing memory write, `reportTheft` routes by thief kind. A player thief calls `AIManager::recordPlayerIncident(Theft, thief, victim)` (humanoid standing with the victim's faction, or that Monster/Animal's creature score, drops by `PLAYER_STANDING_THEFT_DELTA`; the stance table is untouched). A valid NPC thief of a different faction calls `AIManager::worsenStance(victimFaction, thiefFaction)` only (directed; does not write the reverse cell). A same-faction NPC thief or an invalid thief writes neither.
- `recordGift` calls `AIManager::recordPlayerIncident(Gift, player, npc)` (humanoid standing or that creature's score `+PLAYER_STANDING_GIFT_DELTA`); it never writes the stance table.
- `getPlayerFactionStanding(faction)` reads `AIManager::getPlayerStanding` for the controller's player. A standing change that crosses a relation threshold emits `StanceChanged` with `isTowardPlayer()`. All writes run on the main thread.

## GamePlayState Integration

Settlement merchants are spawned at world load by `WorldPopulation` /
`spawnNpc` (GeneralMerchant, factory Idle). `EventManager::spawnMerchant`
remains event sugar over `NPCSpawnEvent` → `spawnNpc` for scripted/runtime
spawns; GamePlayState does not bootstrap via `spawnMerchant`. During gameplay,
`Interact` prioritizes merchant trading first, then nearby container open,
inventory pickup, then harvesting.

While a trade session is open, trade input is modal:

- `handleTradeInput(inputMgr)` consumes menu-style commands for pane switching, item selection, quantity adjustment, confirm, and cancel.
- quantity step shortcuts still use raw `-` / `+` key handling; they are not
  separate rebindable commands yet.
- normal gameplay input such as attack, pickup, and pause-sensitive UI interaction should not run through the usual path until the trade session closes.
- pause/exit paths call `closeTrade()` so state-owned UI does not survive transition cleanup.

## Data Dependencies

- merchant capability comes from NPC character data loaded from `classes.json`
- trade inventory is an EDM inventory. Restock writes that same merchant pack; this controller does not own restock policy
- relationship and emotional changes are backed by NPC memory data
- nearby guard queries reuse an internal buffer and route through AI/EDM helpers

## NPC Class Fields

The data-driven NPC class schema matters for this controller:

- `isMerchant`
- `emotionalResilience`
- `startingItems`

These drive who can trade, how NPCs react emotionally, and what merchants start with.
