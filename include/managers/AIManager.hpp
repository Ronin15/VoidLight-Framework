/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef AI_MANAGER_HPP
#define AI_MANAGER_HPP

/**
 * @file AIManager.hpp
 * @brief High-performance AI data processor with WorkerBudget-driven threading
 *
 * AIManager is a pure data processor — it orchestrates behavior execution,
 * movement integration, and event collection without implementing AI logic:
 * - ThreadSystem and WorkerBudget integration for adaptive batch scaling
 * - SIMD movement batching (4-wide position + velocity + world clamping)
 * - Deferred event collection via thread-local buffers + enqueueBatch()
 * - Cache-friendly SoA layout with EDM as single source of truth
 * - Scales to 10k+ entities while maintaining 60+ FPS
 */

#include "ai/BehaviorConfig.hpp"
#include "ai/AICommandBus.hpp"
#include "ai/BehaviorExecutors.hpp" // HarvestableSnapshotEntry
#include "ai/EnvironmentModifiers.hpp"
#include "ai/FactionStance.hpp"
#include "ai/internal/AISpatialGrid.hpp"
#include "core/Logger.hpp"
#include "entities/EntityHandle.hpp"
#include "managers/EntityDataManager.hpp"
#include "events/WeatherEvent.hpp"
#include "managers/EventManager.hpp"
#include "managers/Season.hpp"
#include "world/HarvestRespawn.hpp"
#include "world/WorldData.hpp"
#include <array>
#include <atomic>
#include <future>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// PathfinderManager available for centralized pathfinding services
class PathfinderManager;
struct StanceSaveBlob;
struct PlayerStandingSaveBlob;

// BehaviorType enum is defined in EntityDataManager.hpp

/**
 * @brief High-performance AI data processor
 *
 * Orchestrates behavior execution and movement integration.
 * AI decision logic lives in Behaviors:: namespace, not here.
 */
class AIManager {
public:
    enum class SocialInteractionType : uint8_t {
        Trade,
        Gift,
        Greeting,
        Help,
        Theft,
        Insult
    };

    static AIManager& Instance() {
        static AIManager instance;
        return instance;
    }

    /**
   * @brief Initializes the AI Manager and its internal systems
   * @return true if initialization successful, false otherwise
   */
    [[nodiscard]] bool init();

    /**
   * @brief Checks if the AI Manager has been initialized
   * @return true if initialized, false otherwise
   */
    bool isInitialized() const {
        return m_initialized.load(std::memory_order_acquire);
    }

    /**
   * @brief Cleans up all AI resources and marks manager as shut down
   */
    void clean();

    /**
   * @brief Prepares for state transition by safely cleaning up entities
   * @details Call this before exit() in game states to avoid deadlocks
   */
    void prepareForStateTransition();

    /**
   * @brief Updates all active AI entities
   *
   * Data processing pipeline:
   * 1. Gather active indices from EDM tier system
   * 2. Cache per-frame data (player, world bounds, game time)
   * 3. WorkerBudget-driven batch execution (single or multi-threaded)
   * 4. SIMD movement integration with world clamping
   * 5. Collect deferred events and submit via enqueueBatch()
   *
   * @param deltaTime Time elapsed since last update in seconds
   */
    void update(float deltaTime);

    /**
   * @brief Checks if AIManager has been shut down
   * @return true if manager is shut down, false otherwise
   */
    bool isShutdown() const { return m_isShutdown; }

    /**
   * @brief Registers all standard behavior types (Idle, Wander, Chase, Guard, Attack, Flee, Follow, Patrol)
   * @details Called by GameEngine after init(). Sets up m_behaviorTypeMap for name->type lookup.
   */
    void registerDefaultBehaviors();

    /**
   * @brief Checks if a behavior name is registered
   * @param name Name of the behavior to check
   * @return true if behavior name is known, false otherwise
   */
    bool hasBehavior(const std::string& name) const;

    /**
   * @brief Assigns a behavior to an entity by name
   * @param handle Entity to assign behavior to
   * @param behaviorName Name of the behavior (e.g., "Idle", "Attack")
   */
    void assignBehavior(EntityHandle handle, const std::string& behaviorName);

    /**
   * @brief Assigns a behavior to an entity with custom config
   * @param handle Entity to assign behavior to
   * @param config Behavior configuration (includes type)
   */
    void assignBehavior(EntityHandle handle, const VoidLight::BehaviorConfigData& config);

    /**
   * @brief Removes behavior assignment from an entity
   */
    void unassignBehavior(EntityHandle handle);

    /**
   * @brief Assign-time home config snapshot for edmIndex (Slice 7 restore).
   *        Returns Idle default when the entity has no AI storage slot.
   */
    [[nodiscard]] VoidLight::BehaviorConfigData getHomeConfig(size_t edmIndex) const;

    /**
   * @brief True when assign used the base-name default-config path (need-eligible).
   */
    [[nodiscard]] bool homeWasDefaultConfig(size_t edmIndex) const;

    /**
   * @brief Checks if an entity has an assigned behavior
   */
    bool hasBehavior(EntityHandle handle) const;


    // Player handle for AI targeting
    void setPlayerHandle(EntityHandle player);
    EntityHandle getPlayerHandle() const;
    Vector2D getPlayerPosition() const;
    bool isPlayerValid() const;

    // Entity registration (requires behavior - use assignBehavior() or registerEntity with behavior)
    void registerEntity(EntityHandle handle, const std::string& behaviorName);
    void unregisterEntity(EntityHandle handle);
    void destroyAllNPCsForStateTransition();
    void onEntityFactionChanged(size_t edmIndex, uint8_t oldFaction, uint8_t newFaction);
    void applySocialInteraction(EntityHandle npcHandle, EntityHandle subjectHandle,
        SocialInteractionType interactionType,
        float value);

    /**
   * @brief Linear scan of active entities returning handles within radius (O(N))
   */
    void scanActiveHandlesInRadius(const Vector2D& center, float radius,
        std::vector<EntityHandle>& outHandles,
        bool excludePlayer = true) const;

    /**
   * @brief Linear scan of active entities returning EDM indices within radius (O(N))
   * Preferred API for behavior code - returns edmIndices directly, avoiding
   * redundant getIndex(handle) lookups at call sites.
   */
    void scanActiveIndicesInRadius(const Vector2D& center, float radius,
        std::vector<size_t>& outEdmIndices,
        bool excludePlayer = true) const;

    /**
   * @brief Scan only guard entities within radius (O(G) where G = guard count)
   * Uses incrementally maintained guard index — no per-frame rebuild.
   */
    void scanGuardsInRadius(const Vector2D& center, float radius,
        std::vector<size_t>& outEdmIndices,
        bool excludePlayer = true) const;

    static constexpr uint8_t MAX_FACTIONS = kFactionStanceRowSize;
    static constexpr float STANCE_RECOVERY_QUIET_GAME_SECONDS = 3600.0f;
    static constexpr uint8_t STANCE_RECOVERY_PEACE_ACTS_PER_STEP = 1;

    /**
   * @brief Directed stance of fromFaction toward towardFaction.
   * Out-of-range factions return Neutral.
   */
    [[nodiscard]] FactionStance getStance(uint8_t fromFaction, uint8_t towardFaction) const;
    /**
   * @brief Set a directed stance cell. Out-of-range or diagonal (i,i) is a no-op.
   */
    void setStance(uint8_t fromFaction, uint8_t towardFaction, FactionStance stance);
    [[nodiscard]] bool isHostileTo(uint8_t fromFaction, uint8_t towardFaction) const;
    [[nodiscard]] bool isAlliedTo(uint8_t fromFaction, uint8_t towardFaction) const;
    /** Allied → Neutral → Hostile. Out-of-range or diagonal is a no-op. */
    void worsenStance(uint8_t fromFaction, uint8_t towardFaction);
    /** Hostile → Neutral → Allied. Out-of-range or diagonal is a no-op. */
    void improveStance(uint8_t fromFaction, uint8_t towardFaction);
    /**
     * @brief One gift or completed trade between members of two NPC factions.
     *        Steps each eligible directed cell back once. Allied cells ignore
     *        the act. Same-faction or out-of-range is a no-op. Main thread.
     */
    void noteFactionPeaceAct(uint8_t factionA, uint8_t factionB);
    /**
     * @brief Step armed Hostile/Neutral cells one step toward Allied after
     *        STANCE_RECOVERY_QUIET_GAME_SECONDS with no disturb. Main thread.
     */
    void tickFactionStanceRecovery();
    /**
     * @brief Allied diagonal, Neutral elsewhere, then Hostile from
     *        kMonsterFactionId toward every other faction except
     *        kAnimalFactionId. Direct cell writes; emits nothing.
     *        Main-thread lifecycle reset.
     */
    void resetFactionStances();
    /**
     * @brief Copy the 16×16 stance cells and quiet-recovery cells into a save blob.
     *        Reuses the caller blob. Main thread.
     */
    void captureFactionStances(const std::string& worldId, StanceSaveBlob& out) const;
    /**
     * @brief Write saved stance and recovery cells. Empty or mismatched worldId
     *        restores nothing. Direct writes; does not call setStance; emits
     *        nothing. Main thread, after prepareForStateTransition reset.
     */
    void restoreFactionStances(const StanceSaveBlob& blob,
        const std::string& currentWorldId);

    /**
     * @brief Current weather fact stored by the persistent Weather handler.
     */
    [[nodiscard]] WeatherType getCurrentWeather() const;
    /**
     * @brief Write the current weather fact. Custom leaves the fact unchanged.
     *        Does not emit. Restore re-emits through EventManager::changeWeather.
     */
    void setCurrentWeather(WeatherType weather);

    // Player relations. The player has no faction (CharacterData::NO_FACTION).
    // Humanoid standing is the EDM PlayerFactionStanding sidecar. Monster and
    // Animal player relation is the EDM PlayerCreatureRelation sidecar.
    // The stance table above stays NPC-faction only.
    static constexpr int8_t PLAYER_STANDING_MIN = -100;
    static constexpr int8_t PLAYER_STANDING_MAX = 100;
    static constexpr int8_t PLAYER_STANDING_ASSAULT_DELTA = -10;
    static constexpr int8_t PLAYER_STANDING_KILL_DELTA = -30;
    static constexpr int8_t PLAYER_STANDING_THEFT_DELTA = -25;
    static constexpr int8_t PLAYER_STANDING_GIFT_DELTA = 15;
    // Derived relation: standing <= HOSTILE_AT is Hostile, >= ALLIED_AT is Allied.
    static constexpr int8_t PLAYER_STANDING_HOSTILE_AT = -50;
    static constexpr int8_t PLAYER_STANDING_ALLIED_AT = 50;
    // Wildlife witness: same-kind creatures in radius take half the victim's
    // applied score change. Radius matches Behaviors::HOSTILE_ENGAGE_RANGE.
    static constexpr int8_t PLAYER_INCIDENT_WITNESS_NUMERATOR = 1;
    static constexpr int8_t PLAYER_INCIDENT_WITNESS_DENOMINATOR = 2;
    static constexpr float PLAYER_INCIDENT_WITNESS_RADIUS = 250.0f;

    enum class PlayerIncident : uint8_t {
        Assault, // Non-lethal player hit; applies only while not already Hostile
        Kill, // Lethal player hit; always applies
        Theft,
        Gift
    };

    /**
   * @brief Apply a player incident against an NPC. Main thread only.
   * @details No-op for an invalid or non-EntityKind::Player player, a target
   *          that is not EntityKind::NPC, or a humanoid faction >= MAX_FACTIONS.
   *          Humanoids write the player faction sidecar. Monster and Animal
   *          write that creature's score (category gate, not faction id) and
   *          never write PlayerFactionStanding. Wildlife Assault lands on
   *          PLAYER_STANDING_HOSTILE_AT while the creature is not already
   *          Hostile. Never writes the stance table. A derived relation change
   *          emits StanceChangedEvent (towardPlayer, settlement at the NPC)
   *          and, for the current player handle, resyncs collision: the
   *          faction for a humanoid, that creature only for wildlife.
   *          After a Monster or Animal score actually changes, living
   *          same-kind creatures in PLAYER_INCIDENT_WITNESS_RADIUS add
   *          PLAYER_INCIDENT_WITNESS_NUMERATOR /
   *          PLAYER_INCIDENT_WITNESS_DENOMINATOR of the victim's applied
   *          delta to their own score. Humanoid incidents stay on faction
   *          standing and do not witness.
   */
    void recordPlayerIncident(PlayerIncident incident, EntityHandle player, EntityHandle npc);
    /**
   * @brief Raw standing delta (clamped). Same relation/event/collision path as
   *        recordPlayerIncident with settlement id 0. No-op unless playerHandle
   *        is a live EntityKind::Player. Main thread only.
   */
    void adjustPlayerStanding(EntityHandle playerHandle, uint8_t towardFaction, int8_t delta);
    [[nodiscard]] int8_t getPlayerStanding(EntityHandle playerHandle, uint8_t faction) const;
    /**
     * @brief Copy worldId and the 16 player standing scores into a save blob.
     *        Reuses the caller blob. Main thread.
     */
    void capturePlayerStanding(EntityHandle player, const std::string& worldId,
        PlayerStandingSaveBlob& out) const;
    /**
     * @brief Replace player faction standing from a saved blob. Main thread only.
     * @details No-op unless player is a live EntityKind::Player and scores.size()
     *          is 16. Empty savedWorldId or a mismatch with currentWorldId
     *          replaces all 16 scores with 0. Otherwise each score is clamped to
     *          [PLAYER_STANDING_MIN, PLAYER_STANDING_MAX] and the sidecar row is
     *          replaced. If player is the current handle, resyncs all 16 humanoid
     *          factions. Does not write PlayerCreatureRelation and does not emit
     *          StanceChangedEvent.
     */
    void restorePlayerFactionStanding(EntityHandle player,
        std::string_view savedWorldId,
        std::span<const int8_t> scores,
        std::string_view currentWorldId);
    /**
     * @brief Replace a wildlife player score from a saved actor record.
     *        Main thread only. No-op unless edmIndex is a live Monster or Animal.
     *        Clamps to [PLAYER_STANDING_MIN, PLAYER_STANDING_MAX], writes the
     *        sidecar, and resyncs that creature's collision when m_playerHandle
     *        is live. No incident, no witness, no StanceChangedEvent.
     */
    void restorePlayerCreatureScore(size_t edmIndex, int8_t score);
    /**
   * @brief Relation of an NPC faction toward the current player handle, derived
   *        from standing. Neutral without a player or for an out-of-range
   *        faction. Reads the player handle unlocked: call on the main thread,
   *        or with m_entitiesMutex held (assignBehavior, including the
   *        LoadingState worker populate path).
   */
    [[nodiscard]] FactionStance getPlayerRelation(uint8_t faction) const;
    /**
   * @brief Live player score for a Monster or Animal. 0 when the sidecar is
   *        absent. Main thread, or the load worker inside the exclusive window.
   */
    [[nodiscard]] int8_t getPlayerCreatureScore(size_t edmIndex) const;
    /**
   * @brief Derived player relation from the creature score. Neutral when the
   *        sidecar is absent.
   */
    [[nodiscard]] FactionStance getPlayerCreatureRelation(size_t edmIndex) const;

    /**
   * @brief True if fromFaction's row contains any Hostile cell.
   * Out-of-range factions return false.
   */
    [[nodiscard]] bool factionRowHasHostile(uint8_t faction) const;
    /**
   * @brief Scan entities whose faction is Allied from fromFaction's row.
   * Uses the published AISpatialGrid when it is live; otherwise walks the
   * incrementally maintained faction indices. Membership and emit order stay
   * the faction-index contract. Safe for worker reads.
   */
    void scanAlliedInRadius(uint8_t fromFaction, const Vector2D& center, float radius,
        std::vector<size_t>& outEdmIndices,
        bool excludePlayer = true) const;
    /**
   * @brief Scan entities whose faction is Hostile from fromFaction's row.
   * Returns immediately (empty) when the row has no Hostile cell. Uses the
   * published AISpatialGrid when it is live; otherwise walks Hostile-faction
   * membership. Emit order stays faction-index order. Safe for worker reads.
   */
    void scanHostileInRadius(uint8_t fromFaction, const Vector2D& center, float radius,
        std::vector<size_t>& outEdmIndices,
        bool excludePlayer = true) const;
    /**
     * @brief Nearest registered NPC whose faction is Hostile from fromFaction.
     *        Walks Hostile faction lists against positions published by
     *        publishCoarseFrameCaches. Skips unpublished, unregistered, and
     *        optionally the player. Returns SIZE_MAX when none exist.
     *        No allocation. Safe for worker reads after publish.
     */
    [[nodiscard]] size_t findNearestHostileIndex(uint8_t fromFaction, const Vector2D& center,
        bool excludePlayer = true) const;
    /**
     * @brief Position published for edmIndex by publishCoarseFrameCaches.
     *        False when the slot was not in that publish. Worker-safe after publish.
     */
    [[nodiscard]] bool getPublishedNpcPosition(size_t edmIndex, Vector2D& outPosition) const;
    /**
     * @brief Visit every registered living NPC in radius using published positions.
     *        Uses the published grid after publishCoarseFrameCaches. If the grid
     *        is empty, walks registered live NPCs with live positions. No prey
     *        filter. No allocation. Safe for worker reads after publish.
     */
    template <typename Visitor>
    void walkPublishedNpcInRadius(const Vector2D& center, float radius, Visitor&& visitor,
        bool excludePlayer = true) const;
    /**
     * @brief Visit allied entities in radius without a sorted hit list.
     * Same membership as scanAlliedInRadius. Visitor receives the published
     * grid entry, or an equivalent fill when the grid is empty. Safe for
     * worker reads after publish.
     */
    template <typename Visitor>
    void walkAlliedInRadius(uint8_t fromFaction, const Vector2D& center, float radius,
        Visitor&& visitor, bool excludePlayer = true) const;
    /**
     * @brief Visit every registered living NPC in radius using live positions.
     *        Main thread only, after BSM batches have joined.
     */
    template <typename Visitor>
    void walkLiveNpcInRadius(const Vector2D& center, float radius, Visitor&& visitor,
        bool excludePlayer = true) const;

    // Global controls
    void setGlobalPause(bool paused);
    bool isGloballyPaused() const;

    /**
   * @brief Per-frame environment scales filled on the main thread in update()
   *        and publishCoarseFrameCaches().
   * @details Workers may read the snapshot after the main thread has published
   *          it via publishCoarseFrameCaches().
   */
    [[nodiscard]] const EnvironmentSnapshot& getEnvironmentSnapshot() const {
        return m_environmentSnapshot;
    }

    /**
     * @brief Fill player, stance-hostility, environment, and harvestable caches
     *        for a coarse BSM step. Main thread only.
     */
    void publishCoarseFrameCaches();

    /**
     * @brief Publish allied fear for contagion pull. Main thread only.
     *
     * Copies current fear, then applies this step's decay to indices that
     * will decay in the upcoming batches. Workers read the snapshot and
     * write only their own live fear. Call before Active or coarse batches.
     */
    void publishFearContagionSnapshot(std::span<const size_t> decayingIndices, float decayDt);

    /**
     * @brief Fear published for contagion pull. Worker-safe after publish.
     */
    [[nodiscard]] float getFearContagionSnapshot(size_t edmIndex) const;

    /**
     * @brief Stamp this visit's source indices. Main thread only, before the
     *        producing batch. Workers and the post-join Hibernated write read it.
     */
    void publishCoarseVisitSources(std::span<const size_t> sources);

    /**
     * @brief True when edmIndex stepped in the visit published by
     *        publishCoarseVisitSources. Worker-safe after publish.
     */
    [[nodiscard]] bool isCoarseVisitSource(size_t edmIndex) const;

    /**
     * @brief True when faction is Hostile toward the player from the last
     *        publishCoarseFrameCaches / update fill. Worker-safe after publish.
     */
    [[nodiscard]] bool isFactionHostileTowardPlayer(uint8_t faction) const;

    /**
     * @brief True when the published creature-score bit is Hostile toward the
     *        player. Worker-safe after publish. False when edmIndex is oob.
     */
    [[nodiscard]] bool isCreatureHostileTowardPlayer(size_t edmIndex) const;

    /**
     * @brief Live hostileTowardPlayer bit for an EDM index.
     *
     * Uses the published coarse player-valid flag and the wildlife/faction
     * caches. Worker-safe after publishCoarseFrameCaches.
     */
    [[nodiscard]] bool hostileTowardPlayer(size_t edmIndex) const;

    [[nodiscard]] EntityHandle getCoarsePlayerHandle() const noexcept { return m_coarsePlayerHandle; }
    [[nodiscard]] Vector2D getCoarsePlayerPosition() const noexcept { return m_coarsePlayerPosition; }
    [[nodiscard]] Vector2D getCoarsePlayerVelocity() const noexcept { return m_coarsePlayerVelocity; }
    [[nodiscard]] bool isCoarsePlayerValid() const noexcept { return m_coarsePlayerValid; }
    [[nodiscard]] float getCoarseGameTime() const noexcept { return m_coarseGameTime; }
    [[nodiscard]] HarvestableSnapshotView getHarvestableSnapshotView() const;
    [[nodiscard]] std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord>
    getPublishedScarceAreas() const {
        return m_scarceAreas;
    }
    [[nodiscard]] std::span<const ScarcitySettlementCenter> getPublishedSettlementCenters() const {
        return m_settlementCenters;
    }
    [[nodiscard]] std::span<const ScarcityCluster> getPublishedScarcityClusters() const {
        return m_scarcityClusters;
    }
    [[nodiscard]] WeatherType getPublishedWeather() const noexcept {
        return m_publishedWeather;
    }
    [[nodiscard]] Season getPublishedSeason() const noexcept {
        return m_publishedSeason;
    }
    [[nodiscard]] std::span<const Vector2D> getPublishedShelterWalkables() const {
        return m_shelterWalkables;
    }
    [[nodiscard]] const std::array<FactionStance, MAX_FACTIONS>& getFactionStanceRow(
        uint8_t faction) const;

    /**
   * @brief Current-world settlement at a world-space pixel. Main thread only.
   * @details First matching settlement wins. Wilderness is not a faction.
   *          Workers must not call this (it queries WorldManager).
   */
    struct TerritoryQueryResult {
        uint32_t settlementId{0}; // SettlementRecord.id, 1-based
        uint8_t faction{0};
    };
    [[nodiscard]] std::optional<TerritoryQueryResult> queryTerritoryAtPixel(float worldX, float worldY) const;
    [[nodiscard]] std::optional<TerritoryQueryResult> queryTerritoryAtTile(int tileX, int tileY) const;

    /**
   * @brief Available harvestables of the active world, as last snapshotted for workers.
   * @details Main thread only. Rebuilt in update() only when the WRM harvestable
   *          version changes; cleared on prepareForStateTransition() / clean().
   *          Entries are grouped by HarvestableSnapshotView grid cell.
   */
    [[nodiscard]] std::span<const HarvestableSnapshotEntry> getHarvestableSnapshot() const {
        return m_harvestableSnapshot;
    }

    /**
   * @brief Number of harvestable snapshot rebuilds since init (diagnostic). Main thread only.
   */
    [[nodiscard]] size_t getHarvestableSnapshotRebuildCount() const {
        return m_harvestableSnapshotRebuilds;
    }

    // Priority from EDM CharacterData
    int getEntityPriority(EntityHandle handle) const;
    float getUpdateRangeMultiplier(int priority) const;
    static constexpr int AI_MIN_PRIORITY = 0;
    static constexpr int AI_MAX_PRIORITY = 9;
    static constexpr int DEFAULT_PRIORITY = 5;
    void resetBehaviors();

    void commitQueuedBehaviorTransitions();
    void commitQueuedHarvests();

    VOIDLIGHT_DEBUG_ONLY(
        // Threading configuration (benchmarking only - compiles out in release)
        void enableThreading(bool enable);)

    // Performance monitoring
    size_t getBehaviorCount() const;
    size_t getBehaviorUpdateCount() const;

    // Thread-safe assignment tracking (atomic counter only)
    size_t getTotalAssignmentCount() const;

private:
    AIManager() = default;
    ~AIManager();
    AIManager(const AIManager&) = delete;
    AIManager& operator=(const AIManager&) = delete;

    friend void Behaviors::pushFearContagionToHibernated(std::span<const size_t> sources,
        float effectiveDt, uint64_t frameCounter, bool staggerActive);

    // Cache-efficient storage using Structure of Arrays (SoA)
    // Position/size data lives in EntityDataManager (single source of truth)
    // AIManager stores AI-specific data (behaviors, priorities) + cached EDM indices
    // Active/inactive state is tracked via m_edmToStorageIndex (SIZE_MAX = inactive)
    struct EntityStorage {
        std::vector<EntityHandle> handles; // 8 bytes each
        std::vector<float> lastUpdateTimes;
        std::vector<size_t> edmIndices; // Cached for O(1) batch access
        // Assign-time home config snapshot (Slice 7 restore). Parallel to handles.
        std::vector<VoidLight::BehaviorConfigData> homeConfigs;
        std::vector<uint8_t> homeDefaultConfig; // 1 = assign used default-config path

        size_t size() const { return handles.size(); }
        void reserve(size_t capacity) {
            handles.reserve(capacity);
            lastUpdateTimes.reserve(capacity);
            edmIndices.reserve(capacity);
            homeConfigs.reserve(capacity);
            homeDefaultConfig.reserve(capacity);
        }
    };

    EntityStorage m_storage;
    std::unordered_map<EntityHandle, size_t> m_handleToIndex;
    std::unordered_map<std::string, BehaviorType> m_behaviorTypeMap;

    // Named preset configs (SmallWander, LargeWander, etc.) - checked before m_behaviorTypeMap
    std::unordered_map<std::string, VoidLight::BehaviorConfigData> m_presetConfigs;

    // Reverse mapping: EDM index -> dense storage index for O(1) lookup in processBatch
    // SIZE_MAX = no behavior assigned. Much cheaper than shared_ptr (8 bytes vs 16, no atomic ops)
    std::vector<size_t> m_edmToStorageIndex;

    // Player handle
    EntityHandle m_playerHandle{};

    // Threading and state
    std::atomic<bool> m_initialized{false};
    VOIDLIGHT_DEBUG_ONLY(std::atomic<bool> m_useThreading{true};)
    std::atomic<bool> m_globallyPaused{false};

    // Behavior execution tracking — worker threads fetch_add once per batch;
    // cache-line isolated to avoid false sharing with read-mostly atomics above.
    alignas(64) std::atomic<size_t> m_totalBehaviorExecutions{0};

    // Thread-safe assignment tracking
    std::atomic<size_t> m_totalAssignmentCount{0};

    // Frame counter for cache invalidation and distance staggering (operational)
    // Written once per frame on main thread; isolated from the worker-written counter above.
    alignas(64) std::atomic<uint64_t> m_frameCounter{0};

    // Thread synchronization
    mutable std::shared_mutex m_entitiesMutex;

    // Cached manager references (avoid singleton lookups in hot paths)
    PathfinderManager* mp_pathfinderManager{nullptr};

    // Batch futures for parallel processing - reused via clear() each frame
    std::vector<std::future<void>> m_batchFutures;

    // Pre-allocated per-batch event buffers (avoids per-frame allocation in threaded path)
    std::vector<std::vector<EventManager::DeferredEvent>> m_batchEventBuffers;
    std::vector<std::vector<VoidLight::AICommandBus::BehaviorMessageCommand>> m_batchMessageBuffers;

    // Reusable buffer for collecting damage events from batch futures
    std::vector<EventManager::DeferredEvent> m_allDamageEvents;

    // Reusable buffer for single-threaded path deferred events (avoids per-call allocation)
    std::vector<EventManager::DeferredEvent> m_singleBatchEvents;
    std::vector<VoidLight::AICommandBus::BehaviorMessageCommand> m_singleBatchMessages;

    // Per-batch knockback-expiry queues. Workers enqueue edmIdx when framesRemaining
    // hits zero; main thread drains after futures join. Keeps SparseSidecar::remove()
    // off worker threads — its pop_back / cross-entity m_sparse patch is not race-safe.
    std::vector<std::vector<uint32_t>> m_batchKnockbackClears;
    std::vector<uint32_t> m_singleBatchKnockbackClears;

    // Reusable buffer for Active tier EDM indices (avoids per-frame allocation)
    std::vector<size_t> m_activeIndicesBuffer;

    // Per-source Hibernated receiver lists for the post-join contagion write.
    // Gather workers write their own source slots; main thread applies in
    // source order after join. clear() keeps capacity.
    std::vector<std::vector<size_t>> m_hibernatedContagionReceivers;
    std::vector<std::future<void>> m_hibernatedContagionFutures;

    // Pre-batch fear snapshot for worker pull. Index is EDM slot. Sized to the
    // hot-data span so a surviving high index stays in range after a free.
    // Main thread publishes; workers only read. resize keeps capacity after warmup.
    std::vector<float> m_fearContagionSnapshot;

    // Generation stamp of sources that stepped this visit. Main thread publishes
    // before the batch; Hibernated writes skip stamped slots. Cleared with the grid.
    std::vector<uint32_t> m_coarseVisitSourceStamp;
    uint32_t m_coarseVisitSourceGeneration{0};

    // Cached player edmIndex (updated once per frame during update(), SIZE_MAX = no player)
    size_t m_cachedPlayerEdmIdx{SIZE_MAX};
    EntityHandle m_coarsePlayerHandle{};
    Vector2D m_coarsePlayerPosition{};
    Vector2D m_coarsePlayerVelocity{};
    bool m_coarsePlayerValid{false};
    float m_coarseGameTime{0.0f};
    // Per-frame "faction is Hostile toward the player" from standing, rebuilt in
    // update() before batches; workers read it by value via BehaviorContext.
    std::array<bool, MAX_FACTIONS> m_playerHostileByFaction{};
    // Per-slot Hostile bit from the creature-score sidecar. assign() keeps
    // capacity. Workers read by edm index after publish.
    std::vector<uint8_t> m_creatureHostileTowardPlayer;

    // Directed 16×16 Allied/Neutral/Hostile table. Main-thread writes only;
    // workers bind a const-ref to the matching row (or kNeutralFactionStanceRow)
    // plus m_factionHasHostile[faction] — no per-entity copy or scan.
    std::array<std::array<FactionStance, MAX_FACTIONS>, MAX_FACTIONS> m_factionStances{};
    std::array<bool, MAX_FACTIONS> m_factionHasHostile{};
    // Quiet-interval clocks for stance recovery. Main-thread writes only.
    // Workers keep reading the const stance row and never touch this table.
    struct FactionStanceRecoveryCell {
        float lastDisturbGameTime{0.0f};
        uint8_t peaceActs{0};
        bool armed{false};
    };
    std::array<std::array<FactionStanceRecoveryCell, MAX_FACTIONS>, MAX_FACTIONS>
        m_stanceRecovery{};
    EventManager::HandlerToken m_combatHandlerToken{};
    bool m_combatHandlerRegistered{false};
    EventManager::HandlerToken m_weatherHandlerToken{};
    bool m_weatherHandlerRegistered{false};
    uint8_t m_lastWeatherType{0};
    WeatherType m_publishedWeather{WeatherType::Clear};
    Season m_publishedSeason{Season::Spring};
    EnvironmentSnapshot m_environmentSnapshot{};

    // Incrementally maintained behavior/faction indices for O(G)/O(F) radius scans.
    // Modified only on main thread (under m_entitiesMutex write lock in assignBehavior etc.),
    // read-only during batch processing — thread-safe by construction.
    std::vector<size_t> m_guardEdmIndices; // EDM indices of Guard-assigned entities
    std::array<std::vector<size_t>, MAX_FACTIONS> m_factionEdmIndices; // Per-faction EDM indices
    // Main-thread rebuild from live AI-registered indices; workers query after publish.
    AISpatialGrid m_npcSpatialGrid;
    std::vector<size_t> m_spatialIndexBuffer;
    std::vector<Vector2D> m_publishedNpcPositions;
    std::vector<uint8_t> m_publishedNpcValid;
    // Faction-index walk rank for each EDM slot. UINT32_MAX = not in a faction list.
    std::vector<uint32_t> m_spatialScanRank;
    std::vector<VoidLight::AICommandBus::BehaviorMessageCommand> m_pendingBehaviorMessages;
    std::vector<VoidLight::AICommandBus::BehaviorTransitionCommand> m_pendingBehaviorTransitions;
    std::vector<VoidLight::AICommandBus::BehaviorTransitionCommand> m_selectedTransitions;
    std::unordered_map<size_t, size_t> m_selectedTransitionsByEdmIndex;
    std::vector<VoidLight::AICommandBus::FactionChangeCommand> m_pendingFactionChanges;
    std::vector<VoidLight::AICommandBus::EquipmentSwapCommand> m_pendingMeleeFallbackEquips;
    std::vector<VoidLight::AICommandBus::RangedAttackCommand> m_pendingRangedAttacks;
    std::vector<VoidLight::AICommandBus::HarvestCommand> m_pendingHarvests;
    // Material shed deltas for one harvest command. clear() keeps capacity.
    std::vector<InventoryResourceChange> m_consumptionChanges;

    // Harvestable snapshot for Forage workers. Main-thread rebuild only (before
    // batches, gated on WRM getHarvestableVersion()); read-only while batches run.
    // Entries are grid-bucketed (HarvestableSnapshotView) by bucketHarvestableSnapshot().
    std::vector<HarvestableSnapshotEntry> m_harvestableSnapshot;
    std::vector<HarvestableSnapshotEntry> m_harvestableEntryScratch;
    std::vector<size_t> m_harvestableIndexScratch;
    std::vector<uint32_t> m_harvestableCellStarts;
    Vector2D m_harvestableGridOrigin{0.0f, 0.0f};
    uint32_t m_harvestableGridCols{0};
    uint32_t m_harvestableGridRows{0};
    uint64_t m_harvestableSnapshotVersion{UINT64_MAX};
    size_t m_harvestableSnapshotRebuilds{0};

    // Scarcity relocation publish. Main-thread copy of HarvestRespawn, settlement
    // centers, and stocked snapshot clusters. Workers read the spans after publish.
    std::vector<VoidLight::HarvestRespawn::ScarceAreaRecord> m_scarceAreas;
    std::vector<ScarcitySettlementCenter> m_settlementCenters;
    std::vector<ScarcityCluster> m_scarcityClusters;
    std::vector<VoidLight::SettlementRecord> m_settlementScratch;
    // Shelter walkables published from WorldManager. Rebuilds when world version
    // changes. Workers read the span after publish.
    std::vector<Vector2D> m_shelterWalkables;
    uint64_t m_shelterWalkableVersion{UINT64_MAX};

    void addToIndices(size_t edmIndex, BehaviorType behaviorType);
    void removeFromIndices(size_t edmIndex, BehaviorType oldBehaviorType);
    void refreshFactionHasHostile(uint8_t faction);
    void commitDirectedStance(uint8_t fromFaction, uint8_t towardFaction,
        FactionStance newStance, uint32_t settlementId);
    void restartStanceRecovery(uint8_t fromFaction, uint8_t towardFaction);
    void clearStanceRecovery();
    void emitStanceChanged(uint8_t fromFaction, uint8_t towardFaction,
        FactionStance oldStance, FactionStance newStance,
        uint32_t settlementId, bool towardPlayer);
    void applyPlayerStandingDelta(EntityHandle player, size_t playerIdx,
        uint8_t faction, int8_t delta, uint32_t settlementId);
    void seedPlayerCreatureRelationIfAbsent(size_t edmIndex);
    void applyPlayerCreatureIncident(EntityHandle player, size_t npcIdx,
        PlayerIncident incident);
    void applyWitnessedCreatureIncident(EntityHandle player, size_t victimIdx,
        int16_t appliedDelta);
    void syncNpcCollisionTowardPlayer(size_t edmIndex);
    void syncFactionCollisionTowardPlayer(uint8_t faction);
    void commitQueuedFactionChanges();
    void commitQueuedRangedAttacks();
    void commitQueuedMeleeFallbackEquips();
    void commitQueuedBehaviorMessages();
    void refreshHarvestableSnapshot();
    void bucketHarvestableSnapshot();
    [[nodiscard]] HarvestableSnapshotView harvestableSnapshotView() const;
    void clearHarvestableSnapshot();
    void refreshScarcityPublish(bool snapshotRebuilt);
    void refreshShelterPublish();
    void rebuildScarcityClusters();
    void syncNeedForRole(size_t edmIndex, BehaviorType behaviorType, bool defaultConfig);
    void rebuildNpcSpatialGrid();
    void emitFactionScanHits(uint8_t fromFaction, FactionStance requiredStance,
        const Vector2D& center, float radius, std::vector<size_t>& outEdmIndices,
        bool excludePlayer) const;
    void clearCoarseVisitSources();
    [[nodiscard]] bool alliedWalkAccepts(uint8_t fromFaction, size_t edmIdx,
        uint8_t faction, bool excludePlayer) const;
    [[nodiscard]] AISpatialGrid::Entry fillAlliedWalkEntry(size_t edmIdx) const;

    // Process batch of Active tier entities using EDM indices directly.
    // Runs emotional decay and behavior dispatch in a single fused pass.
    // Collects deferred events and behavior messages from this batch's
    // thread-local buffers into outEvents / outMessages.
    void processBatch(const std::vector<size_t>& activeIndices,
        size_t start, size_t end,
        float deltaTime,
        float worldWidth, float worldHeight,
        EntityHandle playerHandle, const Vector2D& playerPos,
        const Vector2D& playerVel, bool playerValid,
        float gameTime,
        EnvironmentSnapshot envSnapshot,
        const HarvestableSnapshotView& harvestables,
        std::span<const VoidLight::HarvestRespawn::ScarceAreaRecord> scarceAreas,
        std::span<const ScarcitySettlementCenter> settlementCenters,
        std::span<const ScarcityCluster> scarcityClusters,
        WeatherType publishedWeather,
        std::span<const Vector2D> shelterWalkables,
        Season publishedSeason,
        uint64_t frameCounter,
        std::vector<EventManager::DeferredEvent>& outEvents,
        std::vector<uint32_t>& outKnockbackClears,
        std::vector<VoidLight::AICommandBus::BehaviorMessageCommand>& outMessages);

    // Shutdown state
    bool m_isShutdown{false};
};

template <typename Visitor>
void AIManager::walkAlliedInRadius(uint8_t fromFaction, const Vector2D& center,
    float radius, Visitor&& visitor, bool excludePlayer) const {
    if (fromFaction >= MAX_FACTIONS) {
        return;
    }

    auto& edm = EntityDataManager::Instance();
    if (m_npcSpatialGrid.empty()) {
        const float radiusSq = radius * radius;
        for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
            if (m_factionStances[fromFaction][faction] != FactionStance::Allied) {
                continue;
            }
            for (size_t edmIdx : m_factionEdmIndices[faction]) {
                if (edmIdx >= m_edmToStorageIndex.size()) {
                    continue;
                }
                const size_t storageIdx = m_edmToStorageIndex[edmIdx];
                if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                    continue;
                }
                const auto& hotData = edm.getHotDataByIndex(edmIdx);
                if (!hotData.isAlive()) {
                    continue;
                }
                const float distSq =
                    Vector2D::distanceSquared(center, hotData.transform.position);
                if (distSq > radiusSq) {
                    continue;
                }
                if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX &&
                    edmIdx == m_cachedPlayerEdmIdx) {
                    continue;
                }
                visitor(fillAlliedWalkEntry(edmIdx));
            }
        }
        return;
    }

    m_npcSpatialGrid.queryRadius(center, radius,
        [&](const AISpatialGrid::Entry& entry) {
            if (!alliedWalkAccepts(fromFaction, entry.edmIndex, entry.faction,
                    excludePlayer)) {
                return;
            }
            visitor(entry);
        });
}

template <typename Visitor>
void AIManager::walkPublishedNpcInRadius(const Vector2D& center, float radius,
    Visitor&& visitor, bool excludePlayer) const {
    auto& edm = EntityDataManager::Instance();
    if (m_npcSpatialGrid.empty()) {
        const float radiusSq = radius * radius;
        for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
            for (size_t edmIdx : m_factionEdmIndices[faction]) {
                if (edmIdx >= m_edmToStorageIndex.size()) {
                    continue;
                }
                const size_t storageIdx = m_edmToStorageIndex[edmIdx];
                if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                    continue;
                }
                const auto& hotData = edm.getHotDataByIndex(edmIdx);
                if (!hotData.isAlive()) {
                    continue;
                }
                if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX &&
                    edmIdx == m_cachedPlayerEdmIdx) {
                    continue;
                }
                const float distSq =
                    Vector2D::distanceSquared(center, hotData.transform.position);
                if (distSq > radiusSq) {
                    continue;
                }
                visitor(fillAlliedWalkEntry(edmIdx));
            }
        }
        return;
    }

    m_npcSpatialGrid.queryRadius(center, radius,
        [&](const AISpatialGrid::Entry& entry) {
            if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX &&
                entry.edmIndex == m_cachedPlayerEdmIdx) {
                return;
            }
            visitor(entry);
        });
}

template <typename Visitor>
void AIManager::walkLiveNpcInRadius(const Vector2D& center, float radius, Visitor&& visitor,
    bool excludePlayer) const {
    auto& edm = EntityDataManager::Instance();
    const float radiusSq = radius * radius;
    for (uint8_t faction = 0; faction < MAX_FACTIONS; ++faction) {
        for (size_t edmIdx : m_factionEdmIndices[faction]) {
            if (edmIdx >= m_edmToStorageIndex.size()) {
                continue;
            }
            const size_t storageIdx = m_edmToStorageIndex[edmIdx];
            if (storageIdx == SIZE_MAX || storageIdx >= m_storage.size()) {
                continue;
            }
            const auto& hotData = edm.getHotDataByIndex(edmIdx);
            if (!hotData.isAlive()) {
                continue;
            }
            if (excludePlayer && m_cachedPlayerEdmIdx != SIZE_MAX &&
                edmIdx == m_cachedPlayerEdmIdx) {
                continue;
            }
            const float distSq =
                Vector2D::distanceSquared(center, hotData.transform.position);
            if (distSq > radiusSq) {
                continue;
            }
            visitor(fillAlliedWalkEntry(edmIdx));
        }
    }
}

#endif // AI_MANAGER_HPP
