// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <symocraft/ecs/entity.h>
#include <symocraft/foundation/document.h>
#include <symocraft/world/block_definition.h>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace SymoCraft::Simulation {
    enum class EquipmentSlot { Back, Waist, None };
    struct BlockPlacer {
        std::string block;
        std::optional<World::BlockId> resolved; // Rebuilt from the current world at session creation.
    };
    struct ItemDefinition {
        std::string id;
        int width = 1, height = 1;
        std::uint64_t stack_limit = 1;
        bool rotatable = false;
        EquipmentSlot slot = EquipmentSlot::None;
        int extra_rows = 0, extra_slots = 0;
        std::optional<BlockPlacer> block_placer;
        std::optional<World::BlockId> PlacementBlock() const {
            return block_placer ? block_placer->resolved : std::nullopt;
        }
        int Area() const { return width * height; }
    };
    struct ItemAmount {
        std::string id;
        std::uint64_t quantity{};
        bool operator==(const ItemAmount&) const = default;
    };
    struct InventoryConfig {
        int columns = 8, rows = 4, hotbar_slots = 3, npc_cells = 32;
        std::vector<ItemDefinition> items;
        std::vector<ItemAmount> initial_player;
        std::vector<std::string> initial_bindings;
        static InventoryConfig FromDocuments(const Data::Value& data, const Data::Value& catalogue);
        const ItemDefinition* Find(std::string_view id) const;
    };
    struct Cell {
        int x{}, y{};
        bool operator==(const Cell&) const = default;
    };
    struct ItemStack {
        ItemAmount item;
        Cell cell;
        bool rotated{};
        bool operator==(const ItemStack&) const = default;
    };
    struct PlayerInventory {
        int columns{}, rows{}, unlocked{}, selected{};
        std::vector<ItemStack> stacks;
        std::array<std::string, 2> equipment;
        // Zero based. The suffix beyond unlocked retains suspended bindings.
        std::vector<std::string> bindings;
        bool operator==(const PlayerInventory&) const = default;
    };
    struct InventoryVersion {
        ECS::EntityId actor;
        std::uint64_t revision{};
        bool operator==(const InventoryVersion&) const = default;
    };
    struct InventoryStock {
        std::vector<ItemAmount> totals;
        int used{}, cells{};
        std::uint64_t revision{};
        std::uint64_t Count(std::string_view id) const;
        bool operator==(const InventoryStock&) const = default;
    };
    struct InventorySnapshot {
        ECS::EntityId actor;
        InventoryStock stock;
        std::optional<PlayerInventory> player;
        InventoryVersion Version() const { return {actor, stock.revision}; }
        bool operator==(const InventorySnapshot&) const = default;
    };
    enum class InventoryError {
        None, UnknownItem, InvalidQuantity, Overflow, Insufficient, NoSpace,
        InvalidSlot, RotationForbidden, Stale, PlayerOnly, InvalidTarget, StackFull
    };
    const char* InventoryMessage(InventoryError error);
    const ItemStack* StackAt(const InventoryConfig& config, const PlayerInventory& player, Cell cell);
    enum class EditKind { Move, Organize, Bind, Equip, Unequip, Select, SwapBindings, Unbind };
    struct InventoryEdit {
        EditKind kind{};
        Cell from{}, to{};
        std::uint64_t quantity{}; // Zero moves the whole stack.
        bool rotated{};
        int index{}; // Zero-based hotbar index.
        EquipmentSlot slot = EquipmentSlot::None;
        int other_index{}; // Destination for SwapBindings.
    };
    struct InventoryFootprint {
        Cell cell;
        int width{}, height{};
        bool rotated{};
        bool operator==(const InventoryFootprint&) const = default;
    };
    // The proposed rectangles are also returned for rejected fits (red outlines).
    struct InventoryPreview {
        enum class Operation { None, Move, Split, Merge, Swap, Unequip } operation{};
        std::optional<InventoryFootprint> primary, displaced;
        ItemAmount item, other;
    };
    enum class Transfer { Store, Take };
}
