// SPDX-License-Identifier: MIT
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG.
// See LICENSE-MIT.

#pragma once

#include <symocraft/simulation/navigation.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace SymoCraft::Simulation::Navigation {
    // A snapshot of the reversible traversal graph. Node, region and component
    // indices are dense in this snapshot only. Searches keep their own snapshot.
    class RegionGraph final {
    public:
        using NodeId=unsigned;
        static constexpr NodeId invalid=~0u;
        static std::shared_ptr<const RegionGraph> Build(std::shared_ptr<const Terrain> terrain,const Agent& agent);
        // The caller supplies the same batch used to make View().Without(removed).
        std::shared_ptr<const RegionGraph> Updated(std::shared_ptr<const Terrain> terrain,
                                                  std::span<const World::HarvestTarget> removed) const;
        bool Matches(const Terrain& terrain,const Agent& agent) const noexcept;
        const Terrain& View() const noexcept { return *terrain_; }
        const Agent& Profile() const noexcept { return agent_; }

        unsigned Size() const noexcept { return static_cast<unsigned>(owners_.size()); }
        unsigned RegionCount() const noexcept { return static_cast<unsigned>(components_.size()); }
        unsigned ComponentCount() const noexcept { return static_cast<unsigned>(unknown_.size()); }
        unsigned RebuiltRegions() const noexcept { return rebuilt_; }
        NodeId Find(Cell feet) const noexcept;
        Cell Position(NodeId id) const noexcept;
        unsigned Region(NodeId id) const noexcept;
        unsigned Component(NodeId id) const noexcept;
        // Even a distant unknown edge affects the result of an exhaustive search.
        bool TouchesUnknown(NodeId id) const noexcept;

        template<class Visitor>
        void ForEachNeighbor(NodeId id,Visitor&& visit) const {
            if (id>=Size()) return;
            const auto& slot=tiles_[owners_[id]];
            const auto& node=slot.tile->nodes[id-slot.first];
            for (unsigned i=0;i<node.count;++i) {
                const auto edge=node.edges[i];
                const auto to=edge.portal ? destinations_[slot.portal+edge.index] : slot.first+edge.index;
                visit(to,static_cast<int>(edge.cost));
            }
        }
    private:
        static constexpr unsigned width=8;
        using Local=std::uint16_t;
        // A standable column needs solid support and two clear cells. Therefore at
        // most one of the three candidate heights per cardinal direction can work.
        struct Edge { Local index; std::uint8_t cost; bool portal; };
        struct Node {
            Cell feet;
            std::array<Edge,4> edges{};
            unsigned region=invalid;
            unsigned count{};
            bool unknown{};
        };
        struct Portal { Local from; Cell to; };
        struct Tile {
            std::array<Local,width*width+1> columns{};
            std::vector<Node> nodes;
            std::vector<Portal> portals;
            std::vector<std::uint8_t> unknown;
            unsigned Find(unsigned column,int y) const noexcept;
        };
        struct Slot {
            std::shared_ptr<const Tile> tile;
            unsigned first{},region{},portal{};
        };

        RegionGraph(std::shared_ptr<const Terrain> terrain,const Agent& agent);
        unsigned TileIndex(Cell feet) const noexcept;
        void Rebuild(unsigned index);
        bool Connect();

        std::shared_ptr<const Terrain> terrain_;
        Agent agent_;
        Cell low_,high_;
        unsigned stride_,rebuilt_{};
        std::vector<Slot> tiles_;
        std::vector<Local> owners_;
        std::vector<NodeId> destinations_;
        std::vector<unsigned> components_;
        std::vector<std::uint8_t> unknown_;
    };
}
