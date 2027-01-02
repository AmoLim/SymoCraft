// SPDX-License-Identifier: MIT
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG.
// See LICENSE-MIT.

#include "navigation_regions.h"

#include <algorithm>
#include <new>
#include <numeric>
#include <utility>

namespace SymoCraft::Simulation::Navigation {
    namespace {
        // Larger views still have the standard bounded A* implementation.
        constexpr unsigned max_tiles=1024, max_voxels=1u<<20, max_nodes=65536;
        const std::array directions{Cell{1,0,0},Cell{-1,0,0},Cell{0,0,1},Cell{0,0,-1}};

        bool Supported(const Agent& agent) {
            return agent.round_trip && !agent.bounds.radius && !agent.bounds.excluded_support &&
                   agent.speed>0 && agent.speed<=20;
        }
    }

    RegionGraph::RegionGraph(std::shared_ptr<const Terrain> terrain,const Agent& agent)
        : terrain_(std::move(terrain)),agent_(agent),low_(terrain_->Low()),high_(terrain_->High()),
          stride_((high_.x-low_.x+width)/width),tiles_(stride_*((high_.z-low_.z+width)/width)) {}

    std::shared_ptr<const RegionGraph> RegionGraph::Build(std::shared_ptr<const Terrain> terrain,const Agent& agent) {
        if (!terrain || !Supported(agent)) return {};
        const Cell size=terrain->High()-terrain->Low()+Cell(1);
        if (static_cast<unsigned>(size.x)*size.y*size.z>max_voxels ||
            ((size.x+width-1)/width)*((size.z+width-1)/width)>max_tiles) return {};
        try {
            auto graph=std::shared_ptr<RegionGraph>(new RegionGraph(std::move(terrain),agent));
            unsigned count=0;
            for (unsigned i=0;i<graph->tiles_.size();++i) {
                graph->Rebuild(i);
                count+=static_cast<unsigned>(graph->tiles_[i].tile->nodes.size());
                if (count>max_nodes) return {};
            }
            if (graph->Connect()) return graph;
        } catch (const std::bad_alloc&) {
            // The graph is an optional acceleration structure.
        }
        return {};
    }

    std::shared_ptr<const RegionGraph> RegionGraph::Updated(std::shared_ptr<const Terrain> terrain,
                                                           std::span<const World::HarvestTarget> removed) const {
        if (!terrain || terrain->WorldId()!=terrain_->WorldId() ||
            terrain->Low()!=low_ || terrain->High()!=high_) return {};
        std::array<bool,max_tiles> dirty{};
        for (const auto& block : removed) {
            if (block.world!=terrain->WorldId()) return {};
            const auto p=block.position;
            if (terrain_->At(p)==terrain->At(p)) continue;
            // A jump can read several heights, but only the two endpoint columns.
            dirty[TileIndex(p)]=true;
            for (const auto dir : directions) {
                const auto neighbor=TileIndex(p+dir);
                if (neighbor!=invalid) dirty[neighbor]=true;
            }
        }
        try {
            auto graph=std::shared_ptr<RegionGraph>(new RegionGraph(std::move(terrain),agent_));
            unsigned count=0;
            for (unsigned i=0;i<tiles_.size();++i) {
                if (dirty[i]) graph->Rebuild(i);
                else graph->tiles_[i].tile=tiles_[i].tile;
                count+=static_cast<unsigned>(graph->tiles_[i].tile->nodes.size());
                if (count>max_nodes) return {};
            }
            if (graph->Connect()) return graph;
        } catch (const std::bad_alloc&) {
            // Never publish a partial graph or silently retain the old snapshot.
        }
        return {};
    }

    bool RegionGraph::Matches(const Terrain& terrain,const Agent& agent) const noexcept {
        return &terrain==terrain_.get() && Supported(agent) && agent.speed==agent_.speed;
    }

    unsigned RegionGraph::TileIndex(Cell p) const noexcept {
        if (p.x<low_.x || p.x>high_.x || p.z<low_.z || p.z>high_.z || p.y<low_.y || p.y>high_.y)
            return invalid;
        return ((p.z-low_.z)/width)*stride_+(p.x-low_.x)/width;
    }

    unsigned RegionGraph::Tile::Find(unsigned column,int y) const noexcept {
        for (unsigned i=columns[column];i<columns[column+1];++i)
            if (nodes[i].feet.y==y) return i;
        return invalid;
    }

    RegionGraph::NodeId RegionGraph::Find(Cell p) const noexcept {
        const auto tile=TileIndex(p);
        if (tile==invalid) return invalid;
        const auto& slot=tiles_[tile];
        const auto column=(p.z-low_.z)%width*width+(p.x-low_.x)%width;
        const auto local=slot.tile->Find(column,p.y);
        return local==invalid ? invalid : slot.first+local;
    }

    Cell RegionGraph::Position(NodeId id) const noexcept {
        if (id>=Size()) return Cell(0);
        const auto& slot=tiles_[owners_[id]];
        return slot.tile->nodes[id-slot.first].feet;
    }

    unsigned RegionGraph::Region(NodeId id) const noexcept {
        if (id>=Size()) return invalid;
        const auto& slot=tiles_[owners_[id]];
        return slot.region+slot.tile->nodes[id-slot.first].region;
    }

    unsigned RegionGraph::Component(NodeId id) const noexcept {
        return id<Size() ? components_[Region(id)] : invalid;
    }

    bool RegionGraph::TouchesUnknown(NodeId id) const noexcept {
        return id<Size() && unknown_[Component(id)]!=0;
    }

    void RegionGraph::Rebuild(unsigned index) {
        auto tile=std::make_shared<Tile>();
        auto& nodes=tile->nodes;
        nodes.reserve(width*width);
        const int x0=low_.x+static_cast<int>(index%stride_*width);
        const int z0=low_.z+static_cast<int>(index/stride_*width);
        for (unsigned column=0;column<width*width;++column) {
            tile->columns[column]=static_cast<Local>(nodes.size());
            const int x=x0+static_cast<int>(column%width);
            const int z=z0+static_cast<int>(column/width);
            if (x>high_.x || z>high_.z) continue;
            for (int y=low_.y+1;y<high_.y;++y) {
                const Cell feet{x,y,z};
                if (terrain_->At({x,y-1,z})==Material::Solid && Stand(*terrain_,feet)==Access::Open)
                    nodes.push_back(Node{feet});
            }
        }
        tile->columns.back()=static_cast<Local>(nodes.size());

        // Match the standard search's expansion order. The reverse edge has
        // identical legality for round trips, but ascent and descent costs differ.
        for (unsigned i=0;i<nodes.size();++i) {
            auto& node=nodes[i];
            for (auto dir : directions) {
                for (int dy : {0,1,-1}) {
                    dir.y=dy;
                    const auto next=node.feet+dir;
                    const auto access=Traverse(*terrain_,node.feet,next,agent_);
                    if (access==Access::Unknown) node.unknown=true;
                    if (access!=Access::Open) continue;
                    auto& edge=node.edges[node.count++];
                    edge.cost=dy==0 ? 10 : dy>0 ? 16 : 12;
                    edge.portal=TileIndex(next)!=index;
                    if (edge.portal) {
                        edge.index=static_cast<Local>(tile->portals.size());
                        tile->portals.push_back({static_cast<Local>(i),next});
                    } else {
                        const auto column=(next.z-z0)*width+(next.x-x0);
                        edge.index=static_cast<Local>(tile->Find(column,next.y));
                    }
                    break;
                }
            }
        }

        // Flood only inside this tile. A bridge and its underpass can occupy
        // the same XZ columns without belonging to the same local region.
        std::vector<Local> open;
        open.reserve(nodes.size());
        for (unsigned i=0;i<nodes.size();++i) {
            if (nodes[i].region!=invalid) continue;
            const auto region=static_cast<unsigned>(tile->unknown.size());
            tile->unknown.push_back(0);
            nodes[i].region=region;
            open.push_back(static_cast<Local>(i));
            while (!open.empty()) {
                const auto& node=nodes[open.back()];
                open.pop_back();
                if (node.unknown) tile->unknown.back()=1;
                for (unsigned j=0;j<node.count;++j) {
                    const auto edge=node.edges[j];
                    if (edge.portal || nodes[edge.index].region!=invalid) continue;
                    nodes[edge.index].region=region;
                    open.push_back(edge.index);
                }
            }
        }
        rebuilt_+=static_cast<unsigned>(tile->unknown.size());
        tiles_[index].tile=std::move(tile);
    }

    bool RegionGraph::Connect() {
        unsigned nodes=0,regions=0,portals=0;
        for (auto& slot : tiles_) {
            slot.first=nodes;
            slot.region=regions;
            slot.portal=portals;
            nodes+=static_cast<unsigned>(slot.tile->nodes.size());
            regions+=static_cast<unsigned>(slot.tile->unknown.size());
            portals+=static_cast<unsigned>(slot.tile->portals.size());
        }
        if (nodes>max_nodes) return false;
        owners_.reserve(nodes);
        for (unsigned i=0;i<tiles_.size();++i)
            owners_.insert(owners_.end(),tiles_[i].tile->nodes.size(),static_cast<Local>(i));

        // Resolve boundary links against the new dense numbering. Reconnect
        // local regions through portals without scanning interior nodes or edges.
        components_.resize(regions);
        std::iota(components_.begin(),components_.end(),0u);
        const auto root=[&](unsigned r) {
            while (components_[r]!=r) {
                components_[r]=components_[components_[r]];
                r=components_[r];
            }
            return r;
        };
        destinations_.reserve(portals);
        for (const auto& slot : tiles_) {
            for (const auto& portal : slot.tile->portals) {
                const auto to=Find(portal.to);
                if (to==invalid) return false;
                destinations_.push_back(to);
                const auto a=root(slot.region+slot.tile->nodes[portal.from].region);
                const auto b=root(Region(to));
                components_[std::max(a,b)]=std::min(a,b);
            }
        }
        // Every parent has a lower index, so dense component labels can replace
        // the parent array in a single forward pass, in stable region order.
        for (unsigned r=0;r<regions;++r) {
            auto& label=components_[r];
            if (label==r) {
                label=ComponentCount();
                unknown_.push_back(0);
            } else label=components_[label];
        }
        for (const auto& slot : tiles_) {
            for (unsigned i=0;i<slot.tile->unknown.size();++i)
                if (slot.tile->unknown[i]) unknown_[components_[slot.region+i]]=1;
        }
        return true;
    }
}
