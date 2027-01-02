// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <symocraft/simulation/inventory.h>

namespace SymoCraft::Simulation::Detail {
    InventoryError ApplyEdit(const InventoryConfig& config, InventorySnapshot& draft, const InventoryEdit& edit,
                             InventoryPreview* preview = nullptr);
    void ValidateInventory(const InventoryConfig& config);
    InventorySnapshot InitialInventory(const InventoryConfig& config, bool player, std::span<const ItemAmount> items);
    std::uint64_t Capacity(const InventoryConfig& config, const InventoryStock& stock,
                           const PlayerInventory* player, const ItemDefinition& item);
    InventoryError TransferItems(const InventoryConfig& config, InventorySnapshot& draft,
                                 Transfer direction, std::span<const ItemAmount> batch, std::string* failed_id = nullptr);
}
