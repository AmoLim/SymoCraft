#pragma once

#include <symocraft/simulation/session.h>

namespace SymoCraft::Simulation::Detail {
    enum class DropFault { None, Overflow, RejectRemoval, WorldFailure, AfterRemove };
    struct DropMetrics {
        std::size_t steps{}, candidates{}, rays{}, capacities{}, storage_bytes{};
    };
    struct NpcDiagnosticsAdapter {
        static void Inject(SimulationSession&, DropFault);
        static void RejectStoreOnce(SimulationSession&, ECS::EntityId);
        static std::optional<ItemAmount> Sample(const LootPool&, const World::RemovalCell&,
                                                std::span<const std::uint64_t> draws);
        static DropMetrics Metrics(const SimulationSession&);
    };
}
