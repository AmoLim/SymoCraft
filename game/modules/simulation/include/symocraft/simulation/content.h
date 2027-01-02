// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <symocraft/simulation/inventory.h>
#include <symocraft/world/world.h>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace SymoCraft::Simulation {
    struct ContentDocument {
        std::string source;
        Data::Value data;
    };

    class TagRegistry {
    public:
        bool Exists(std::string_view tag) const;
        bool Contains(std::string_view tag, std::string_view member) const;
        std::vector<std::string> Members(std::string_view tag) const;
        std::vector<std::string> TagsOf(std::string_view member) const;
    private:
        friend struct ContentDefinitions;
        using Index = std::map<std::string, std::vector<std::string>, std::less<>>;
        Index members_, tags_;
    };

    struct ItemTag {
        std::string id;
        bool operator==(const ItemTag&) const = default;
    };
    struct Mineable {
        double hardness;
        std::optional<ItemTag> preferred_tool;
        bool operator==(const Mineable&) const = default;
    };

    struct LootEntry {
        std::optional<std::string> item; // Absent for an explicit empty outcome.
        std::uint64_t minimum = 1, maximum = 1, weight = 1;
        bool operator==(const LootEntry&) const = default;
    };
    struct LootPool {
        bool original_tree_leaf = false;
        std::optional<World::RemovalCause> removal;
        std::vector<LootEntry> entries;
        std::uint64_t total_weight = 0;
        bool operator==(const LootPool&) const = default;
    };
    using LootTable = std::vector<LootPool>;
    struct BlockProducts {
        bool has_base = false; // Explicit empty lists suppress the default material.
        LootTable base;
        LootTable appended;
    };

    // An owned description. No world, inventory, parser or random state is retained.
    struct ContentDefinitions {
        TagRegistry item_tags, block_tags;
        std::map<World::BlockId, Mineable> mineable;
        std::map<std::string, LootTable> tables;
        std::map<World::BlockId, BlockProducts> products;
        static ContentDefinitions Build(const World::VoxelWorld& world, const InventoryConfig& inventory,
                                        std::span<const ContentDocument> documents);
    };
}
