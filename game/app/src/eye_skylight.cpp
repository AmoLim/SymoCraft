#include "eye_skylight.h"
#include <symocraft/world/constants.h>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace SymoCraft::AppRendering {
namespace {
int SkyLevel(const World::VoxelWorld& world, World::BlockCoord eye) {
    using Coordinate = std::tuple<int,int,int>;
    std::map<std::pair<int,int>,int> column_tops;
    const auto sky_above = [&](World::BlockCoord cell) {
        const auto [it, inserted] = column_tops.try_emplace({cell.x,cell.z}, -1);
        if (inserted) {
            for (int y = k_chunk_height - 1; y >= 0; --y) {
                const auto sample = world.QueryBlock({cell.x,y,cell.z});
                if (sample.status == World::BlockQueryStatus::OutsideWorld) break;
                if (sample.block != BlockConstants::AIR_BLOCK) { it->second = y; break; }
            }
        }
        return cell.y > it->second;
    };
    if (sky_above(eye)) return 15;

    // A directly sky-lit cell supplies level 15. A face-adjacent transparent
    // cell can receive one level less; opaque cells interrupt the path.
    constexpr std::array<glm::ivec3,6> sides{{{0,1,0},{1,0,0},{-1,0,0},{0,0,1},{0,0,-1},{0,-1,0}}};
    std::vector<World::BlockCoord> front{eye}, next;
    std::set<Coordinate> visited{{eye.x,eye.y,eye.z}};
    for (int level = 15; level > 0; --level) {
        next.clear();
        for (auto cell : front) {
            const auto sample = world.QueryBlock(cell);
            if (sample.status == World::BlockQueryStatus::OutsideWorld) return level;
            if (!sample.block.IsTransparent()) continue;
            if (sky_above(cell)) return level;
            for (auto offset : sides) {
                const auto neighbor = cell + offset;
                if (visited.emplace(neighbor.x,neighbor.y,neighbor.z).second)
                    next.push_back(neighbor);
            }
        }
        if (next.empty()) break;
        front.swap(next);
    }
    return 0;
}
}

float EyeSkylight::Update(const World::VoxelWorld& world, const glm::vec3& eye,
                          double active_seconds, bool world_changed) {
    const auto cell = World::TryToBlockCoord(eye);
    const bool first = !eye_cell_ || world_id_ != world.Identity();
    if (first || world_changed || cell != eye_cell_) {
        level_ = cell ? SkyLevel(world, *cell) : 15;
        eye_cell_ = cell;
        world_id_ = world.Identity();
    }
    // The package smooths the normalized raw sky light over five ticks.
    const double brightness = level_ / 15.0;
    if (first) smooth_ = brightness;
    else smooth_ = brightness + (smooth_ - brightness) * std::exp2(-4.0 * active_seconds);
    return static_cast<float>(smooth_);
}
}
