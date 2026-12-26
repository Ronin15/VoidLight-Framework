/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "ai/SeasonHerd.hpp"
#include "ai/BehaviorConfig.hpp"
#include "ai/BehaviorExecutors.hpp"
#include "ai/CreatureNeed.hpp"
#include "entities/EntityHandle.hpp"
#include "managers/AIManager.hpp"
#include "managers/EntityDataManager.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct SeasonHerdHomeSlot {
    EntityHandle handle{};
    Vector2D unoffset{};
    bool valid{false};
};

std::vector<Behaviors::SeasonHerdRoleRow> s_rows;
std::vector<SeasonHerdHomeSlot> s_homes;

[[nodiscard]] uint8_t seasonIndex(Season season) {
    const auto index = static_cast<uint8_t>(season);
    if (index <= static_cast<uint8_t>(Season::Winter)) {
        return index;
    }
    return static_cast<uint8_t>(Season::Spring);
}

[[nodiscard]] const Behaviors::SeasonHerdRoleRow* rowForAnimal(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized() || edmIndex >= edm.getHotDataArray().size()) {
        return nullptr;
    }
    const CharacterData& character = edm.getCharacterDataByIndex(edmIndex);
    if (character.category != CreatureCategory::Animal) {
        return nullptr;
    }
    if (character.subtypeId >= s_rows.size()) {
        return nullptr;
    }
    const Behaviors::SeasonHerdRoleRow& row = s_rows[character.subtypeId];
    if (!row.present) {
        return nullptr;
    }
    return &row;
}

[[nodiscard]] bool combatOrFleeOwns(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(edmIndex).type;
    return current == BehaviorType::Flee || current == BehaviorType::Chase ||
        current == BehaviorType::Attack;
}

void ensureHomeSlot(size_t edmIndex) {
    if (edmIndex >= s_homes.size()) {
        s_homes.resize(edmIndex + 1);
    }
}

void writeBehaviorAnchor(size_t edmIndex, const Vector2D& anchor) {
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    switch (ref.type) {
        case BehaviorType::Guard:
            edm.getGuardState(ref.index).assignedPosition = anchor;
            break;
        case BehaviorType::Idle:
            edm.getIdleState(ref.index).originalPosition = anchor;
            break;
        case BehaviorType::Wander:
            edm.getWanderState(ref.index).homeAnchor = anchor;
            break;
        default:
            break;
    }
}

void storeUnoffsetHome(size_t edmIndex, const EntityHandle& handle, const Vector2D& unoffset) {
    ensureHomeSlot(edmIndex);
    SeasonHerdHomeSlot& slot = s_homes[edmIndex];
    slot.handle = handle;
    slot.unoffset = unoffset;
    slot.valid = true;
}

[[nodiscard]] bool liveAnchor(size_t edmIndex, Vector2D& outAnchor) {
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(edmIndex);
    switch (ref.type) {
        case BehaviorType::Guard:
            outAnchor = edm.getGuardState(ref.index).assignedPosition;
            return true;
        case BehaviorType::Idle:
            outAnchor = edm.getIdleState(ref.index).originalPosition;
            return true;
        case BehaviorType::Wander:
            outAnchor = edm.getWanderState(ref.index).homeAnchor;
            return true;
        default:
            return false;
    }
}

} // namespace

namespace Behaviors {

void rebuildSeasonHerdRoleTables() {
    s_homes.clear();
    auto& edm = EntityDataManager::Instance();
    if (!edm.isInitialized()) {
        s_rows.clear();
        return;
    }
    size_t count = 0;
    for (uint32_t id = 0; id < 256; ++id) {
        if (!edm.getAnimalRoleName(id).empty()) {
            count = static_cast<size_t>(id) + 1;
        }
    }

    s_rows.assign(count, SeasonHerdRoleRow{});
    for (uint32_t id = 0; id < count; ++id) {
        const std::string_view roleName = edm.getAnimalRoleName(id);
        if (roleName.empty()) {
            continue;
        }
        const AnimalRoleInfo* info = edm.getAnimalRoleInfo(std::string(roleName));
        if (!info || !info->hasSeasonRow) {
            continue;
        }
        SeasonHerdRoleRow& row = s_rows[id];
        row.present = true;
        row.seasonHomeOffset = info->seasonHomeOffset;
    }
}

bool seasonHerdOwns(size_t edmIndex, Season season) {
    const SeasonHerdRoleRow* row = rowForAnimal(edmIndex);
    if (!row) {
        return false;
    }
    if (row->seasonHomeOffset[seasonIndex(season)].lengthSquared() <= 0.0f) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    const BehaviorType current = edm.getBehaviorConfigRef(edmIndex).type;
    if (current != BehaviorType::Idle && current != BehaviorType::Wander &&
        current != BehaviorType::Guard) {
        return false;
    }
    if (combatOrFleeOwns(edmIndex) || Behaviors::hungerOwnsMotive(edmIndex)) {
        return false;
    }
    return true;
}

Vector2D seasonHerdInitAnchor(size_t edmIndex) {
    auto& edm = EntityDataManager::Instance();
    const Vector2D livePose = edm.getHotDataByIndex(edmIndex).transform.position;
    if (!rowForAnimal(edmIndex)) {
        return livePose;
    }
    const EntityHandle handle = edm.getHandle(edmIndex);
    if (edmIndex < s_homes.size()) {
        const SeasonHerdHomeSlot& slot = s_homes[edmIndex];
        if (slot.valid && slot.handle == handle) {
            return slot.unoffset;
        }
    }
    storeUnoffsetHome(edmIndex, handle, livePose);
    return livePose;
}

void restoreSeasonHerdHome(size_t edmIndex, Season season) {
    const SeasonHerdRoleRow* row = rowForAnimal(edmIndex);
    if (!row) {
        return;
    }
    auto& edm = EntityDataManager::Instance();
    const Vector2D livePose = edm.getHotDataByIndex(edmIndex).transform.position;
    const Vector2D unoffset = livePose - row->seasonHomeOffset[seasonIndex(season)];
    storeUnoffsetHome(edmIndex, edm.getHandle(edmIndex), unoffset);
    writeBehaviorAnchor(edmIndex, unoffset);
}

bool trySeasonHerdHome(size_t edmIndex, Season season, Vector2D& outHome) {
    if (!seasonHerdOwns(edmIndex, season)) {
        return false;
    }
    const SeasonHerdRoleRow* row = rowForAnimal(edmIndex);
    if (!row) {
        return false;
    }
    Vector2D anchor{};
    if (!liveAnchor(edmIndex, anchor)) {
        return false;
    }
    outHome = anchor + row->seasonHomeOffset[seasonIndex(season)];
    return true;
}

bool tryActiveSeasonHerdWander(BehaviorContext& ctx) {
    Vector2D home{};
    if (!trySeasonHerdHome(ctx.edmIndex, ctx.publishedSeason, home)) {
        return false;
    }
    const Vector2D toHome = home - ctx.transform.position;
    if (toHome.lengthSquared() <=
        SEASON_HERD_ARRIVAL_RADIUS * SEASON_HERD_ARRIVAL_RADIUS) {
        return false;
    }
    const float distance = toHome.length();
    if (distance <= 0.0001f) {
        return false;
    }
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(ctx.edmIndex);
    if (ref.type != BehaviorType::Wander) {
        return false;
    }
    VoidLight::WanderStateData& wander = edm.getWanderState(ref.index);
    wander.currentDirection = toHome / distance;
    return true;
}

void keepActiveSeasonHerdHome(BehaviorContext& ctx) {
    Vector2D home{};
    if (!trySeasonHerdHome(ctx.edmIndex, ctx.publishedSeason, home)) {
        return;
    }
    const Vector2D toHome = home - ctx.transform.position;
    if (toHome.lengthSquared() <=
        SEASON_HERD_ARRIVAL_RADIUS * SEASON_HERD_ARRIVAL_RADIUS) {
        return;
    }
    const float distance = toHome.length();
    if (distance <= 0.0001f) {
        return;
    }
    const Vector2D direction = toHome / distance;
    auto& edm = EntityDataManager::Instance();
    const auto ref = edm.getBehaviorConfigRef(ctx.edmIndex);
    if (ref.type == BehaviorType::Wander) {
        edm.getWanderState(ref.index).currentDirection = direction;
    }
    const float envSpeed = ctx.sharedState.moveSpeed * ctx.envSnapshot.moveSpeedScale;
    ctx.transform.velocity = direction * envSpeed;
}

bool tryCoarseSeasonHerdGoal(size_t edmIndex, Vector2D& outGoal) {
    return trySeasonHerdHome(edmIndex, AIManager::Instance().getPublishedSeason(), outGoal);
}

} // namespace Behaviors
