#pragma once

#include <symocraft/world/world.h>

namespace SymoCraft::AppRendering {

using SceneMeshAdapter = MeshData (*)(const World::VoxelWorld&, const World::WorldMeshRecord&);
MeshData CopyMeshWithSubmergedFaces(const World::VoxelWorld& world, const World::WorldMeshRecord& record);

} // namespace SymoCraft::AppRendering
