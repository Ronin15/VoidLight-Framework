/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef BEHAVIOR_EXECUTORS_HPP
#define BEHAVIOR_EXECUTORS_HPP

/**
 * @file BehaviorExecutors.hpp
 * @brief Data-oriented behavior execution functions (no virtual dispatch)
 *
 * This file provides free functions for executing AI behaviors. Each behavior
 * type has an execute function that takes a BehaviorContext and its config.
 *
 * Benefits over virtual dispatch:
 * - No vtable lookup overhead
 * - Better cache locality (configs stored contiguously in EDM)
 * - Switch-based dispatch is branch-predicted after first iteration
 * - Easier to add SIMD optimization in the future
 *
 * All state is stored in EDM's BehaviorData union.
 * All config is stored in EDM's BehaviorConfigData union.
 */

#include "ai/AICommandBus.hpp"
#include "ai/BehaviorCommonState.hpp" // For BehaviorData, PathData
#include "ai/BehaviorConfig.hpp"
#include "ai/BehaviorStateData.hpp"
#include "ai/EnvironmentModifiers.hpp"
#include "ai/FactionStance.hpp"
#include "managers/EntityDataTypes.hpp" // For TransformData, EntityHotData, CharacterData, KnockbackData, NPCMemoryData
#include "managers/EventManager.hpp" // For EventManager::DeferredEvent
#include "managers/SparseSidecar.hpp" // For SparseSidecar<KnockbackData>, SparseSidecar<NpcNeedData>
#include "world/HarvestCommit.hpp" // For HARVEST_RANGE (shared forage reach)
#include "world/WorldData.hpp" // For VILLAGE_RADIUS, TILE_SIZE (merchant forage leash)
#include <array>
#include <cstdint>
#include <span>
#include <vector>

/**
 * @brief One available harvestable in AIManager's frame snapshot
 *
 * Built on the main thread by AIManager (only when the WRM harvestable version
 * changes) and handed to workers through HarvestableSnapshotView. Workers never
 * query WorldResourceManager.
 */
struct HarvestableSnapshotEntry {
    Vector2D position{0.0f, 0.0f};
    EntityHandle handle{};
    uint32_t staticIndex{UINT32_MAX};
};

/**
 * @brief Read-only, grid-bucketed view of AIManager's harvestable snapshot
 *
 * Entries are grouped by CELL_SIZE cell (row-major from origin) and sorted by
 * ascending staticIndex inside each cell; cellStarts holds cols * rows + 1
 * offsets into entries. A SCARCITY_RADIUS query touches at most 3x3 cells, and
 * a target is validated by binary search inside its own cell. Positions outside
 * the grid clamp to the edge cells, so builder and readers agree on every cell.
 */
struct HarvestableSnapshotView {
    static constexpr float CELL_SIZE = VoidLight::HarvestCommit::SCARCITY_RADIUS;

    std::span<const HarvestableSnapshotEntry> entries{};
    std::span<const uint32_t> cellStarts{};
    Vector2D origin{0.0f, 0.0f};
    uint32_t cols{0};
    uint32_t rows{0};

    [[nodiscard]] bool empty() const noexcept { return entries.empty(); }

    // Requires !empty().
    [[nodiscard]] uint32_t cellColumn(float x) const noexcept {
        return clampCell((x - origin.getX()) / CELL_SIZE, cols);
    }
    [[nodiscard]] uint32_t cellRow(float y) const noexcept {
        return clampCell((y - origin.getY()) / CELL_SIZE, rows);
    }

private:
    [[nodiscard]] static uint32_t clampCell(float cell, uint32_t count) noexcept {
        if (!(cell > 0.0f)) {
            return 0;
        }
        const float last = static_cast<float>(count - 1);
        return cell >= last ? count - 1 : static_cast<uint32_t>(cell);
    }
};

/**
 * @brief Context passed to behavior execution functions
 *
 * Provides lock-free access to entity state during behavior execution.
 * Pre-populated by AIManager before each behavior update.
 */
struct BehaviorContext {
    TransformData& transform; // Direct read/write access (lock-free)
    EntityHotData& hotData; // Entity metadata (halfWidth, halfHeight, etc.)
    EntityHandle::IDType entityId; // For staggering calculations
    size_t edmIndex; // EDM index for vector-based state storage (contention-free)
    float deltaTime;

    // Player info cached once per update batch - avoids lock contention in behaviors
    EntityHandle playerHandle; // Cached player handle (no lock needed)
    Vector2D playerPosition; // Cached player position (no lock needed)
    Vector2D playerVelocity; // Cached player velocity (for movement detection)
    bool playerValid{false}; // Whether player is valid this frame

    // Pre-fetched EDM data - avoids repeated Instance() calls in behaviors
    BehaviorData& sharedState; // Slimmed shared header (flags, moveSpeed, crowd cache, message queue)
    PathData* pathData{nullptr}; // Optional: some behaviors support direct movement fallback
    NPCMemoryData& memoryData; // Guaranteed valid for NPC behavior execution
    const CharacterData& characterData; // Guaranteed valid for behavior execution

    // World bounds cached once per frame - avoids WorldManager::Instance() calls in behaviors
    float worldMinX{0.0f};
    float worldMinY{0.0f};
    float worldMaxX{0.0f};
    float worldMaxY{0.0f};
    bool worldBoundsValid{false}; // Whether world bounds are available

    // Game time cached once per frame - absolute time for memory timestamps, encounter logging,
    // and future combat timing comparisons. Not currently consumed by behaviors but available
    // for systems that need absolute time (e.g., MemoryEntry timestamps).
    float gameTime{0.0f};

    // Const-ref to AIManager's directed stance row for this entity's faction, or
    // kNeutralFactionStanceRow when the faction is out of range. FactionStance{}
    // is Allied — never default-construct a local row and never pass a temporary.
    const std::array<FactionStance, kFactionStanceRowSize>& factionStanceRow;
    // True when this entity's faction is Hostile toward the player (standing-derived,
    // filled by AIManager on the main thread before batches). The player has no
    // faction; never look the player up in factionStanceRow.
    bool hostileTowardPlayer{false};
    bool hasHostileInRow{false};

    // Pre-fetched knockback sidecar — worker threads call knockback.get(edmIndex) for O(1)
    // presence check without touching EntityDataManager::Instance().
    // Reference (not pointer) because a BehaviorContext is always constructed with the
    // process-wide sidecar — null has no meaning here and AGENTS.md forbids nullable accessors.
    SparseSidecar<KnockbackData>& knockback;

    // Pre-fetched survival need sidecar. Workers access only their own entry via
    // needs.get(edmIndex); entries are created/removed on the main thread only.
    SparseSidecar<NpcNeedData>& needs;

    // Frame-cached environment scales from AIManager (main thread). Copied by
    // value into processBatch; workers must not call GameTimeManager or WeatherController.
    EnvironmentSnapshot envSnapshot{};

    // Read-only harvestable snapshot (main-thread built, immutable while batches run).
    HarvestableSnapshotView harvestables{};

    BehaviorContext(TransformData& t, EntityHotData& h, EntityHandle::IDType id, size_t idx, float dt,
        EntityHandle pHandle, const Vector2D& pPos, const Vector2D& pVel, bool pValid,
        BehaviorData& bData, PathData* pData, NPCMemoryData& mData,
        const CharacterData& cData,
        float wMinX, float wMinY, float wMaxX, float wMaxY, bool wBoundsValid,
        float gTime,
        const std::array<FactionStance, kFactionStanceRowSize>& stanceRow,
        bool hostileTowardPlayerFlag,
        bool hostileInRow,
        SparseSidecar<KnockbackData>& kbSidecar,
        SparseSidecar<NpcNeedData>& needSidecar,
        EnvironmentSnapshot env = {},
        const HarvestableSnapshotView& harvestableView = {})
        : transform(t), hotData(h), entityId(id), edmIndex(idx), deltaTime(dt), playerHandle(pHandle), playerPosition(pPos), playerVelocity(pVel), playerValid(pValid), sharedState(bData), pathData(pData), memoryData(mData), characterData(cData), worldMinX(wMinX), worldMinY(wMinY), worldMaxX(wMaxX), worldMaxY(wMaxY), worldBoundsValid(wBoundsValid), gameTime(gTime), factionStanceRow(stanceRow), hostileTowardPlayer(hostileTowardPlayerFlag), hasHostileInRow(hostileInRow), knockback(kbSidecar), needs(needSidecar), envSnapshot(env), harvestables(harvestableView) {
    }
};

// ============================================================================
// BEHAVIOR MESSAGE IDs
// ============================================================================

/**
 * @brief Message IDs for behavior-specific commands
 *
 * Queue via queueBehaviorMessage() (main thread) or deferBehaviorMessage()
 * (worker threads). AIManager commits them before behavior execute.
 */
namespace BehaviorMessage {
// Attack messages
constexpr uint8_t ATTACK_TARGET = 1; // Force attack on explicit target
constexpr uint8_t RETREAT = 2; // Allies retreat when nearby attacker retreats
constexpr uint8_t RANGED_ATTACK_FAILED = 3; // Re-evaluate positioning/equipment after ranged failure

// Flee messages
constexpr uint8_t PANIC = 10; // Witness lethal combat — force flee
constexpr uint8_t CALM_DOWN = 11; // Guard all-clear — reduce fear

// Distress messages
constexpr uint8_t DISTRESS = 20; // Victim/fleeing entity calls nearby guards — force SUSPICIOUS

// Guard messages
constexpr uint8_t RAISE_ALERT = 22; // Guard/civilian under attack — force HOSTILE
}

// ============================================================================
// KNOCKBACK TUNING CONSTANTS
// ============================================================================

namespace Knockback {
// Number of fixed-timestep frames a knockback impulse is applied.
// This is a frame count, not seconds — see EntityHotData::knockbackFrames.
inline constexpr int FRAMES = 8;
// Per-frame decay factor applied to the knockback impulse components.
inline constexpr float DECAY = 0.7f;
}

namespace Behaviors {

// ============================================================================
// BEHAVIOR TUNING CONSTANTS
// ============================================================================

// Seconds since the most recent combat event before an NPC is no longer
// considered "in combat" for behavior-layer decisions (pathfinding priority,
// alertness, etc.). Lives here, not on NPCMemoryData: EDM holds state
// (`lastCombatTime`), policy decisions live in the behavior layer.
constexpr float COMBAT_TIMEOUT_SECONDS = 5.0f;

// Re-engage radius for Idle/Wander/Patrol/Forage/Chase (tryEngageHostileInRange)
// and the floor of Attack's acquisition range
// (max(attackRange * TARGET_SCAN_RANGE_MULTIPLIER, this)). Both are multiplied
// by ctx.envSnapshot.detectionScale; nothing acquires beyond that range.
constexpr float HOSTILE_ENGAGE_RANGE = 250.0f;

[[nodiscard]] bool coarseFleeBeatsAttack(const NPCMemoryData& memory,
    const CharacterData& character, float cautionScale);

// Survival need policy (civilian Idle/Wander NPCs). EDM stores NpcNeedData only.
// Need pressure growth per second; reaches the forage threshold after ~126 s.
inline constexpr float NEED_PRESSURE_PER_SECOND = 1.0f / 180.0f;
// Pressure at which Idle/Wander consider switching to Forage.
inline constexpr float FORAGE_ENTER_THRESHOLD = 0.7f;
// Base retry cooldown (s) after a failed forage attempt; doubles per failure.
inline constexpr float FORAGE_RETRY_COOLDOWN = 15.0f;
// Backoff cap: FORAGE_RETRY_COOLDOWN << 4 = 240 s.
inline constexpr uint8_t FORAGE_MAX_BACKOFF_SHIFT = 4;
// Arrival tolerance for a stalled forager and the main-thread commit reach check.
inline constexpr float FORAGE_STALL_REACH = 1.5f * VoidLight::HarvestCommit::HARVEST_RANGE;
// Rejected commits / far stalls one Forage episode tolerates before it backs off
// and returns to its origin role.
inline constexpr uint8_t FORAGE_MAX_FAILED_ATTEMPTS = 3;
// New need entries start with up to this many seconds of pressure (deterministic
// per entity) so NPCs created together do not reach the threshold on one frame.
inline constexpr float NEED_ENTRY_STAGGER_SECONDS = 30.0f;
// Merchants forage only within this distance of their need-entry home anchor
// (px): one settlement radius (VILLAGE_RADIUS 12 tiles * TILE_SIZE 32 = 384).
// Other roles are unleashed (0).
inline constexpr float MERCHANT_FORAGE_LEASH_RADIUS =
    static_cast<float>(VoidLight::VILLAGE_RADIUS) * VoidLight::TILE_SIZE;

// Slice 7 autonomous selector (cross-behavior preemption in the fused loop).
inline constexpr float SELECTOR_HYSTERESIS = 0.15f;
inline constexpr float SELECTOR_COOLDOWN_SECONDS = 2.0f;
inline constexpr float RETALIATION_KEEP_SECONDS = COMBAT_TIMEOUT_SECONDS;
inline constexpr uint64_t SELECTOR_STAGGER_MOD = 8;

// Slice 14 fear contagion. Witnessed allied fear closes this fraction of the
// gap per second. Radius is HOSTILE_ENGAGE_RANGE (not detection-scaled).
inline constexpr float FEAR_CONTAGION_RATE = 0.5f;

/**
 * @brief Scale an AI-owned emotion delta by personality and class resilience.
 *
 * resilience = personality.getEffectiveResilience(classResilience)
 * scale      = 1.5f - resilience
 * Loyalty does not enter the scale. Negative deltas use the same scale.
 * EDM modifyEmotions, recordCombatEvent, decay, and CALM_DOWN stay unscaled.
 */
[[nodiscard]] float scaleEmotionDelta(const PersonalityTraits& personality,
    float classResilience, float rawDelta);

/**
 * @brief Pull allied fear onto this creature (worker-safe, own memory only).
 *
 * Walks allied neighbors within HOSTILE_ENGAGE_RANGE. Skips self, dead,
 * unregistered, missing memory, faction >= MAX_FACTIONS, or AIManager down.
 * Neighbor fear comes from the snapshot published on the main thread before
 * the producing batches. When neighbor max fear exceeds self fear, writes
 * scaleEmotionDelta(..., FEAR_CONTAGION_RATE * gap * effectiveDt) to self.
 * Does not change tier, behavior, or need.
 */
void applyFearContagion(size_t edmIndex, float effectiveDt);

/**
 * @brief Main-thread 0 Hz receive after producing batches join.
 *
 * Walks sources. When staggerActive, only sources matching the selector
 * 8-way stagger for frameCounter produce. Writes only anonymous Hibernated
 * allied receivers in HOSTILE_ENGAGE_RANGE whose fear is below the source,
 * using the receiver's personality and class resilience. Tracked Hibernated
 * creatures pull on their far visit and are not written here. A creature
 * that took this coarse step is not written. Does not wake, retier, or
 * change need, selector, or behavior. Gather may thread; it does not learn,
 * reset, or hill-climb SystemType::BackgroundSim.
 */
void pushFearContagionToHibernated(std::span<const size_t> sources, float effectiveDt,
    uint64_t frameCounter, bool staggerActive);

/**
 * @brief Initialize a newly created need entry (main thread)
 *
 * Seeds pressure with a deterministic per-entity offset of up to
 * NEED_ENTRY_STAGGER_SECONDS of growth, so a batch of NPCs created on the same
 * frame crosses FORAGE_ENTER_THRESHOLD spread over that window. Stores `home`
 * as the forage leash anchor and sets leashRadius to
 * MERCHANT_FORAGE_LEASH_RADIUS for merchants (CharacterData::isMerchant()),
 * 0 (unleashed) otherwise.
 */
void seedNeed(NpcNeedData& need, EntityHandle::IDType entityId, const Vector2D& home,
    const CharacterData& charData);

/**
 * @brief Abandon a Forage episode whose yield cannot fit the inventory (main thread)
 *
 * Called by AIManager::commitQueuedHarvests() when consumeForHarvest cannot
 * free the yield, before any depletion. A capacity miss that sheds successfully
 * commits instead. Sets the retry cooldown to the backoff cap
 * (FORAGE_RETRY_COOLDOWN << FORAGE_MAX_BACKOFF_SHIFT), counts a failure, and
 * restores the assign-time home role via restoreHomeRole. Pressure is not reset.
 */
void abandonForageInventoryFull(size_t edmIndex, NpcNeedData& need);

/**
 * @brief Shed Material so a pending harvest yield can fit (main thread)
 *
 * Called by AIManager::commitQueuedHarvests() when canAddToInventory rejects
 * `required` (max of the node's yield). Sheddable slots are
 * ResourceCategory::Material; unknown handles are Item and stay. Removes
 * min(held, required) of a Material yield first, then whole other Material
 * slots (smallest quantity, lowest index on a tie) until the yield fits or
 * no such slot remains. Does not emit events, switch behavior, or commit.
 *
 * When the yield fits and at least one unit was removed, returns true with
 * one InventoryResourceChange per removal and leaves need unchanged. When
 * the yield already fits and nothing was removed, returns true with an empty
 * list. When the yield still does not fit, restores every removal in reverse
 * via restoreHarvestShed and returns false with an empty list. A failed
 * restore is logged; outChanges then holds only the units that stayed
 * removed, and the return is true only if the yield then fits.
 */
[[nodiscard]] bool consumeForHarvest(size_t edmIndex, uint32_t inventoryIndex,
    VoidLight::ResourceHandle yieldResource, int required,
    std::vector<InventoryResourceChange>& outChanges);

/**
 * @brief Restore a forage shed into the same inventory (main thread)
 *
 * Reverse-adds each oldQuantity - newQuantity. On full success clears
 * changes and returns true. On failure logs, rewrites changes to one entry
 * per handle for units that stayed removed (now + stuck, now), and returns
 * false. Does not emit events, write need, or call HarvestCommit.
 */
[[nodiscard]] bool restoreHarvestShed(size_t edmIndex, uint32_t inventoryIndex,
    std::vector<InventoryResourceChange>& changes);

/**
 * @brief Count down NPCMemoryData::selectorCooldown (every entity, every frame).
 */
void tickSelectorCooldown(NPCMemoryData& memory, float dt);

/**
 * @brief True when the Slice 6 forage candidate filter finds a node in range.
 *
 * Same filter as shouldStartForage / Forage Searching (SCARCITY_RADIUS, reserve,
 * leash). Requires a need entry on ctx.
 */
[[nodiscard]] bool hasForageCandidate(const BehaviorContext& ctx);

/**
 * @brief Restore the assign-time home role/config (Slice 7 Forage exit owner).
 *
 * Enqueues switchBehavior with AIManager::getHomeConfig. Falls back to
 * need.returnBehavior when homeRole is None / no storage, else Idle default.
 */
void restoreHomeRole(size_t edmIndex);

/**
 * @brief Staggered cross-behavior preemption (flee / attack / forage / home).
 *
 * Called from AIManager::processBatch after tickNeed and context build, before
 * execute*, on the Active 8-way stagger (edmIndex % 8 == frameCounter % 8).
 * Also called from the BackgroundSimulationManager coarse step on every
 * visited creature. May enqueue a transition;
 * in-behavior switches remain same-frame competitors (latest sequence wins).
 * @return true if a transition was enqueued
 */
[[nodiscard]] bool selectBehaviorIfNeeded(BehaviorContext& ctx);

/**
 * @brief Advance an NPC's survival need by one tick (worker-safe, own entry only)
 *
 * Grows pressure by NEED_PRESSURE_PER_SECOND * dt (clamped to 1) and counts the
 * retry cooldown down. Never switches behavior; Forage entry is decided inside
 * the Idle/Wander executors.
 */
void tickNeed(NpcNeedData& need, float deltaTime);

/**
 * @brief Decide whether an Idle/Wander civilian should start foraging (worker-safe)
 *
 * Requires a need entry with pressure >= FORAGE_ENTER_THRESHOLD and no active
 * retry cooldown. Looks for a candidate in ctx.harvestables within
 * HarvestCommit::SCARCITY_RADIUS that keeps at least NPC_HARVEST_RESERVE other
 * nodes within SCARCITY_RADIUS of itself (the same rule HarvestCommit enforces)
 * and, for a leashed need entry, lies within leashRadius of need.home.
 * With a candidate it records currentType as the need's returnBehavior and
 * enqueues a switch to Forage. Otherwise it applies the exponential retry
 * backoff so an exhausted area does not cause Forage churn.
 * @param ctx Behavior context of the executing NPC
 * @param currentType Behavior to resume after foraging (Idle or Wander)
 * @return true if a switch to Forage was enqueued (caller should return)
 */
bool shouldStartForage(BehaviorContext& ctx, BehaviorType currentType);

/**
 * @brief Nearest snapshot harvestable that passes the forage filter.
 * @return Snapshot index, or SIZE_MAX when none qualifies.
 */
[[nodiscard]] size_t findForageTarget(const HarvestableSnapshotView& view,
    const Vector2D& position, float radius, EntityHandle exclude,
    const NpcNeedData& need);

/**
 * @brief True when the snapshot still holds the forage target.
 */
[[nodiscard]] bool isTargetAvailable(const HarvestableSnapshotView& view,
    const Vector2D& targetPos, uint32_t staticIndex, EntityHandle handle);

/**
 * @brief Coarse forage advance without executeForage or a path request.
 *
 * Searching honors searchCooldown then findForageTarget. Moving retargets an
 * unavailable node, enters Harvesting inside HARVEST_RANGE, otherwise sets
 * straight-line velocity toward targetPos. Harvesting accumulates harvestTimer
 * and enqueues harvest at harvestDuration. AwaitingCommit fails the attempt.
 * Workers only enqueue. Does not integrate position.
 */
void advanceCoarseForage(BehaviorContext& ctx, const VoidLight::ForageBehaviorConfig& config,
    VoidLight::ForageStateData& state);

// ============================================================================
// EXECUTION FUNCTIONS (one per behavior type)
// ============================================================================

/**
 * @brief Execute Idle behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Idle behavior configuration
 * @param state Mutable idle variant state from the dense state pool
 */
void executeIdle(BehaviorContext& ctx, const VoidLight::IdleBehaviorConfig& config, VoidLight::IdleStateData& state);

/**
 * @brief Execute Wander behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Wander behavior configuration
 * @param state Mutable wander variant state from the dense state pool
 */
void executeWander(BehaviorContext& ctx, const VoidLight::WanderBehaviorConfig& config, VoidLight::WanderStateData& state);

/**
 * @brief Execute Chase behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Chase behavior configuration
 * @param state Mutable chase variant state from the dense state pool
 */
void executeChase(BehaviorContext& ctx, const VoidLight::ChaseBehaviorConfig& config, VoidLight::ChaseStateData& state);

/**
 * @brief Execute Patrol behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Patrol behavior configuration
 * @param state Mutable patrol variant state from the dense state pool
 */
void executePatrol(BehaviorContext& ctx, const VoidLight::PatrolBehaviorConfig& config, VoidLight::PatrolStateData& state);

/**
 * @brief Execute Guard behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Guard behavior configuration
 * @param state Mutable guard variant state from the dense state pool
 */
void executeGuard(BehaviorContext& ctx, const VoidLight::GuardBehaviorConfig& config, VoidLight::GuardStateData& state);

/**
 * @brief Execute Attack behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Attack behavior configuration
 * @param state Mutable attack variant state from the dense state pool
 */
void executeAttack(BehaviorContext& ctx, const VoidLight::AttackBehaviorConfig& config, VoidLight::AttackStateData& state);

/**
 * @brief Execute Flee behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Flee behavior configuration
 * @param state Mutable flee variant state from the dense state pool
 */
void executeFlee(BehaviorContext& ctx, const VoidLight::FleeBehaviorConfig& config, VoidLight::FleeStateData& state);

/**
 * @brief Execute Follow behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Follow behavior configuration
 * @param state Mutable follow variant state from the dense state pool
 */
void executeFollow(BehaviorContext& ctx, const VoidLight::FollowBehaviorConfig& config, VoidLight::FollowStateData& state);

/**
 * @brief Execute Forage behavior logic
 * @param ctx Pre-populated BehaviorContext with EDM references
 * @param config Forage behavior configuration
 * @param state Mutable forage variant state from the dense state pool
 */
void executeForage(BehaviorContext& ctx, const VoidLight::ForageBehaviorConfig& config, VoidLight::ForageStateData& state);

// ============================================================================
// INITIALIZATION FUNCTIONS (called when behavior assigned)
// ============================================================================

/**
 * @brief Initialize Idle behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Idle behavior configuration
 * @param state Mutable idle state slot from the dense pool (already pushed by reassignBehaviorConfig)
 */
void initIdle(size_t edmIndex, const VoidLight::IdleBehaviorConfig& config, VoidLight::IdleStateData& state);

/**
 * @brief Initialize Wander behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Wander behavior configuration
 * @param state Mutable wander state slot from the dense pool
 */
void initWander(size_t edmIndex, const VoidLight::WanderBehaviorConfig& config, VoidLight::WanderStateData& state);

/**
 * @brief Initialize Chase behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Chase behavior configuration
 * @param state Mutable chase state slot from the dense pool
 */
void initChase(size_t edmIndex, const VoidLight::ChaseBehaviorConfig& config, VoidLight::ChaseStateData& state);

/**
 * @brief Initialize Patrol behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Patrol behavior configuration
 * @param state Mutable patrol state slot from the dense pool
 */
void initPatrol(size_t edmIndex, const VoidLight::PatrolBehaviorConfig& config, VoidLight::PatrolStateData& state);

/**
 * @brief Initialize Guard behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Guard behavior configuration
 * @param state Mutable guard state slot from the dense pool
 */
void initGuard(size_t edmIndex, const VoidLight::GuardBehaviorConfig& config, VoidLight::GuardStateData& state);

/**
 * @brief Initialize Attack behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Attack behavior configuration
 * @param state Mutable attack state slot from the dense pool
 */
void initAttack(size_t edmIndex, const VoidLight::AttackBehaviorConfig& config, VoidLight::AttackStateData& state);

/**
 * @brief Initialize Flee behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Flee behavior configuration
 * @param state Mutable flee state slot from the dense pool
 */
void initFlee(size_t edmIndex, const VoidLight::FleeBehaviorConfig& config, VoidLight::FleeStateData& state);

/**
 * @brief Initialize Follow behavior state in EDM
 * @param edmIndex Entity's index in EDM
 * @param config Follow behavior configuration
 * @param state Mutable follow state slot from the dense pool
 */
void initFollow(size_t edmIndex, const VoidLight::FollowBehaviorConfig& config, VoidLight::FollowStateData& state);

/**
 * @brief Initialize Forage behavior state in EDM (also ensures the NPC need entry exists)
 * @param edmIndex Entity's index in EDM
 * @param config Forage behavior configuration
 * @param state Mutable forage state slot from the dense pool
 */
void initForage(size_t edmIndex, const VoidLight::ForageBehaviorConfig& config, VoidLight::ForageStateData& state);

// ============================================================================
// MAIN DISPATCHER
// ============================================================================

/**
 * @brief Initialize behavior state based on config type (switch dispatch)
 * @param edmIndex Entity's index in EDM
 * @param configData Behavior configuration with type tag
 *
 * This is the main entry point for behavior initialization. It dispatches to
 * the appropriate init function based on the behavior type.
 */
void init(size_t edmIndex, const VoidLight::BehaviorConfigData& configData);

// ============================================================================
// BEHAVIOR SWITCHING (called from within behaviors)
// ============================================================================

/**
 * @brief Switch entity to a new behavior type with default config
 * @param edmIndex Entity's index in EDM
 * @param newType The new behavior type to switch to
 *
 * Queues a behavior transition command for main-thread commit by AIManager.
 * Uses default config for the behavior type.
 */
void switchBehavior(size_t edmIndex, BehaviorType newType);

/**
 * @brief Switch entity to a new behavior with custom config
 * @param edmIndex Entity's index in EDM
 * @param config Custom behavior configuration
 *
 * Queues a behavior transition command for main-thread commit by AIManager.
 */
void switchBehavior(size_t edmIndex, const VoidLight::BehaviorConfigData& config);

// ============================================================================
// UTILITY FUNCTIONS (shared across behaviors)
// ============================================================================

/**
 * @brief Check if entity was recently attacked
 * @param ctx BehaviorContext with memoryData
 * @param thresholdSeconds Time window to consider "recent"
 * @return true if lastCombatTime < threshold and has valid attacker
 */
bool isUnderRecentAttack(const BehaviorContext& ctx, float thresholdSeconds = 1.0f);

/**
 * @brief Check if entity should flee based on accumulated fear
 * @param ctx BehaviorContext with memoryData
 * @return true if fear exceeds threshold and bravery is low
 */
bool shouldFleeFromFear(const BehaviorContext& ctx);

/**
 * @brief Check if entity is on alert from suspicion
 * @param ctx BehaviorContext with memoryData
 * @param suspicionThreshold Suspicion level to consider "on alert" (default 0.5)
 * @return true if suspicion exceeds threshold
 */
bool isOnAlert(const BehaviorContext& ctx, float suspicionThreshold = 0.5f);

/**
 * @brief Check if entity should fight back against its attacker
 * @param ctx BehaviorContext with memoryData
 * @return true if brave + aggressive enough and attacker is alive
 *
 * Any faction. Checks bravery (with crowd courage), combined aggression,
 * and verifies lastAttacker is still alive. Works for NPC-on-NPC and Player-on-NPC.
 */
bool shouldRetaliate(const BehaviorContext& ctx);

/**
 * @brief Get the handle of the last entity that attacked this one
 * @param ctx BehaviorContext with memoryData
 * @return EntityHandle of attacker, or invalid handle if none
 */
EntityHandle getLastAttacker(const BehaviorContext& ctx);

/**
 * @brief Calculate relationship level between NPC and a subject entity
 * @param npcHandle NPC whose memories/emotions to evaluate
 * @param subjectHandle Entity to evaluate relationship with (typically player)
 * @return Relationship score from -1.0 (hostile) to +1.0 (trusted), 0.0 if neutral/unknown
 *
 * Computed from NPC's emotional state and inline interaction memories with the subject.
 * Standalone query — does not require BehaviorContext, callable from controllers.
 */
[[nodiscard]] float getRelationshipLevel(EntityHandle npcHandle, EntityHandle subjectHandle);

[[nodiscard]] bool isHostileTowardFaction(const BehaviorContext& ctx, uint8_t faction);
[[nodiscard]] bool isAlliedTowardFaction(const BehaviorContext& ctx, uint8_t faction);
/**
 * @brief Hostility toward a specific target. The cached player handle reads
 *        ctx.hostileTowardPlayer; any other target reads its faction's cell in
 *        ctx.factionStanceRow. targetIdx must be the target's current EDM index.
 */
[[nodiscard]] bool isHostileTowardTarget(const BehaviorContext& ctx, size_t targetIdx,
    EntityHandle target);
/**
 * @brief Keep a remembered combat target while it is this entity's last attacker
 *        and still inside RETALIATION_KEEP_SECONDS, or still hostile per
 *        isHostileTowardTarget.
 */
[[nodiscard]] bool shouldKeepCombatTarget(const BehaviorContext& ctx, size_t targetIdx,
    EntityHandle target);
/**
 * @brief Switch to Attack if a Hostile faction member is within
 *        HOSTILE_ENGAGE_RANGE * ctx.envSnapshot.detectionScale, or (for
 *        non-NPC categories only) the live player when ctx.hostileTowardPlayer.
 *        Civilian NPCs leave player engage to the selector. Returns false
 *        immediately when neither path can engage.
 * @return true if a transition was queued
 */
bool tryEngageHostileInRange(BehaviorContext& ctx);

/**
 * @brief Normalize a direction vector
 * @param vector Vector to normalize
 * @return Normalized vector (unit length) or zero vector if input is zero
 */
Vector2D normalizeDirection(const Vector2D& vector);

/**
 * @brief Calculate angle from one position to another
 * @param from Starting position
 * @param to Target position
 * @return Angle in radians
 */
float calculateAngleToTarget(const Vector2D& from, const Vector2D& to);

/**
 * @brief Get default config for a behavior type
 * @param type Behavior type
 * @return Default BehaviorConfigData for that type
 */
VoidLight::BehaviorConfigData getDefaultConfig(BehaviorType type);

// ============================================================================
// COMBAT EVENT PROCESSING (AI-layer wrappers for EDM data + emotion logic)
// ============================================================================

// ============================================================================
// WORLD BOUNDS CACHE (main-thread update, worker-thread read)
// ============================================================================

/**
 * @brief Cache world bounds for use by behaviors during batch processing
 *
 * Called from AIManager::update() on the main thread before batch processing.
 * Behaviors read the cached values during worker thread execution, avoiding
 * WorldManager::Instance() calls from worker threads.
 */
void cacheWorldBounds();

/**
 * @brief Get cached world bounds
 * @param[out] minX, minY, maxX, maxY World bounds in tile coordinates
 * @return true if cached bounds are valid
 */
bool getCachedWorldBounds(float& minX, float& minY, float& maxX, float& maxY);

// ============================================================================
// MESSAGE QUEUE FUNCTIONS
// ============================================================================

/**
 * @brief Queue a message for an entity's behavior from the main thread
 * @param edmIndex Entity's index in EDM
 * @param messageId BehaviorMessage::* constant
 * @param param Optional parameter (behavior-specific)
 *
 * Enqueues a command for AIManager's main-thread commit.
 * Worker-thread code must use deferBehaviorMessage() instead.
 */
void queueBehaviorMessage(size_t edmIndex, uint8_t messageId, uint8_t param = 0);

/**
 * @brief Clear all pending messages for an entity
 * @param edmIndex Entity's index in EDM
 * @note Must be called from AIManager commit path on main thread.
 */
void clearPendingMessages(size_t edmIndex);

// ============================================================================
// DAMAGE EVENT COLLECTION (thread-local buffer for lock-free combat)
// ============================================================================

/**
 * @brief Collect deferred damage events from thread-local buffer
 * @return Vector of deferred events to dispatch (moved, buffer cleared)
 *
 * Attack behaviors defer damage event creation to avoid locking EventManager
 * during batch execution. Call this after processBatch to collect and dispatch.
 */
void collectDeferredDamageEvents(std::vector<EventManager::DeferredEvent>& out);

// ============================================================================
// DEFERRED BEHAVIOR MESSAGE COLLECTION (thread-local buffer for inter-entity messages)
// ============================================================================

/**
 * @brief Defer a behavior message from a worker thread
 * @param targetEdmIndex Target entity's EDM index
 * @param messageId BehaviorMessage::* constant
 * @param param Optional parameter
 *
 * Writes to a thread-local buffer. AIManager collects via
 * collectDeferredBehaviorMessages() after each batch, then commits on the
 * main thread. Do not call from the main thread — use queueBehaviorMessage().
 */
void deferBehaviorMessage(size_t targetEdmIndex, uint8_t messageId, uint8_t param = 0);

/**
 * @brief Collect deferred behavior messages from the calling thread's TLS buffer
 * @param[out] out Destination vector (appended, buffer cleared)
 *
 * Call after processBatch so worker-produced messages reach AICommandBus
 * on the main thread.
 */
void collectDeferredBehaviorMessages(
    std::vector<VoidLight::AICommandBus::BehaviorMessageCommand>& out);

} // namespace Behaviors

#endif // BEHAVIOR_EXECUTORS_HPP
