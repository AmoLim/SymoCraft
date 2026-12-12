#include "scene_mesh_adapter.h"
#include <symocraft/world/constants.h>
#include <array>
#include <stdexcept>

namespace SymoCraft::AppRendering {
namespace {
constexpr float SubmergedFace = -1.0f;
constexpr std::array<glm::ivec3, 6> directions{{{1,0,0},{0,0,1},{-1,0,0},{0,0,-1},{0,1,0},{0,-1,0}}};

void AppendContactFace(MeshData& mesh, glm::ivec3 solid, std::size_t face,
                       const World::BlockDefinitionEntry& material) {
    const auto layer = face < 4 ? material.m_side_texture :
                       face == 4 ? material.m_top_texture : material.m_bottom_texture;
    for (const auto corner : {0, 1, 2, 0, 2, 3}) {
        const auto position = solid + BlockConstants::pos_coords[BlockConstants::vertex_indices[face * 4 + corner]];
        const auto uv = BlockConstants::tex_coords[corner];
        mesh.vertices.push_back({position, {uv.x, 1.0f - uv.y, static_cast<float>(layer)}, SubmergedFace});
    }
}

} // namespace

MeshData CopyMeshWithSubmergedFaces(const World::VoxelWorld& world, const World::WorldMeshRecord& record) {
    const auto water = world.FindBlockId("water_still");
    if (!water || record.vertices.size() % 6 != 0)
        throw std::logic_error("Expected a published world quad mesh and a water material");
    MeshData mesh;
    mesh.vertices.reserve(record.vertices.size());
    for (std::size_t i = 0; i < record.vertices.size(); i += 6) {
        const auto quad = record.vertices.subspan(i, 6);
        const auto a = quad[0].pos_coord, b = quad[1].pos_coord, c = quad[2].pos_coord;
        const glm::ivec3 normal(glm::cross(glm::vec3(b-a), glm::vec3(c-a)));
        const auto cell = glm::min(a,c) - glm::max(normal, glm::ivec3{0});
        bool submerged = false;
        if (world.QueryBlock(cell + normal).block.block_id == *water) {
            const auto owner = world.QueryBlock(cell).block.block_id;
            if (owner == *water) continue; // The adjoining water cells form one volume.
            const auto rule = world.DescribeBlock(owner);
            submerged = rule && rule->m_is_solid;
        }
        for (auto vertex : quad) {
            vertex.tex_coord.y = 1.0f - vertex.tex_coord.y;
            if (submerged) vertex.normal = SubmergedFace;
            mesh.vertices.push_back(vertex);
        }
    }

    // An opaque water voxel hides its neighbours from the published mesh. Discover
    // the six real contacts even under overhangs and across an edited chunk edge.
    const auto origin = record.identity.chunk * static_cast<int>(k_chunk_length);
    for (int y = 0; y < k_chunk_height; ++y)
        for (int x = 0; x < k_chunk_length; ++x)
            for (int z = 0; z < k_chunk_width; ++z) {
                const glm::ivec3 position{origin.x + x, y, origin.y + z};
                const auto block = world.QueryBlock(position).block;
                if (block.block_id != *water || block.IsTransparent()) continue;
                for (std::size_t face = 0; face < directions.size(); ++face) {
                    const auto solid = position - directions[face];
                    const auto id = world.QueryBlock(solid).block.block_id;
                    if (id == *water) continue;
                    const auto material = world.DescribeBlock(id);
                    if (material && material->m_is_solid)
                        AppendContactFace(mesh, solid, face, *material);
                }
            }
    return mesh;
}

} // namespace SymoCraft::AppRendering
