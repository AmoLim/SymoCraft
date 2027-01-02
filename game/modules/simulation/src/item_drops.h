// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "diagnostics/npc_diagnostics.h"
#include "physics_adapter.h"
#include <map>
#include <random>

namespace SymoCraft::Simulation::Detail {
    class DropRuntime {
    public:
        DropRuntime() = default;
        DropRuntime(const World::VoxelWorld&, const InventoryConfig&, const DropSettings&, const ContentDefinitions&);
        bool Enabled() const noexcept { return !products_.empty(); }
        bool Empty() const noexcept { return piles_.empty(); }
        void BeginFrame() noexcept;
        void Step(const World::VoxelWorld&);
        ActionFailure Remove(World::VoxelWorld&, const World::HarvestTarget&, ECS::EntityId, ActionId);
        void Collect(SimulationSession&, ECS::Registry&, const World::VoxelWorld&,
                     std::uint64_t session_id, std::uint64_t frame_id, bool advancing);
        std::vector<ItemDrop> Snapshot() const;
        const std::vector<Pickup>& Pickups() const noexcept { return pickups_; }
    private:
        struct Pile {
            std::uint64_t id;
            ItemAmount item;
            Physics::BodyState body;
            bool checked{};
        };
        bool player_pickup_{};
        std::mt19937_64 random_;
        std::map<World::BlockId, LootTable> products_;
        std::vector<Pile> piles_;
        std::vector<Pickup> pickups_;
        std::uint64_t published_{}, previous_{};
        friend struct NpcDiagnosticsAdapter;
        DropFault fault_{};
        std::optional<ECS::EntityId> reject_store_;
        DropMetrics metrics_;
    };
}
