// SPDX-License-Identifier: Apache-2.0
#include <symocraft/simulation/session.h>
#include "inventory_internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace SymoCraft::Simulation {
    bool TagRegistry::Exists(std::string_view tag) const { return members_.contains(tag); }
    bool TagRegistry::Contains(std::string_view tag, std::string_view member) const {
        const auto it = members_.find(tag);
        return it != members_.end() && std::binary_search(it->second.begin(), it->second.end(), member);
    }
    std::vector<std::string> TagRegistry::Members(std::string_view tag) const {
        const auto it = members_.find(tag);
        return it == members_.end() ? std::vector<std::string>{} : it->second;
    }
    std::vector<std::string> TagRegistry::TagsOf(std::string_view member) const {
        const auto it = tags_.find(member);
        return it == tags_.end() ? std::vector<std::string>{} : it->second;
    }

    namespace {
        using Data::Value;
        using Names = std::set<std::string>;
        using Blocks = std::map<std::string, World::BlockId>;

        // A missing optional field may take its default. Explicit null is invalid.
        void Fields(const Value& node, const std::string& path, std::initializer_list<std::string_view> keys) {
            if (!node.IsMap()) throw Rejected(path + ": expected mapping");
            for (const auto& [name, value] : std::get<Value::Mapping>(node.storage())) {
                if (std::find(keys.begin(), keys.end(), name) == keys.end() || !value)
                    throw Rejected(path + ": unknown or null field " + name);
            }
        }
        const Value::Sequence& List(const Value& value, const std::string& path) {
            if (!value.IsSequence()) throw Rejected(path + ": expected list");
            return std::get<Value::Sequence>(value.storage());
        }
        std::string Id(const Value& node, const std::string& path, bool allow_tag = false) {
            const auto* id = std::get_if<std::string>(&node.storage());
            if (!id) throw Rejected(path + ": expected string ID");
            std::string_view name = *id;
            if (allow_tag && name.starts_with('#')) name.remove_prefix(1);
            if (name.empty() || name.starts_with(':') || name.ends_with(':') ||
                name.find_first_of("# \t\r\n\v\f") != name.npos || name.find(':') != name.rfind(':'))
                throw Rejected(path + ": invalid ID " + *id);
            return *id;
        }
        std::uint64_t Positive(const Value& value, const std::string& path) {
            if (auto n = std::get_if<std::int64_t>(&value.storage()); n && *n > 0) return *n;
            if (auto n = std::get_if<std::uint64_t>(&value.storage()); n && *n > 0) return *n;
            throw Rejected(path + ": expected positive integer");
        }

        template<class Callback>
        void Records(std::span<const ContentDocument> documents, const std::string& key, Callback visit) {
            for (const auto& [source, data] : documents) {
                if (!data[key]) continue;
                const auto path = source + "." + key;
                const auto& records = List(data[key], path);
                for (std::size_t i = 0; i < records.size(); ++i)
                    visit(records[i], path + "[" + std::to_string(i) + "]");
            }
        }

        struct TagNode {
            Names members;
            std::map<std::string, std::string> references; // child -> source
            bool visiting = false;
            bool complete = false;
        };

        // Use an explicit path so a long, valid chain does not consume the native stack.
        template<class Domain, class Index>
        void ExpandTags(std::span<const ContentDocument> documents, const std::string& key,
                        const Domain& domain, Index& members, Index& reverse) {
            std::map<std::string, TagNode> graph;
            Records(documents, key, [&](const Value& record, const std::string& path) {
                Fields(record, path, {"id", "members"});
                const auto tag = Id(record["id"], path + ".id");
                const auto where = path + " " + tag;
                auto& node = graph[tag];
                for (const auto& raw : List(record["members"], where + ".members")) {
                    auto member = Id(raw, where, true);
                    if (member.starts_with('#')) node.references.emplace(member.substr(1), where);
                    else if (domain.contains(member)) node.members.insert(member);
                    else throw Rejected(where + ": unknown member " + member);
                }
            });

            for (auto& [root, start] : graph) {
                if (start.complete) continue;
                std::vector<std::string> path{root};
                while (!path.empty()) {
                    const auto& tag = path.back();
                    auto& node = graph.at(tag);
                    node.visiting = true;
                    if (!node.references.empty()) {
                        auto edge = node.references.begin();
                        const auto& [child, source] = *edge;
                        auto found = graph.find(child);
                        if (found == graph.end()) throw Rejected(source + ": unknown tag #" + child);
                        const auto& next = found->second;
                        if (next.visiting) {
                            auto error = source + ": cycle ";
                            for (const auto& step : path) error += step + " -> ";
                            throw Rejected(error + child);
                        }
                        if (!next.complete) {
                            path.push_back(child);
                            continue;
                        }
                        node.members.insert(next.members.begin(), next.members.end());
                        node.references.erase(edge);
                        continue;
                    }
                    node.visiting = false;
                    node.complete = true;
                    members[tag].assign(node.members.begin(), node.members.end());
                    path.pop_back();
                }
            }
            for (const auto& [tag, ids] : members)
                for (const auto& id : ids) reverse[id].push_back(tag);
        }

        template<class Bind>
        void ForBlocks(const Blocks& blocks, const TagRegistry& tags, const std::string& target,
                       const std::string& source, Bind bind) {
            if (target.starts_with('#')) {
                const auto tag = target.substr(1);
                if (!tags.Exists(tag)) throw Rejected(source + ": unknown block tag");
                for (const auto& name : tags.Members(tag)) bind(name);
            } else {
                if (!blocks.contains(target)) throw Rejected(source + ": unknown block");
                bind(target);
            }
        }

        void ReadBlockComponents(std::span<const ContentDocument> documents, const Blocks& blocks,
                                 ContentDefinitions& result) {
            struct Candidate { Mineable value; std::string source; };
            struct Choices { std::vector<Candidate> exact, defaults; };
            std::map<std::string, Choices> choices;
            Records(documents, "block_components", [&](const Value& record, const std::string& path) {
                const auto target = Id(record["target"], path + ".target", true);
                const auto source = path + " " + target;
                Fields(record, source, {"target", "components"});
                const auto& components = record["components"];
                Fields(components, source + ".components", {"mineable"});
                const auto& node = components["mineable"];
                const auto where = source + ".components.mineable";
                Fields(node, where, {"hardness", "preferred_tool"});
                const auto& hardness = node["hardness"];
                const bool numeric = hardness.IsScalar() && !std::holds_alternative<bool>(hardness.storage()) &&
                                     !std::holds_alternative<std::string>(hardness.storage());
                const double work = numeric ? hardness.as<double>() : 0.0;
                if (!std::isfinite(work) || work <= 0)
                    throw Rejected(where + ".hardness: expected finite positive number");
                Mineable value{work, std::nullopt};
                if (node["preferred_tool"]) {
                    const auto tool = Id(node["preferred_tool"], where + ".preferred_tool", true);
                    if (!tool.starts_with('#') || !result.item_tags.Exists(tool.substr(1)))
                        throw Rejected(where + ".preferred_tool: expected registered item tag, got " + tool);
                    value.preferred_tool = ItemTag{tool.substr(1)};
                }
                ForBlocks(blocks, result.block_tags, target, source, [&](const std::string& name) {
                    if (name == "air_block" || name == "water_still")
                        throw Rejected(where + ": invalid target " + name);
                    auto& group = choices[name];
                    (target.starts_with('#') ? group.defaults : group.exact).push_back({value, where});
                });
            });
            for (const auto& [name, group] : choices) {
                const auto& chosen = group.exact.empty() ? group.defaults : group.exact;
                for (const auto& candidate : chosen)
                    if (candidate.value != chosen.front().value)
                        throw Rejected(name + ": conflicting components " + chosen.front().source +
                                       " and " + candidate.source);
                result.mineable.emplace(blocks.at(name), chosen.front().value);
            }
        }

        void Add(LootPool& pool, LootEntry entry, const Names& items, const std::string& path) {
            if (entry.item && !items.contains(*entry.item)) throw Rejected(path + ": unknown item " + *entry.item);
            if (entry.weight > (std::numeric_limits<std::uint64_t>::max)() - pool.total_weight)
                throw Rejected(path + ": pool weight overflow");
            pool.total_weight += entry.weight;
            pool.entries.push_back(std::move(entry));
        }

        LootEntry ReadEntry(const Value& value, const std::string& path) {
            Fields(value, path, {"item", "empty", "count", "weight"});
            LootEntry entry;
            if (value["weight"]) entry.weight = Positive(value["weight"], path + ".weight");
            if (value["empty"]) {
                const auto flag = std::get_if<bool>(&value["empty"].storage());
                if (!flag || !*flag || value["item"] || value["count"])
                    throw Rejected(path + ": invalid empty outcome");
                return entry;
            }
            entry.item = Id(value["item"], path + ".item");
            const auto& count = value["count"];
            if (count.IsMap()) {
                Fields(count, path + ".count", {"min", "max"});
                entry.minimum = Positive(count["min"], path + ".count.min");
                entry.maximum = Positive(count["max"], path + ".count.max");
                if (entry.minimum > entry.maximum) throw Rejected(path + ": inverted count range");
            } else if (count) entry.minimum = entry.maximum = Positive(count, path + ".count");
            return entry;
        }

        LootTable ReadTable(const Value& record, const Names& items, const std::string& path) {
            LootTable table;
            for (const auto& value : List(record["pools"], path + ".pools")) {
                const auto where = path + ".pools[" + std::to_string(table.size()) + "]";
                Fields(value, where, {"entries", "condition", "removal"});
                auto& pool = table.emplace_back();
                if (value["condition"]) {
                    if (Id(value["condition"], where) != "original_tree_leaf")
                        throw Rejected(where + ": unknown condition");
                    pool.original_tree_leaf = true;
                }
                if (value["removal"]) {
                    const auto cause = Id(value["removal"], where + ".removal");
                    if (cause == "direct") pool.removal = World::RemovalCause::Direct;
                    else if (cause == "auto_clear") pool.removal = World::RemovalCause::AutoClear;
                    else throw Rejected(where + ": unknown removal condition " + cause);
                }
                for (const auto& raw : List(value["entries"], where + ".entries")) {
                    const auto at = where + ".entries[" + std::to_string(pool.entries.size()) + "]";
                    Add(pool, ReadEntry(raw, at), items, at);
                }
                if (pool.entries.empty()) throw Rejected(where + ": empty pool");
            }
            if (table.empty()) throw Rejected(path + ": no pools");
            return table;
        }

        struct Choices {
            std::map<std::string, std::string> exact, defaults; // table -> binding source
            Names appended;
        };

        LootTable InlineTable(const World::BlockLoot& declaration, const Names& items, const std::string& name) {
            LootTable table;
            for (const auto& drop : declaration.drops) {
                const auto path = name + ".drops[" + std::to_string(table.size()) + "]";
                auto& pool = table.emplace_back();
                Add(pool, {drop.item, drop.minimum, drop.maximum, drop.weight}, items, path);
                if (drop.empty_weight) Add(pool, {std::nullopt, 1, 1, *drop.empty_weight}, items, path);
            }
            return table;
        }
    }

    ContentDefinitions ContentDefinitions::Build(const World::VoxelWorld& world, const InventoryConfig& inventory,
                                                  std::span<const ContentDocument> documents) {
        Detail::ValidateInventory(inventory);
        ContentDefinitions result;
        Names items;
        for (const auto& item : inventory.items) items.insert(item.id);
        const auto names = world.BlockNames();
        const Blocks blocks(names.begin(), names.end());
        for (const auto& [source, data] : documents)
            Fields(data, source, {"item_tags", "block_tags", "loot_tables", "bindings", "block_components"});
        ExpandTags(documents, "item_tags", items, result.item_tags.members_, result.item_tags.tags_);
        ExpandTags(documents, "block_tags", blocks, result.block_tags.members_, result.block_tags.tags_);

        ReadBlockComponents(documents, blocks, result);
        Records(documents, "loot_tables", [&](const Value& record, const std::string& path) {
            Fields(record, path, {"id", "pools"});
            const auto id = Id(record["id"], path + ".id");
            if (!result.tables.emplace(id, ReadTable(record, items, path + " " + id)).second)
                throw Rejected(path + ": duplicate loot table " + id);
        });

        std::map<std::string, Choices> choices;
        Records(documents, "bindings", [&](const Value& record, const std::string& path) {
            Fields(record, path, {"target", "loot_table", "mode"});
            const auto target = Id(record["target"], path + ".target", true);
            const auto table = Id(record["loot_table"], path + ".loot_table");
            const auto source = path + " " + target + " -> " + table;
            if (!result.tables.contains(table)) throw Rejected(source + ": unknown loot table");
            const auto mode = record["mode"] ? Id(record["mode"], path + ".mode") : "base";
            if (mode != "append" && mode != "base") throw Rejected(source + ": unknown mode " + mode);
            const auto bind = [&](const std::string& name) {
                auto& rules = choices[name];
                if (mode == "append") rules.appended.insert(table);
                else (target.starts_with('#') ? rules.defaults : rules.exact).emplace(table, source);
            };
            ForBlocks(blocks, result.block_tags, target, source, bind);
        });

        for (const auto& [name, id] : blocks) {
            const auto declaration = world.LootDeclaration(id);
            if (!declaration && !choices.contains(name)) continue;
            auto& rules = choices[name];
            auto& products = result.products[id];
            if (declaration) {
                if (!rules.exact.empty())
                    throw Rejected(name + ": block declaration conflicts with " + rules.exact.begin()->second);
                if (declaration->table) {
                    if (!result.tables.contains(*declaration->table))
                        throw Rejected(name + ": unknown loot_table " + *declaration->table);
                    rules.exact.emplace(*declaration->table, name);
                } else {
                    products.base = InlineTable(*declaration, items, name);
                    rules.defaults.clear(); // Even an explicit empty list overrides defaults.
                }
            }
            const auto& base = rules.exact.empty() ? rules.defaults : rules.exact;
            products.has_base = declaration.has_value() || !base.empty();
            if (base.size() > 1)
                throw Rejected(name + ": conflicting loot bindings " + base.begin()->second + " and " + base.rbegin()->second);
            if (!base.empty()) {
                products.base = result.tables.at(base.begin()->first);
                rules.appended.erase(base.begin()->first);
            }
            for (const auto& table : rules.appended) {
                const auto& pools = result.tables.at(table);
                products.appended.insert(products.appended.end(), pools.begin(), pools.end());
            }
        }
        return result;
    }
}
