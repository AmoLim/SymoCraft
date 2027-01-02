// SPDX-License-Identifier: Apache-2.0
#include "inventory_internal.h"

#include <symocraft/simulation/session.h>
#include <algorithm>
#include <limits>
#include <tuple>
#include <unordered_map>

namespace SymoCraft::Simulation {
    namespace {
        const Data::Value::Sequence& Sequence(const Data::Value& data, std::string_view name) {
            const auto* list = std::get_if<Data::Value::Sequence>(&data[name].storage());
            if (!list) throw std::invalid_argument("Expected inventory list: " + std::string(name));
            return *list;
        }
        void CheckItemFields(const Data::Value& item) {
            if (!item.IsMap()) throw std::invalid_argument("Expected item definition");
            for (const auto& [key, value] : std::get<Data::Value::Mapping>(item.storage())) {
                if (key == "category")
                    throw std::invalid_argument("Item " + item["id"].as<std::string>() + ": category retired, use item_tags");
                if (key == "places")
                    throw std::invalid_argument("Item " + item["id"].as<std::string>() + ": places retired, use components.block_placer.block");
                // Distinguish an omitted mapping from explicit null.
                if (key == "components" && !value.IsMap())
                    throw std::invalid_argument("Item " + item["id"].as<std::string>() + ".components: expected mapping");
            }
        }
        std::optional<BlockPlacer> ReadComponents(const Data::Value& components, const std::string& id) {
            if (!components) return std::nullopt;
            const auto path = "Item " + id + ".components.";
            std::optional<BlockPlacer> placer;
            for (const auto& [name, component] : std::get<Data::Value::Mapping>(components.storage())) {
                if (name != "block_placer")
                    throw std::invalid_argument(path + name + ": unknown component");
                if (!component.IsMap())
                    throw std::invalid_argument(path + name + ": expected mapping");
                const auto* block = std::get_if<std::string>(&component["block"].storage());
                if (!block || block->empty() || block->find_first_of("# \t\r\n\v\f") != std::string::npos)
                    throw std::invalid_argument(path + name + ".block: expected a concrete block name" +
                                                (block ? ", got " + *block : ""));
                if (component.size() != 1 || placer)
                    throw std::invalid_argument(path + name + ": expected only one block field");
                placer = BlockPlacer{*block};
            }
            return placer;
        }
        int Number(const Data::Value& node, std::string_view name) {
            const auto& value = node[name].storage();
            if (auto n = std::get_if<std::uint64_t>(&value); n && *n <= INT_MAX) return static_cast<int>(*n);
            if (auto n = std::get_if<std::int64_t>(&value); n && *n >= 0 && *n <= INT_MAX) return static_cast<int>(*n);
            throw std::invalid_argument("Invalid inventory number: " + std::string(name));
        }
    }
    InventoryConfig InventoryConfig::FromDocuments(const Data::Value& data, const Data::Value& catalogue) {
        InventoryConfig config;
        config.columns = Number(data, "columns");
        config.rows = Number(data, "rows");
        config.hotbar_slots = Number(data, "hotbar_slots");
        config.npc_cells = Number(data, "npc_cells");
        if (data["items"]) {
            for (const auto& node : Sequence(data, "items")) CheckItemFields(node);
            throw std::invalid_argument("Move inventory.yaml item definitions to items.yaml");
        }
        for (const auto& node : Sequence(catalogue, "items")) {
            CheckItemFields(node);
            ItemDefinition item;
            item.id = node["id"].as<std::string>();
            item.width = Number(node, "width");
            item.height = Number(node, "height");
            item.stack_limit = Number(node, "limit");
            item.rotatable = std::get<bool>(node["rotate"].storage());
            item.block_placer = ReadComponents(node["components"], item.id);
            if (node["slot"]) {
                auto slot = node["slot"].as<std::string>();
                if (slot == "back") item.slot = EquipmentSlot::Back;
                else if (slot == "waist") item.slot = EquipmentSlot::Waist;
                else throw std::invalid_argument("Unknown equipment slot for " + item.id);
            }
            if (node["extra_rows"]) item.extra_rows = Number(node, "extra_rows");
            if (node["extra_slots"]) item.extra_slots = Number(node, "extra_slots");
            config.items.push_back(std::move(item));
        }
        for (const auto& node : Sequence(data, "initial"))
            config.initial_player.push_back({node["id"].as<std::string>(), static_cast<std::uint64_t>(Number(node, "count"))});
        for (const auto& id : Sequence(data, "hotbar"))
            config.initial_bindings.push_back(id.as<std::string>());
        return config;
    }

    const ItemDefinition* InventoryConfig::Find(std::string_view id) const {
        for (const auto& item : items) if (item.id == id) return &item;
        return nullptr;
    }
    std::uint64_t InventoryStock::Count(std::string_view id) const {
        for (const auto& item : totals) if (item.id == id) return item.quantity;
        return 0;
    }
    const ItemStack* StackAt(const InventoryConfig& config, const PlayerInventory& player, Cell cell) {
        for (const auto& stack : player.stacks) {
            const auto& item = *config.Find(stack.item.id);
            if (cell.x >= stack.cell.x && cell.y >= stack.cell.y &&
                cell.x - stack.cell.x < (stack.rotated ? item.height : item.width) &&
                cell.y - stack.cell.y < (stack.rotated ? item.width : item.height)) return &stack;
        }
        return nullptr;
    }
    const char* InventoryMessage(InventoryError error) {
        switch (error) {
        case InventoryError::None: return "";
        case InventoryError::UnknownItem: return "UNKNOWN ITEM";
        case InventoryError::InvalidQuantity: return "INVALID QUANTITY";
        case InventoryError::Overflow: return "QUANTITY OVERFLOW";
        case InventoryError::Insufficient: return "NOT ENOUGH IN STORAGE";
        case InventoryError::NoSpace: return "NOT ENOUGH SPACE";
        case InventoryError::InvalidSlot: return "WRONG SLOT";
        case InventoryError::RotationForbidden: return "CANNOT ROTATE";
        case InventoryError::Stale: return "INVENTORY CHANGED";
        case InventoryError::PlayerOnly: return "PLAYER ONLY";
        case InventoryError::InvalidTarget: return "INVALID TARGET";
        case InventoryError::StackFull: return "STACK LIMIT";
        }
        return "INVALID ACTION";
    }
}

namespace SymoCraft::Simulation::Detail {
    namespace {
        using Error = InventoryError;
        using Quantity = std::uint64_t;
        constexpr auto max_quantity = (std::numeric_limits<Quantity>::max)();
        constexpr auto max_cells = (std::numeric_limits<int>::max)();

        void Order(PlayerInventory& player) {
            std::sort(player.stacks.begin(), player.stacks.end(), [](const ItemStack& a, const ItemStack& b) {
                return std::tie(a.cell.y, a.cell.x) < std::tie(b.cell.y, b.cell.x);
            });
        }
        struct Placement {
            Cell cell;
            bool rotated{};
        };
        InventoryFootprint Footprint(const ItemDefinition& item, Placement at) {
            return {at.cell, at.rotated ? item.height : item.width, at.rotated ? item.width : item.height, at.rotated};
        }
        class Grid {
        public:
            Grid(const InventoryConfig& config, const PlayerInventory& player)
                : width_(player.columns), height_(player.rows), occupied_(width_ * height_, 0) {
                for (const auto& stack : player.stacks)
                    Mark(*config.Find(stack.item.id), {stack.cell, stack.rotated}, true);
            }
            bool Fits(const ItemDefinition& item, Placement at) const {
                const auto [cell, w, h, rotated] = Footprint(item, at);
                const auto [x, y] = cell;
                if (x < 0 || y < 0 || x > width_ - w || y > height_ - h) return false;
                for (int row = y; row < y + h; ++row)
                    for (int col = x; col < x + w; ++col)
                        if (occupied_[row * width_ + col]) return false;
                return true;
            }
            void Mark(const ItemDefinition& item, Placement at, bool value) {
                const auto [cell, w, h, rotated] = Footprint(item, at);
                const auto [x, y] = cell;
                for (int row = y; row < y + h; ++row)
                    std::fill_n(occupied_.begin() + row * width_ + x, w, static_cast<char>(value));
            }
            // The first remaining free cell is either skipped or the top-left of
            // one of the two orientations. Keep the winning layout for admission.
            std::vector<Placement> Plan(const ItemDefinition& item, int wanted) {
                std::vector<Placement> best;
                if (wanted == 0) return best;
                const int size = width_ * height_;
                if (item.Area() == 1) {
                    for (int i = 0; i < size && best.size() < static_cast<size_t>(wanted); ++i)
                        if (!occupied_[i]) best.push_back({{i % width_, i / width_}});
                    return best;
                }
                std::vector<Placement> path;
                std::unordered_map<std::string, size_t> seen;
                const int variants = item.rotatable && item.width != item.height ? 2 : 1;
                auto search = [&](auto& visit, int start, int free) -> void {
                    if (path.size() > best.size()) best = path;
                    for (int i = start; i < size; ++i) {
                        if (best.size() >= static_cast<size_t>(wanted) ||
                            path.size() + free / item.Area() <= best.size()) return;
                        if (occupied_[i]) continue;
                        const Cell cell{i % width_, i / width_};
                        bool checked = false;
                        for (int turn = 0; turn < variants; ++turn) {
                            const Placement at{cell, turn != 0};
                            if (!Fits(item, at)) continue;
                            if (!checked) {
                                auto [found, inserted] = seen.emplace(occupied_.substr(i), path.size());
                                if (!inserted && found->second >= path.size()) return;
                                found->second = path.size();
                                checked = true;
                            }
                            Mark(item, at, true);
                            path.push_back(at);
                            visit(visit, i + 1, free - item.Area());
                            path.pop_back();
                            Mark(item, at, false);
                        }
                        --free;
                    }
                };
                search(search, 0, static_cast<int>(std::count(occupied_.begin(), occupied_.end(), 0)));
                return best;
            }
        private:
            int width_, height_;
            std::string occupied_;
        };

        Quantity Stacks(Quantity count, Quantity limit) {
            return count / limit + (count % limit != 0);
        }

        Error Add(const InventoryConfig& config, InventorySnapshot& draft, const ItemDefinition& item, Quantity count) {
            auto& stock = draft.stock;
            const auto prior = stock.Count(item.id);
            if (count > max_quantity - prior) return Error::Overflow;
            const auto total = prior + count;
            const auto limit = item.stack_limit;
            Quantity needed{};
            if (draft.player) {
                for (auto& stack : draft.player->stacks) {
                    if (stack.item.id != item.id) continue;
                    const auto top = std::min(count, limit - stack.item.quantity);
                    stack.item.quantity += top;
                    count -= top;
                }
                needed = Stacks(count, limit);
            } else {
                needed = Stacks(total, limit) - Stacks(prior, limit);
            }
            if (needed > max_quantity / item.Area()) return Error::Overflow;
            if (needed > static_cast<Quantity>((stock.cells - stock.used) / item.Area())) return Error::NoSpace;
            if (draft.player && needed) {
                auto& player = *draft.player;
                auto plan = Grid(config, player).Plan(item, static_cast<int>(needed));
                if (plan.size() < needed) return Error::NoSpace;
                for (auto at : plan) {
                    const auto amount = std::min(limit, count);
                    player.stacks.push_back({{item.id, amount}, at.cell, at.rotated});
                    count -= amount;
                }
                Order(player);
            }
            stock.used += static_cast<int>(needed) * item.Area();
            if (!prior) stock.totals.push_back({item.id, total});
            else for (auto& entry : stock.totals) if (entry.id == item.id) entry.quantity = total;
            return Error::None;
        }

        Error Take(InventorySnapshot& draft, const ItemDefinition& item, Quantity count) {
            auto& stock = draft.stock;
            const auto prior = stock.Count(item.id);
            if (count > prior) return Error::Insufficient;
            const auto total = prior - count;
            if (draft.player) {
                auto& player = *draft.player;
                for (auto& stack : player.stacks) {
                    if (!count || stack.item.id != item.id) continue;
                    const auto removed = std::min(count, stack.item.quantity);
                    stack.item.quantity -= removed;
                    count -= removed;
                    if (!stack.item.quantity) stock.used -= item.Area();
                }
                // Equipped pieces only leave storage through an explicit gear operation.
                if (count) return Error::Insufficient;
                std::erase_if(player.stacks, [](const auto& stack) { return !stack.item.quantity; });
                if (!total) for (auto& id : player.bindings) if (id == item.id) id.clear();
            } else {
                const auto released = Stacks(prior, item.stack_limit) - Stacks(total, item.stack_limit);
                stock.used -= static_cast<int>(released) * item.Area();
            }
            for (auto& entry : stock.totals) if (entry.id == item.id) entry.quantity = total;
            std::erase_if(stock.totals, [](const auto& entry) { return !entry.quantity; });
            return Error::None;
        }
    }

    void ValidateInventory(const InventoryConfig& config) {
        if (config.columns <= 0 || config.rows <= 0 || config.columns > max_cells / config.rows)
            throw Rejected("Inventory: invalid base grid");
        if (config.hotbar_slots <= 0 || config.npc_cells <= 0)
            throw Rejected("Inventory: invalid hotbar or NPC capacity");
        for (const auto& item : config.items) {
            if (item.id.empty() || config.Find(item.id) != &item)
                throw Rejected("Inventory: empty or duplicate item ID " + item.id);
            if (item.width <= 0 || item.height <= 0 || item.width > max_cells / item.height || !item.stack_limit)
                throw Rejected("Inventory: invalid footprint or stack limit for " + item.id);
            if (item.extra_rows < 0 || item.extra_rows > max_cells / config.columns - config.rows ||
                item.extra_slots < 0 || item.extra_slots > max_cells - config.hotbar_slots ||
                (item.extra_rows && item.slot != EquipmentSlot::Back) ||
                (item.extra_slots && item.slot != EquipmentSlot::Waist) ||
                (item.slot != EquipmentSlot::None && item.slot != EquipmentSlot::Back && item.slot != EquipmentSlot::Waist))
                throw Rejected("Inventory: invalid equipment extension for " + item.id);
        }
    }

    Quantity Capacity(const InventoryConfig& config, const InventoryStock& stock,
                      const PlayerInventory* player, const ItemDefinition& item) {
        const auto count = stock.Count(item.id);
        Quantity remaining = max_quantity - count;
        if (!remaining) return 0;
        const auto limit = item.stack_limit;
        int slots = (stock.cells - stock.used) / item.Area();
        if (player) {
            for (const auto& stack : player->stacks) if (stack.item.id == item.id)
                remaining -= std::min(remaining, limit - stack.item.quantity);
            if (slots && remaining && item.Area() > 1)
                slots = static_cast<int>(Grid(config, *player).Plan(item, slots).size());
        } else if (count % limit) remaining -= std::min(remaining, limit - count % limit);
        const auto extra = remaining / limit < static_cast<Quantity>(slots) ? remaining : slots * limit;
        return (max_quantity - count - remaining) + extra;
    }

    InventoryError TransferItems(const InventoryConfig& config, InventorySnapshot& draft,
                                 Transfer direction, std::span<const ItemAmount> batch, std::string* failed_id) {
        if (direction != Transfer::Store && direction != Transfer::Take) return Error::InvalidTarget;
        if (batch.empty()) return Error::InvalidQuantity;
        std::vector<ItemAmount> combined;
        for (const auto& entry : batch) {
            if (failed_id) *failed_id = entry.id;
            if (!entry.quantity) return Error::InvalidQuantity;
            if (!config.Find(entry.id)) return Error::UnknownItem;
            auto found = std::find_if(combined.begin(), combined.end(), [&](const auto& a) { return a.id == entry.id; });
            if (found == combined.end()) combined.push_back(entry);
            else {
                if (entry.quantity > max_quantity - found->quantity) return Error::Overflow;
                found->quantity += entry.quantity;
            }
        }
        if (draft.stock.revision == max_quantity) return Error::Overflow;
        for (const auto& entry : combined) {
            if (failed_id) *failed_id = entry.id;
            const auto& item = *config.Find(entry.id);
            const auto error = direction == Transfer::Store ? Add(config, draft, item, entry.quantity)
                                                            : Take(draft, item, entry.quantity);
            if (error != Error::None) return error;
        }
        ++draft.stock.revision;
        return Error::None;
    }

    namespace {
        Error Move(const InventoryConfig& config, InventorySnapshot& draft, const InventoryEdit& edit,
                   InventoryPreview* preview) {
            auto& player = *draft.player;
            auto& stacks = player.stacks;
            const auto source = StackAt(config, player, edit.from);
            if (!source) return Error::InvalidTarget;
            auto& start = stacks[source - stacks.data()];
            const auto& item = *config.Find(start.item.id);
            if (edit.rotated && !item.rotatable) return Error::RotationForbidden;
            const auto count = edit.quantity ? edit.quantity : start.item.quantity;
            if (count > start.item.quantity) return Error::InvalidQuantity;
            const bool split = count < start.item.quantity;
            const auto target = StackAt(config, player, edit.to);
            if (target && target != source && target->item.id == start.item.id && item.stack_limit > 1) {
                auto& end = stacks[target - stacks.data()];
                if (preview) {
                    preview->operation = InventoryPreview::Operation::Merge;
                    preview->primary = Footprint(item, {end.cell, end.rotated});
                }
                if (count > item.stack_limit - end.item.quantity) return Error::StackFull;
                end.item.quantity += count;
                if (preview) preview->item = end.item;
                start.item.quantity -= count;
                if (!split) {
                    stacks.erase(stacks.begin() + (source - stacks.data()));
                    draft.stock.used -= item.Area();
                }
                return Error::None;
            }
            Grid grid(config, player);
            if (!split) grid.Mark(item, {start.cell, start.rotated}, false);
            Placement destination{edit.to, edit.rotated};
            if (preview) {
                preview->operation = split ? InventoryPreview::Operation::Split : InventoryPreview::Operation::Move;
                preview->primary = Footprint(item, destination);
                preview->item = {item.id, count};
            }
            if (target && target != source) {
                if (split) return Error::InvalidTarget;
                auto& other = stacks[target - stacks.data()];
                const auto& displaced = *config.Find(other.item.id);
                destination.cell = other.cell;
                grid.Mark(displaced, {other.cell, other.rotated}, false);
                Placement back{start.cell, other.rotated};
                if (preview) {
                    preview->operation = InventoryPreview::Operation::Swap;
                    preview->primary = Footprint(item, destination);
                    preview->displaced = Footprint(displaced, back);
                    preview->other = other.item;
                }
                if (!grid.Fits(displaced, back)) return Error::NoSpace;
                grid.Mark(displaced, back, true);
                other.cell = start.cell;
            }
            if (!grid.Fits(item, destination)) return Error::NoSpace;
            if (split) {
                start.item.quantity -= count;
                stacks.push_back({{item.id, count}, destination.cell, edit.rotated});
                draft.stock.used += item.Area();
            } else {
                start.cell = destination.cell;
                start.rotated = edit.rotated;
            }
            Order(player);
            return Error::None;
        }

        Error Organize(const InventoryConfig& config, InventorySnapshot& draft,
                       const ItemDefinition* pinned = nullptr, Placement target = {}) {
            auto& player = *draft.player;
            auto groups = draft.stock.totals;
            for (auto& group : groups)
                for (const auto& id : player.equipment) if (group.id == id) --group.quantity;
            std::sort(groups.begin(), groups.end(), [&](const auto& a, const auto& b) {
                const auto& left = *config.Find(a.id);
                const auto& right = *config.Find(b.id);
                if (left.Area() != right.Area()) return left.Area() > right.Area();
                return left.id < right.id;
            });
            InventorySnapshot packed;
            packed.stock.cells = draft.stock.cells;
            auto& grid = packed.player.emplace();
            grid.columns = player.columns;
            grid.rows = player.rows;
            if (pinned) {
                if (!Grid(config, grid).Fits(*pinned, target)) return Error::NoSpace;
                grid.stacks.push_back({{pinned->id, 1}, target.cell, target.rotated});
                packed.stock.used = pinned->Area();
                for (auto& group : groups) if (group.id == pinned->id) --group.quantity;
            }
            for (const auto& group : groups) {
                if (!group.quantity) continue;
                const auto result = Add(config, packed, *config.Find(group.id), group.quantity);
                if (result != Error::None) return result;
            }
            player.stacks = std::move(grid.stacks);
            draft.stock.used = packed.stock.used;
            return Error::None;
        }

        Error Gear(const InventoryConfig& config, InventorySnapshot& draft, const InventoryEdit& edit,
                   InventoryPreview* preview) {
            auto& player = *draft.player;
            if (edit.slot != EquipmentSlot::Back && edit.slot != EquipmentSlot::Waist) return Error::InvalidSlot;
            auto& worn = player.equipment[static_cast<size_t>(edit.slot)];
            const auto* returning = config.Find(worn);
            if (edit.kind == EditKind::Equip) {
                const auto* source = StackAt(config, player, edit.from);
                if (!source) return Error::InvalidTarget;
                const auto* item = config.Find(source->item.id);
                if (item->slot != edit.slot) return Error::InvalidSlot;
                auto& stack = player.stacks[source - player.stacks.data()];
                worn = item->id;
                if (!--stack.item.quantity) {
                    player.stacks.erase(player.stacks.begin() + (source - player.stacks.data()));
                    draft.stock.used -= item->Area();
                }
            } else {
                if (!returning) return Error::InvalidSlot;
                if (edit.rotated && !returning->rotatable) return Error::RotationForbidden;
                worn.clear();
            }
            const auto* bag = config.Find(player.equipment[0]);
            const auto* belt = config.Find(player.equipment[1]);
            player.rows = config.rows + (bag ? bag->extra_rows : 0);
            draft.stock.cells = player.rows * player.columns;
            player.unlocked = config.hotbar_slots + (belt ? belt->extra_slots : 0);
            if (player.bindings.size() < static_cast<size_t>(player.unlocked)) player.bindings.resize(player.unlocked);
            player.selected = std::min(player.selected, player.unlocked - 1);
            if (!returning) return Error::None;

            // Preserve manual placements whenever possible. Never build a grid
            // from a truncated layout, since some anchors may now be outside it.
            const bool clipped = std::any_of(player.stacks.begin(), player.stacks.end(), [&](const auto& stack) {
                const auto& def = *config.Find(stack.item.id);
                return stack.cell.y > player.rows - (stack.rotated ? def.width : def.height);
            });
            if (edit.kind == EditKind::Unequip) {
                const Placement target{edit.to, edit.rotated};
                if (preview) {
                    preview->operation = InventoryPreview::Operation::Unequip;
                    preview->primary = Footprint(*returning, target);
                    preview->item = {returning->id, 1};
                }
                if (clipped) {
                    // Reserve the requested destination and repack the remaining contents.
                    if (StackAt(config, player, edit.to)) return Error::NoSpace;
                    return Organize(config, draft, returning, target);
                }
                if (!Grid(config, player).Fits(*returning, target)) return Error::NoSpace;
                player.stacks.push_back({{returning->id, 1}, edit.to, edit.rotated});
                draft.stock.used += returning->Area();
                Order(player);
                return Error::None;
            }
            if (!clipped) {
                const auto places = Grid(config, player).Plan(*returning, 1);
                if (!places.empty()) {
                    player.stacks.push_back({{returning->id, 1}, places[0].cell, places[0].rotated});
                    draft.stock.used += returning->Area();
                    Order(player);
                    return Error::None;
                }
            }
            return Organize(config, draft);
        }
    }

    InventoryError ApplyEdit(const InventoryConfig& config, InventorySnapshot& draft, const InventoryEdit& edit,
                             InventoryPreview* preview) {
        if (!draft.player) return Error::PlayerOnly;
        if (draft.stock.revision == max_quantity) return Error::Overflow;
        ++draft.stock.revision;
        auto& player = *draft.player;
        switch (edit.kind) {
        case EditKind::Move: return Move(config, draft, edit, preview);
        case EditKind::Organize: return Organize(config, draft);
        case EditKind::Equip:
        case EditKind::Unequip: return Gear(config, draft, edit, preview);
        case EditKind::Select:
            if (edit.index < 0 || edit.index >= player.unlocked) return Error::InvalidSlot;
            player.selected = edit.index;
            return Error::None;
        case EditKind::Unbind:
        case EditKind::SwapBindings: {
            const auto valid = [&](int index) { return index >= 0 && index < player.unlocked; };
            if (!valid(edit.index)) return Error::InvalidSlot;
            auto& source = player.bindings[edit.index];
            if (source.empty()) return Error::InvalidTarget;
            if (edit.kind == EditKind::Unbind) source.clear();
            else {
                if (!valid(edit.other_index)) return Error::InvalidSlot;
                if (edit.other_index == edit.index) return Error::InvalidTarget;
                source.swap(player.bindings[edit.other_index]);
            }
            return Error::None;
        }
        case EditKind::Bind: {
            if (edit.index < 0 || edit.index >= player.unlocked) return Error::InvalidSlot;
            const auto* stack = StackAt(config, player, edit.from);
            if (!stack) return Error::InvalidTarget;
            player.bindings[edit.index] = stack->item.id;
            return Error::None;
        }
        default: return Error::InvalidTarget;
        }
    }

    InventorySnapshot InitialInventory(const InventoryConfig& config, bool player, std::span<const ItemAmount> items) {
        InventorySnapshot result;
        if (player) {
            auto& layout = result.player.emplace();
            layout.columns = config.columns;
            layout.rows = config.rows;
            layout.unlocked = config.hotbar_slots;
            layout.bindings.resize(layout.unlocked);
            result.stock.cells = layout.columns * layout.rows;
        } else result.stock.cells = config.npc_cells;
        if (!items.empty()) {
            std::string failed_id;
            const auto error = TransferItems(config, result, Transfer::Store, items, &failed_id);
            if (error != Error::None) throw Rejected("Initial inventory " + failed_id + ": " + InventoryMessage(error));
        }
        if (player) {
            auto& bindings = result.player->bindings;
            if (config.initial_bindings.size() > bindings.size()) throw Rejected("Initial hotbar exceeds base size");
            for (size_t i = 0; i < config.initial_bindings.size(); ++i) {
                const auto& id = config.initial_bindings[i];
                if (!id.empty() && !result.stock.Count(id)) throw Rejected("Initial hotbar item missing: " + id);
                bindings[i] = id;
            }
        }
        return result;
    }
}
