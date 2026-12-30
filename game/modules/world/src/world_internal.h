#pragma once
#include <symocraft/world/world.h>
#include "chunk_mesher.h"
#include <vector>
#include <map>
#include <tuple>

namespace SymoCraft::World {
    struct VoxelWorld::Impl {
        Impl(BlockDefinition definition, Generation::Settings settings, WorldId identity);
        BlockDefinition definition;
        const Generation::Settings settings;
        const WorldId identity;
        std::vector<std::unique_ptr<Detail::Chunk>> chunks;
        Detail::ChunkMesher mesher;
        std::array<int, 3> noise_seeds{};
        mutable bool visiting = false;
        bool rebuilding = false;
        bool track_harvest_targets = false;
        using Cell = std::tuple<int, int, int>;
        static Cell Key(BlockCoord p) noexcept { return {p.x,p.y,p.z}; }
        std::map<Cell, Revision> cell_revisions;
        struct Tree {
            std::size_t logs{};
            std::vector<BlockCoord> leaves;
            std::vector<BlockCoord> seeds;
        };
        std::map<Cell, std::shared_ptr<Tree>> members;
        Revision tree_generation{};
        void Register(BlockCoord root, std::span<const BlockCoord> cells);
        void Detach(BlockCoord position, BlockId id) noexcept;
        Detail::Chunk* Lookup(ChunkCoord coordinate) const noexcept;
        Block Read(BlockCoord position) const noexcept;
        void Populate(const Generation::Generator& generator, Generation::Timings* timings);
        void WriteGenerated(BlockCoord position, BlockId id);
        void EnsureMutable() const;
    };
}
