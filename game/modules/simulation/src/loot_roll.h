// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <symocraft/simulation/content.h>
#include <stdexcept>

namespace SymoCraft::Simulation::Detail {
    // Draw inclusive integer intervals. Fixed outcomes need no entropy.
    template<class Draw>
    std::optional<ItemAmount> Roll(const LootPool& pool, const World::RemovalCell& cell, Draw&& draw) {
        if ((pool.original_tree_leaf && !cell.original_tree_leaf) ||
            (pool.removal && *pool.removal != cell.cause)) return std::nullopt;
        auto offset = pool.entries.size() == 1 ? 0 : draw(0, pool.total_weight - 1);
        for (const auto& entry : pool.entries) {
            if (offset < entry.weight) {
                if (!entry.item) return std::nullopt;
                const auto count = entry.minimum == entry.maximum ? entry.minimum : draw(entry.minimum, entry.maximum);
                return ItemAmount{*entry.item, count};
            }
            offset -= entry.weight;
        }
        throw std::logic_error("Inconsistent validated loot pool");
    }
}
