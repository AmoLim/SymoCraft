#pragma once

#include <symocraft/ecs/registry.h>
#include <symocraft/simulation/npc.h>
#include <symocraft/simulation/inventory.h>
#include "breaking.h"

namespace SymoCraft::Simulation::Detail {
    class DropRuntime;
    struct NpcComponent {
        NpcConfig config;
        ActionSnapshot action;
        BreakProgress mining;
        ActionSnapshot Snapshot() const {
            auto result = action;
            result.elapsed_seconds = mining.elapsed;
            result.duration_seconds = mining.duration;
            return result;
        }
        glm::vec3 work_position{0.0f};
        double blocked_elapsed{};
        float previous_distance{};
        glm::vec3 step_origin{0.0f};
        double horizontal_distance{};
    };
    class NpcRuntime final {
    public:
        NpcRuntime(ECS::Registry& registry, const World::VoxelWorld& world);
        ECS::EntityId Add(const NpcConfig& config, InventoryStock inventory);
        void Remove(ECS::EntityId entity);
        ActionId Start(ECS::EntityId entity, World::BlockCoord target, const ContentDefinitions& content);
        void Cancel(ECS::EntityId entity, ActionId action);
        NpcSnapshot Inspect(ECS::EntityId entity) const;
        std::vector<NpcDisplay> Displays() const;
        bool Empty() const noexcept { return entities_.empty(); }
        void BeforeAdvance(float seconds);
        void BeforePhysics();
        void AfterPhysics();
        void Pause();
        void Commit(World::VoxelWorld& world, DropRuntime& drops);
    private:
        std::vector<ResourceCount> Resources(ECS::EntityId entity) const;
        NpcComponent& Require(ECS::EntityId entity);
        const NpcComponent& Require(ECS::EntityId entity) const;
        bool ValidWorkPosition(ECS::EntityId entity, const NpcComponent& npc) const;
        bool WorkPointClear(const glm::vec3& position) const;
        void Stop(ECS::EntityId entity, NpcComponent& npc, ActionFailure reason);
        ECS::Registry& registry_;
        const World::VoxelWorld& world_;
        std::vector<ECS::EntityId> entities_;
        ActionId next_action_ = 1;
    };
}
