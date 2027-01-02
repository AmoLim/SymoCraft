// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG.
// See LICENSE-MIT. Modified work accounting in FieldBuilder and its caller to
// preserve the count on allocation failure (Apache-2.0, see LICENSE).

#include "navigation_fields.h"

#include <type_traits>

namespace SymoCraft::Simulation::Navigation {
    std::shared_ptr<const NavigationFields> NavigationFields::Build(std::shared_ptr<const RegionGraph> graph) {
        if (!graph || !graph->Size()) return {};
        FieldBuilder build(std::move(graph));
        while (!build.Done()) {
            unsigned spent=0;
            build.Advance(std::numeric_limits<unsigned>::max(),spent);
        }
        return build.table_;
    }

    NavigationFields::NavigationFields(std::shared_ptr<const RegionGraph> graph) : graph_(std::move(graph)) {
        compact_.reserve(graph_->Size());
    }

    FieldBuilder::FieldBuilder(const VillageMap& map) : FieldBuilder(map.regions_) {}

    FieldBuilder::FieldBuilder(std::shared_ptr<const RegionGraph> graph)
        : table_(new NavigationFields(std::move(graph))), components_(table_->graph_->ComponentCount()) {
        if (!table_->graph_->Size()) phase_=Phase::Done;
    }

    void FieldBuilder::Advance(unsigned budget,unsigned& spent) {
        auto& table=*table_;
        while (spent<budget && !Done()) {
            if (phase_==Phase::Widen) {
                // Copy a single station per work unit. No mixed-width table
                // can be published, even if a harvest interrupts this pass.
                const auto& row=table.compact_[table.wide_.size()];
                auto& out=table.wide_.emplace_back();
                std::transform(row.begin(),row.end(),out.begin(),[](std::uint16_t d) {
                    return d==std::numeric_limits<std::uint16_t>::max()
                        ? std::numeric_limits<std::int32_t>::max() : static_cast<std::int32_t>(d);
                });
                ++spent;
                if (table.wide_.size()==table.compact_.size()) {
                    decltype(table.compact_){}.swap(table.compact_);
                    phase_=Phase::Fill;
                }
            } else if (table.wide_.empty()) {
                AdvanceRows(table.compact_,budget,spent);
            } else {
                AdvanceRows(table.wide_,budget,spent);
            }
        }
    }

    template<class T>
    void FieldBuilder::AdvanceRows(std::vector<NavigationFields::Row<T>>& rows,unsigned budget,unsigned& spent) {
        constexpr auto unreachable=std::numeric_limits<T>::max();
        auto& table=*table_;
        const auto& graph=*table.graph_;
        while (spent<budget && !Done()) {
            ++spent;
            if (phase_==Phase::Init) {
                ++components_[graph.Component(cursor_)].size;
                rows.emplace_back().fill(unreachable);
                if (++cursor_==graph.Size()) {
                    cursor_=0;
                    phase_=Phase::Select;
                }
            } else if (phase_==Phase::Select) {
                // Favour large components. Spread landmarks by shortest-path
                // distance with stable coordinate tie breaks across slices.
                const auto& component=components_[graph.Component(cursor_)];
                const auto& values=rows[cursor_];
                const int nearest=*std::min_element(values.begin(),values.end());
                if (nearest) {
                    const auto p=graph.Position(cursor_);
                    const auto key=std::tuple{component.size/(1+component.landmarks),nearest,
                                              -p.x-p.z,-p.x,-p.y,-p.z};
                    if (best_==RegionGraph::invalid || key>best_key_) {
                        best_=cursor_;
                        best_key_=key;
                    }
                }
                if (++cursor_==graph.Size()) {
                    ++components_[graph.Component(best_)].landmarks;
                    rows[best_][table.count_]=0;
                    open_.emplace(0,best_);
                    best_=RegionGraph::invalid;
                    cursor_=0;
                    phase_=Phase::Fill;
                }
            } else {
                // Removing the height potential makes the reciprocal weights
                // 10 (flat) or 14 (slope). Charge even stale heap entries.
                const auto [distance,from]=open_.top();
                open_.pop();
                if (rows[from][table.count_]==distance) {
                    const int y=graph.Position(from).y;
                    graph.ForEachNeighbor(from,[&](auto to,int cost) {
                        const int next=distance+cost-2*(graph.Position(to).y-y);
                        auto& prior=rows[to][table.count_];
                        // Reject long back edges before deciding whether a new
                        // distance needs promotion. Keep all arithmetic in int.
                        if (prior!=unreachable && next>=prior) return;
                        if constexpr (std::is_same_v<T,std::uint16_t>) {
                            if (next>=unreachable) {
                                phase_=Phase::Widen;
                                return;
                            }
                        }
                        prior=static_cast<T>(next);
                        open_.emplace(next,to);
                    });
                }
                if (phase_==Phase::Widen) {
                    // Replay this pop after promotion. Earlier relaxations are
                    // already in the heap and cannot improve again on replay.
                    open_.emplace(distance,from);
                    table.wide_.reserve(rows.size());
                    break;
                }
                if (open_.empty()) {
                    ++table.count_;
                    phase_=table.count_==NavigationFields::capacity || table.count_==graph.Size()
                        ? Phase::Done : Phase::Select;
                }
            }
        }
    }

    std::shared_ptr<const VillageMap> FieldBuilder::Publish(const VillageMap& map) const {
        if (!Done() || !table_->count_ || table_->graph_!=map.regions_) return {};
        auto snapshot=std::shared_ptr<VillageMap>(new VillageMap(map));
        snapshot->current_=table_;
        return snapshot;
    }

    bool NavigationFields::Matches(const RegionGraph& graph) const noexcept {
        // A shortcut opened by a harvest could invalidate an old exact field.
        // Only a proven relaxation can survive an obstacle-only revision.
        return graph_->Profile().speed==graph.Profile().speed &&
               (&graph_->View()==&graph.View() ||
                (graph_->View().IsRelaxed() && graph_->View().SameFieldDomain(graph.View())));
    }

    bool NavigationFields::Covers(Index i) const noexcept {
        if (i==RegionGraph::invalid) return false;
        const auto covered=[]<class T>(const Row<T>& row) {
            return std::any_of(row.begin(),row.end(),[](T d){return d!=std::numeric_limits<T>::max();});
        };
        return wide_.empty() ? covered(compact_[i]) : covered(wide_[i]);
    }

    int NavigationFields::LowerBound(Cell from,Cell to) const noexcept {
        const auto a=Find(from), b=Find(to);
        if (a==RegionGraph::invalid || b==RegionGraph::invalid ||
            graph_->Component(a)!=graph_->Component(b) || !Covers(a)) return 0;
        return wide_.empty() ? MinLowerBound(from,to,compact_[a],compact_[b])
                             : MinLowerBound(from,to,wide_[a],wide_[b]);
    }

    int NavigationFields::Estimate(Cell from,Index here,std::span<const Cell> goals,
                                   std::span<const Index> targets) const noexcept {
        const auto minimum=[&](const auto& rows) {
            int best=std::numeric_limits<int>::max();
            for (std::size_t i=0;i<goals.size();++i)
                best=MinLowerBound(from,goals[i],rows[here],rows[targets[i]],best);
            return best;
        };
        return wide_.empty() ? minimum(compact_) : minimum(wide_);
    }
}
