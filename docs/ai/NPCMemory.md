# NPC Memory

## Overview

NPC memory is stored in EDM and consumed by AI-layer logic. It tracks remembered entities, locations, emotional state, and combat/social history.

Primary data lives in `NPCMemoryData` and related memory entry structures inside `EntityDataManager`.

## What EDM Owns

EDM owns storage for:

- memory entries
- emotional state values
- location history
- combat totals such as damage dealt/received
- last attacker / last target bookkeeping
- `PersonalityTraits` and `NPCMemoryData::selectorCooldown` (Slice 7; persists across behavior changes; cleared in `NPCMemoryData::clear`)

EDM should remain a storage and aggregation layer.

## What AI Owns

AI-layer behavior code owns interpretation:

- witnessed-combat falloff and alert/flee decision policy
- alert/fear/aggression responses
- emotional **decay** in the AI batch fused loop (`edm.updateEmotionalDecay`)
- selector cooldown arming/ticking and retaliation keep-window policy (`RETALIATION_KEEP_SECONDS`); controllers never clear `lastAttacker`
- personality scale on AI-owned emotion deltas (`Behaviors::scaleEmotionDelta`)
- witnessed allied fear contagion (`Behaviors::applyFearContagion` pull, `Behaviors::pushFearContagionToHibernated` for 0 Hz receivers)

`recordCombatEvent()` is personality-agnostic and does not write emotions. `modifyEmotions`, decay, and `CALM_DOWN` stay unscaled storage. Social writes in `AIManager::applySocialInteraction` and contagion fear gains scale with `scale = 1.5 - personality.getEffectiveResilience(classResilience)` (average traits yield `1.0`; loyalty does not enter). Contagion reads allied `emotions.fear` within `HOSTILE_ENGAGE_RANGE` (250 px, not detection-scaled). Pull and the Hibernated gather use `walkAlliedInRadius`, which keeps `scanAlliedInRadius` membership on the live grid or the empty-grid faction walk. Pull and push do not require faction-index emit order. The main thread publishes a fear snapshot before Active and coarse batches; the snapshot is sized to the EDM hot-data slot span (`getHotDataArray().size()`) and filled from live registered indices with memory. Workers read that snapshot and write only their own fear. After producing batches join, the write skips tracked actors and this step's stamped sources, writes anonymous Hibernated receivers, and does not wake them. Active pull uses the selector 8-way stagger with `effectiveDt = deltaTime * 8`. The coarse step uses that step's `dt`. Personality **does** scale Slice 7 selector flee/attack/home weights (bravery, aggression, loyalty).

## Common Flows

### Direct combat

`EventManager` performs the built-in `DamageEvent` result and records factual
combat data through EDM. `EntityDataManager::recordCombatEvent()` updates combat
totals, last attacker/target bookkeeping, and memory entries only; it does not
own behavior policy.

Behavior executors read memory and character state during `AIManager::update()`
and decide how emotions or behavior messages should affect the NPC.

### Witnessed combat

Witnessed combat is represented as memory data in EDM and interpreted by the
behavior layer. Distance falloff, composure, panic, guard alerts, and other
responses are behavior policy, not EDM storage policy.

### Social interactions

`SocialController` writes gifts, trade, theft, and other interactions into memory-backed relationship flows. `AIManager::applySocialInteraction` records the memory and scales the emotion deltas; controllers do not write emotion fields.

## Persistence

Tracked humanoid memory survives a play save on the version-10 memory tail ([SaveGameManager](../managers/SaveGameManager.md)). Capture and restore live in WorldPopulation ([World Population](../world/WorldPopulation.md)). `EntityDataManager::restoreMemoryData` writes the rebound facts and the overflow sidecar. `NPCMemoryData` stays 448 B. Persist layout lives on the save blob.

Persisted facts are emotions, personality, six inline memories, `memoryCount`, `nextInlineSlot`, overflow (cap 50), `lastAttacker` and `lastTarget`, `lastCombatTime`, damage totals, `combatEncounters`, and location history. `selectorCooldown` and `lastDecayTime` stay runtime. Restore leaves them at 0, sets `FLAG_VALID`, sets `FLAG_HAS_OVERFLOW` from the restored overflow, and recomputes `memoryCount` from inline valid entries plus overflow size.

Relationship stays `Behaviors::getRelationshipLevel`: emotions plus inline Interaction rows whose `subject` equals the queried handle, clamped to `[-1, 1]`. Standing and wildlife scores stay out of that query.

Witnessed-harm persist is restored `emotions.fear` and victim combat facts (`DamageReceived` / `DamageDealt` rows, rebound `lastAttacker` / `lastTarget`, `lastCombatTime`, and combat totals). Production does not write `WitnessedCombat` or `WitnessedDeath`. Personality is restored. Versions 1–9 load with factory-fresh memory: empty emotions, no player Interaction rows, and the factory personality roll plus class bias.

## Testing Coverage

Dedicated memory coverage lives in `tests/managers/NPCMemoryTests.cpp`, including:

- structure/layout assumptions
- add/find memory behavior
- emotional state decay and clamping
- combat statistics (personality-agnostic totals; emotions unchanged)
- unscaled `modifyEmotions` storage
- cleanup and state transition handling
- `restoreMemoryData` gift facts, rebound player subject, combat and fear, and factory selector/decay
- `sizeof(NPCMemoryData) == 448`
