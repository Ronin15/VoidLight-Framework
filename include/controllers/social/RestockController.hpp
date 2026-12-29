/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef RESTOCK_CONTROLLER_HPP
#define RESTOCK_CONTROLLER_HPP

/**
 * @file RestockController.hpp
 * @brief Restock domain controller for village merchant stock
 *
 * Owns restock logic and the restock registry. A restock row names which
 * harvested handles a merchant accepts and the stock ceiling. Drain reads
 * EDM pending records on the main thread and moves stock through existing
 * inventory APIs. SocialController stays player merchant trade.
 *
 * Ownership: ControllerRegistry owns the controller instance.
 */

#include "controllers/ControllerBase.hpp"
#include "controllers/IUpdatable.hpp"
#include "entities/EntityHandle.hpp"
#include "managers/EntityDataTypes.hpp"
#include "utils/ResourceHandle.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace VoidLight {
struct SettlementRecord;
}

struct RestockCeiling {
    VoidLight::ResourceHandle handle{};
    int quantity{0};
};

struct RestockRow {
    std::string id;
    std::vector<RestockCeiling> ceilings;
};

class RestockController : public ControllerBase, public IUpdatable {
public:
    RestockController();
    ~RestockController() override = default;

    RestockController(RestockController&&) noexcept = default;
    RestockController& operator=(RestockController&&) noexcept = default;

    void subscribe() override;
    [[nodiscard]] std::string_view getName() const override { return "RestockController"; }

    void update(float deltaTime) override;

    void setRows(std::vector<RestockRow> rows);
    void clearRows();

private:
    [[nodiscard]] const RestockRow* findVillageMerchantRow() const;
    [[nodiscard]] int ceilingFor(const RestockRow& row, VoidLight::ResourceHandle handle) const;
    void collectSettlementMerchants();
    [[nodiscard]] EntityHandle merchantForSettlement(const VoidLight::SettlementRecord& settlement) const;
    void dispatchRestocked(EntityHandle ownerHandle,
        VoidLight::ResourceHandle resourceHandle,
        int oldQuantity,
        int newQuantity) const;

    std::vector<RestockRow> m_rows;
    std::vector<RestockPending> m_pendingScratch;
    std::vector<size_t> m_merchantScratch;
};

#endif // RESTOCK_CONTROLLER_HPP
