#pragma once

#include <symocraft/world/world.h>
#include <optional>

namespace SymoCraft::AppRendering {
class EyeSkylight {
public:
    float Update(const World::VoxelWorld& world, const glm::vec3& eye,
                 double active_seconds, bool world_changed = false);
private:
    World::WorldId world_id_{};
    std::optional<World::BlockCoord> eye_cell_;
    int level_{15};
    double smooth_{1.0};
};
}
