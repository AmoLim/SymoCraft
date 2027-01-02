// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG (LICENSE-MIT).
// Modified for standalone planning. Changes to planning status, disconnection counts, budgets and request validation are Apache-2.0 (LICENSE).

#include <symocraft/simulation/navigation.h>
#include "navigation_fields.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace SymoCraft::Simulation::Navigation {
    namespace {
        constexpr unsigned capacity=8192;
        constexpr unsigned none=std::numeric_limits<unsigned>::max();
        struct Node {
            Cell pos;
            int g,h;
            unsigned parent,heap_index;
            RegionGraph::NodeId station;
            auto Key() const { return std::tuple{g+h,h,pos.x,pos.y,pos.z}; }
        };
        struct Entry {
            unsigned generation{},index{};
        };
        unsigned Hash(Cell p) {
            return unsigned(p.x)*73856093u ^ unsigned(p.y)*19349663u ^ unsigned(p.z)*83492791u;
        }
    }

    struct Search::Impl {
        std::shared_ptr<const Terrain> terrain;
        std::shared_ptr<const RegionGraph> regions;
        std::shared_ptr<const NavigationFields> fields;
        std::array<NavigationFields::Index,64> goal_labels{};
        unsigned disconnected{};
        std::vector<Cell> goals;
        Agent agent;
        Limits limits;
        Status status=Status::Idle;
        unsigned expanded{},generation{},cursor=none;
        bool unknown{};
        Path path;
        std::array<Entry,capacity*2> table{};
        std::vector<Node> nodes;
        std::vector<unsigned> heap;

        Impl() {
            nodes.reserve(capacity);
            heap.reserve(capacity);
            goals.reserve(64);
        }

        void Reset() noexcept {
            terrain.reset();
            regions.reset();
            fields.reset();
            disconnected=0;
            heap.clear();
            nodes.clear();
            goals.clear();
            path.reversed.clear();
            expanded=0;
            cursor=none;
            unknown=false;
            status=Status::Idle;
            if (++generation==0) {
                table.fill({});
                ++generation;
            }
        }

        // All coordinates are bounded by Terrain. At most 8192 edges cost <=16
        // each and the horizontal lower bound is <=40,000,000.
        int Estimate(Cell p,RegionGraph::NodeId station) const {
            if (fields) {
                const auto here=fields->IsRelaxed() ? fields->Find(p) : station;
                return fields->Estimate(p,here,goals,goal_labels);
            }
            int h=std::numeric_limits<int>::max();
            for (const auto goal : goals)
                h=std::min(h,10*(std::abs(goal.x-p.x)+std::abs(goal.z-p.z)));
            return h;
        }
        bool Earlier(unsigned a,unsigned b) const {
            return nodes[heap[a]].Key()<nodes[heap[b]].Key();
        }
        void Swap(unsigned a,unsigned b) {
            std::swap(heap[a],heap[b]);
            nodes[heap[a]].heap_index=a;
            nodes[heap[b]].heap_index=b;
        }
        void Offer(Cell p,int g,unsigned parent,RegionGraph::NodeId station=RegionGraph::invalid) {
            unsigned slot=Hash(p)%static_cast<unsigned>(table.size());
            while (table[slot].generation==generation && nodes[table[slot].index].pos!=p)
                slot=(slot+1)%static_cast<unsigned>(table.size());
            auto& entry=table[slot];
            if (entry.generation==generation) {
                auto& n=nodes[entry.index];
                if (n.heap_index==none || g>=n.g) return;
                n.g=g;
                n.parent=parent;
            } else {
                if (nodes.size()>=limits.nodes) {
                    status=Status::LimitReached;
                    return;
                }
                entry={generation,static_cast<unsigned>(nodes.size())};
                nodes.push_back({p,g,Estimate(p,station),parent,static_cast<unsigned>(heap.size()),station});
                heap.push_back(entry.index);
            }
            for (unsigned i=nodes[entry.index].heap_index;i && Earlier(i,(i-1)/2);i=(i-1)/2)
                Swap(i,(i-1)/2);
        }
        unsigned Pop() {
            const auto first=heap.front();
            Swap(0,static_cast<unsigned>(heap.size()-1));
            heap.pop_back();
            nodes[first].heap_index=none;
            for (unsigned i=0;2*i+1<heap.size();) {
                unsigned child=2*i+1;
                if (child+1<heap.size() && Earlier(child+1,child)) ++child;
                if (!Earlier(child,i)) break;
                Swap(i,child);
                i=child;
            }
            return first;
        }
        void Step() {
            if (cursor!=none) {
                path.reversed.push_back(nodes[cursor].pos);
                cursor=nodes[cursor].parent;
                if (nodes[cursor].parent==none) status=Status::Ready;
                else if (path.reversed.size()==limits.steps) status=Status::LimitReached;
                return;
            }
            const auto index=Pop();
            const auto current=nodes[index];
            ++expanded;
            if (current.h==0 && std::find(goals.begin(),goals.end(),current.pos)!=goals.end()) {
                path.goal=current.pos;
                path.cost=current.g;
                cursor=index;
                if (current.parent==none) status=Status::Ready;
                else if (!limits.steps) status=Status::LimitReached;
                return;
            }
            if (regions) {
                regions->ForEachNeighbor(current.station,[&](auto next,int cost) {
                    if (status==Status::Pending)
                        Offer(regions->Position(next),current.g+cost,index,next);
                });
                if (status!=Status::Pending) return;
            } else for (auto dir : {Cell{1,0,0},Cell{-1,0,0},Cell{0,0,1},Cell{0,0,-1}}) {
                for (int dy : {0,1,-1}) {
                    dir.y=dy;
                    const Cell next=current.pos+dir;
                    const auto access=Traverse(*terrain,current.pos,next,agent);
                    if (access==Access::Unknown) unknown=true;
                    if (access!=Access::Open) continue;
                    Offer(next,current.g+(dy==0 ? 10 : dy>0 ? 16 : 12),index);
                    if (status!=Status::Pending) return;
                }
            }
            if (heap.empty()) status=unknown ? Status::UnknownTerrain : Status::NoPath;
        }
    };

    Search::Search() : impl_(std::make_unique<Impl>()) {}
    Search::~Search()=default;
    void Search::Reset() noexcept { impl_->Reset(); }
    Status Search::State() const noexcept { return impl_->status; }
    unsigned Search::Expanded() const noexcept { return impl_->expanded; }
    unsigned Search::Nodes() const noexcept { return static_cast<unsigned>(impl_->nodes.size()); }
    bool Search::UsedGraph() const noexcept { return bool(impl_->regions); }
    bool Search::UsedFields() const noexcept { return bool(impl_->fields); }
    bool Search::UsedCurrentFields() const noexcept { return impl_->fields && !impl_->fields->IsRelaxed(); }
    unsigned Search::DisconnectedGoals() const noexcept { return impl_->disconnected; }
    void Search::Begin(std::shared_ptr<const Terrain> terrain, Cell start, std::span<const Cell> goals,
                       const Agent& agent, Limits limits, std::shared_ptr<const VillageMap> village) {
        Reset();
        auto& s=*impl_;
        s.status=Status::InvalidInput;
        if (!terrain || goals.empty() || !(agent.speed>0 && agent.speed<=20) ||
            (agent.bounds.radius && !(*agent.bounds.radius>0 && std::isfinite(*agent.bounds.radius) &&
                                      std::isfinite(agent.bounds.home.x) && std::isfinite(agent.bounds.home.y) &&
                                      std::isfinite(agent.bounds.home.z)))) return;
        if (limits.nodes>capacity || limits.steps>1024 || goals.size()>64) {
            s.status=Status::LimitReached;
            return;
        }
        s.limits=limits;
        s.terrain=std::move(terrain);
        s.agent=agent;
        const auto initial=Stand(*s.terrain,start,agent.bounds);
        if (initial!=Access::Open) {
            s.status=initial==Access::Unknown ? Status::UnknownTerrain : Status::NoPath;
            return;
        }
        for (const auto goal : goals) {
            const auto access=Stand(*s.terrain,goal,agent.bounds);
            if (access==Access::Unknown) s.unknown=true;
            if (access==Access::Open) s.goals.push_back(goal);
        }
        if (s.goals.empty()) {
            s.status=s.unknown ? Status::UnknownTerrain : Status::NoPath;
            return;
        }
        std::sort(s.goals.begin(),s.goals.end(),[](Cell a,Cell b) {
            return std::tie(a.x,a.y,a.z)<std::tie(b.x,b.y,b.z);
        });
        s.goals.erase(std::unique(s.goals.begin(),s.goals.end()),s.goals.end());
        auto station=RegionGraph::invalid;
        if (village && village->regions_ && village->regions_->Matches(*s.terrain,agent)) {
            s.regions=village->regions_;
            station=s.regions->Find(start);
            const auto component=s.regions->Component(station);
            const bool frontier=s.regions->TouchesUnknown(station);
            s.unknown|=frontier;
            // Filter other components for this snapshot even when an unknown
            // exit prevents proving disconnection. Unknown goals are independent.
            const auto filtered=std::erase_if(s.goals,[&](Cell goal) {
                return s.regions->Component(s.regions->Find(goal))!=component;
            });
            if (!frontier) s.disconnected=static_cast<unsigned>(filtered);
            if (s.goals.empty()) {
                s.status=s.unknown ? Status::UnknownTerrain : Status::NoPath;
                return;
            }
            // The retained goals and every successor share the start's
            // component in the chosen field. Pin it for the entire request.
            s.fields=village->FieldsFor(start);
            if (s.fields) {
                for (std::size_t i=0;i<s.goals.size();++i)
                    s.goal_labels[i]=s.fields->Find(s.goals[i]);
            }
        }
        s.path.reversed.reserve(limits.steps);
        s.status=Status::Pending;
        s.Offer(start,0,none,station);
    }
    unsigned Search::Advance(unsigned budget) {
        unsigned used=0;
        while (used<budget && State()==Status::Pending) {
            impl_->Step();
            ++used;
        }
        return used;
    }
    Path Search::TakePath() {
        if (State()!=Status::Ready) throw std::logic_error("No complete path");
        impl_->status=Status::Idle;
        return std::move(impl_->path);
    }
}
