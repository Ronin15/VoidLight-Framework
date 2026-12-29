/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#include "controllers/social/RestockController.hpp"
#include "core/Logger.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/WorldManager.hpp"
#include "utils/JsonReader.hpp"
#include "utils/ResourcePath.hpp"
#include "world/WorldData.hpp"
#include <algorithm>
#include <format>
#include <limits>

namespace {
constexpr const char* VILLAGE_MERCHANT_ROW = "village_merchant";
}

RestockController::RestockController() {
    m_pendingScratch.reserve(64);
    m_merchantScratch.reserve(256);
}

void RestockController::subscribe() {
    if (checkAlreadySubscribed()) {
        return;
    }

    m_rows.clear();
    VoidLight::JsonReader reader;
    const std::string jsonPath = VoidLight::ResourcePath::resolve("res/data/restock.json");
    if (reader.loadFromFile(jsonPath)) {
        const VoidLight::JsonValue& root = reader.getRoot();
        if (root.isObject() && root.hasKey("rows") && root["rows"].isArray()) {
            const auto& rtm = ResourceTemplateManager::Instance();
            const VoidLight::JsonValue& rows = root["rows"];
            for (size_t i = 0; i < rows.size(); ++i) {
                const VoidLight::JsonValue& rowValue = rows[i];
                if (!rowValue.isObject() || !rowValue.hasKey("id") || !rowValue["id"].isString()) {
                    continue;
                }

                RestockRow row;
                row.id = rowValue["id"].asString();
                if (rowValue.hasKey("ceiling") && rowValue["ceiling"].isArray()) {
                    const VoidLight::JsonValue& ceilings = rowValue["ceiling"];
                    for (size_t c = 0; c < ceilings.size(); ++c) {
                        const VoidLight::JsonValue& ceilingValue = ceilings[c];
                        if (!ceilingValue.isObject() || !ceilingValue.hasKey("id") ||
                            !ceilingValue["id"].isString() || !ceilingValue.hasKey("quantity") ||
                            !ceilingValue["quantity"].isNumber()) {
                            continue;
                        }
                        const auto handle = rtm.getHandleById(ceilingValue["id"].asString());
                        const int quantity = ceilingValue["quantity"].asInt();
                        if (!handle.isValid() || quantity <= 0) {
                            continue;
                        }
                        row.ceilings.push_back(RestockCeiling{handle, quantity});
                    }
                }
                m_rows.push_back(std::move(row));
            }
        }
    }

    setSubscribed(true);
    VOIDLIGHT_INFO("RestockController", "RestockController subscribed");
}

void RestockController::setRows(std::vector<RestockRow> rows) {
    m_rows = std::move(rows);
}

void RestockController::clearRows() {
    m_rows.clear();
}

const RestockRow* RestockController::findVillageMerchantRow() const {
    for (const auto& row : m_rows) {
        if (row.id == VILLAGE_MERCHANT_ROW) {
            return &row;
        }
    }
    return nullptr;
}

int RestockController::ceilingFor(const RestockRow& row, VoidLight::ResourceHandle handle) const {
    for (const auto& ceiling : row.ceilings) {
        if (ceiling.handle == handle) {
            return ceiling.quantity;
        }
    }
    return 0;
}

void RestockController::collectSettlementMerchants() {
    m_merchantScratch.clear();
    auto& edm = EntityDataManager::Instance();
    const auto npcIndices = edm.getIndicesByKind(EntityKind::NPC);
    for (const size_t idx : npcIndices) {
        const EntityHandle handle = edm.getHandle(idx);
        if (!edm.isNPCMerchant(handle)) {
            continue;
        }
        m_merchantScratch.push_back(idx);
    }
}

EntityHandle RestockController::merchantForSettlement(
    const VoidLight::SettlementRecord& settlement) const {
    auto& edm = EntityDataManager::Instance();
    size_t bestIndex = std::numeric_limits<size_t>::max();
    EntityHandle bestHandle{};
    for (const size_t idx : m_merchantScratch) {
        const EntityHandle handle = edm.getHandle(idx);
        if (!handle.isValid() || edm.getIndex(handle) != idx) {
            continue;
        }
        const Vector2D position = edm.getTransformByIndex(idx).position;
        if (!settlement.containsPixel(position.getX(), position.getY())) {
            continue;
        }
        if (idx < bestIndex) {
            bestIndex = idx;
            bestHandle = handle;
        }
    }
    return bestHandle;
}

void RestockController::dispatchRestocked(EntityHandle ownerHandle,
    VoidLight::ResourceHandle resourceHandle,
    int oldQuantity,
    int newQuantity) const {
    if (oldQuantity == newQuantity) {
        return;
    }

    EventManager::Instance().triggerResourceChange(
        ownerHandle, resourceHandle, oldQuantity, newQuantity, "restocked",
        EventManager::DispatchMode::Deferred);
}

void RestockController::update(float) {
    auto& edm = EntityDataManager::Instance();
    edm.copyRestockPending(m_pendingScratch);
    if (m_pendingScratch.empty()) {
        return;
    }
    edm.clearRestockPending();

    collectSettlementMerchants();
    const RestockRow* row = findVillageMerchantRow();
    auto& world = WorldManager::Instance();

    for (const RestockPending& pending : m_pendingScratch) {
        const size_t foragerIdx = edm.getIndex(pending.forager);
        if (foragerIdx == SIZE_MAX) {
            continue;
        }

        const Vector2D foragerPos = edm.getTransformByIndex(foragerIdx).position;
        auto settlement = world.findSettlementAtPixel(foragerPos.getX(), foragerPos.getY());
        if (!settlement) {
            if (const NpcNeedData* need =
                    edm.npcNeedSidecar().get(static_cast<uint32_t>(foragerIdx))) {
                settlement = world.findSettlementAtPixel(need->home.getX(), need->home.getY());
            }
        }
        if (!settlement) {
            continue;
        }

        const EntityHandle merchant = merchantForSettlement(*settlement);
        if (!merchant.isValid() || merchant == pending.forager) {
            continue;
        }
        if (row == nullptr) {
            continue;
        }

        const int ceiling = ceilingFor(*row, pending.resource);
        if (ceiling <= 0) {
            continue;
        }

        const uint32_t foragerInv = edm.getNPCInventoryIndex(pending.forager);
        const uint32_t merchantInv = edm.getNPCInventoryIndex(merchant);
        if (foragerInv == INVALID_INVENTORY_INDEX || merchantInv == INVALID_INVENTORY_INDEX) {
            continue;
        }

        const int merchantStock = edm.getInventoryQuantity(merchantInv, pending.resource);
        const int foragerHeld = edm.getInventoryQuantity(foragerInv, pending.resource);
        const int room = ceiling - merchantStock;
        const int moveQty = std::min({pending.quantity, room, foragerHeld});
        if (moveQty <= 0) {
            continue;
        }
        if (!edm.canAddToInventory(merchantInv, pending.resource, moveQty)) {
            continue;
        }

        const auto transfer =
            edm.transferInventoryItem(foragerInv, merchantInv, pending.resource, moveQty);
        if (!transfer) {
            continue;
        }

        dispatchRestocked(pending.forager, pending.resource, transfer->sourceChange.oldQuantity,
            transfer->sourceChange.newQuantity);
        dispatchRestocked(merchant, pending.resource, transfer->targetChange.oldQuantity,
            transfer->targetChange.newQuantity);
    }
}
