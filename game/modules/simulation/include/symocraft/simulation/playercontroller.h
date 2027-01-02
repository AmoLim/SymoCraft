#pragma once

#include <symocraft/foundation/math.h>
#include <symocraft/ecs/registry.h>
#include <symocraft/world/world.h>
#include <optional>

namespace SymoCraft { struct RaycastStaticResult; }
namespace SymoCraft::PlayerController {
    struct InteractionInput {
        bool allow_input = true;
        bool place{}, remove{}; // remove signals a completed break, never raw button state.
        std::optional<World::BlockId> material;
    };
    struct InteractionResult {
        std::optional<glm::vec3> selection;
        std::optional<World::EditRequest> edit;
    };
    // The session owns placement requests and commits them with the material debit.
    InteractionResult DoRayCast(ECS::Registry& registry, const World::VoxelWorld& world, ECS::EntityId player,
                                const InteractionInput& input, float& placement_debounce);
    InteractionResult EvaluateHit(ECS::Registry& registry, const World::VoxelWorld& world, ECS::EntityId player,
                                 const RaycastStaticResult& hit, const InteractionInput& input, float& placement_debounce);
}
