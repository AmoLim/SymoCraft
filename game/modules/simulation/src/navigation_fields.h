// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG.
// See LICENSE-MIT. Modified work accounting in FieldBuilder and its caller to
// preserve the count on allocation failure (Apache-2.0, see LICENSE).

#pragma once

#include "navigation_regions.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <tuple>
#include <utility>
#include <memory>
#include <vector>

namespace SymoCraft::Simulation::Navigation {
    // Distances to terrain landmarks only. No resource, resident or task data.
    class NavigationFields final {
    public:
        static constexpr unsigned capacity=16;
        using Index=RegionGraph::NodeId;

        static std::shared_ptr<const NavigationFields> Build(std::shared_ptr<const RegionGraph> graph);
        bool Matches(const RegionGraph& graph) const noexcept;
        bool IsRelaxed() const noexcept { return graph_->View().IsRelaxed(); }
        unsigned Count() const noexcept { return count_; }
        std::size_t Bytes() const noexcept {
            return compact_.size()*sizeof(Row<std::uint16_t>)+wide_.size()*sizeof(Row<std::int32_t>);
        }
        bool Covers(Cell p) const noexcept { return Covers(Find(p)); }
        int LowerBound(Cell from,Cell to) const noexcept;
        // Only for goals and successors in the covered start component. Cache
        // indices in this field's own graph, which may be the relaxed snapshot.
        Index Find(Cell p) const noexcept { return graph_->Find(p); }
        int Estimate(Cell from,Index here,std::span<const Cell> goals,std::span<const Index> targets) const noexcept;

    private:
        friend class FieldBuilder;
        explicit NavigationFields(std::shared_ptr<const RegionGraph> graph);
        bool Covers(Index i) const noexcept;
        template<class T> using Row=std::array<T,capacity>;
        template<class T>
        static int MinLowerBound(Cell from,Cell to,const Row<T>& a,const Row<T>& b,
                                 int best=std::numeric_limits<int>::max()) noexcept {
            const int dy=to.y-from.y;
            int bound=10*(std::abs(to.x-from.x)+std::abs(to.z-from.z))+4*std::abs(dy);
            // The cheapest goal wins. This one cannot improve the running
            // minimum even without consulting its landmarks.
            if (bound+2*dy>=best) return best;
            // Triangle inequality in the symmetric metric, then restore the
            // directed potential. Each bound is consistent, as is their maximum.
            // Both stations belong to the same field component. A landmark
            // outside it has the same sentinel at both ends and contributes zero.
            for (unsigned i=0;i<capacity;++i)
                bound=std::max(bound,std::abs(int(a[i])-int(b[i])));
            return std::min(best,bound+2*dy);
        }

        std::shared_ptr<const RegionGraph> graph_;
        // A published table has exactly one backing array. Each format
        // reserves its largest value for unreachable or unused landmarks.
        std::vector<Row<std::uint16_t>> compact_;
        std::vector<Row<std::int32_t>> wide_;
        unsigned count_{};
    };

    // The owner advances one private table. Only a completed table for the
    // identical graph snapshot can be attached to a new immutable village map.
    class FieldBuilder final {
    public:
        explicit FieldBuilder(const VillageMap& map);
        FieldBuilder(const FieldBuilder&)=delete;
        FieldBuilder& operator=(const FieldBuilder&)=delete;
        void Advance(unsigned budget,unsigned& spent);
        bool Done() const noexcept { return phase_==Phase::Done; }
        std::shared_ptr<const VillageMap> Publish(const VillageMap& map) const;
    private:
        friend class NavigationFields;
        explicit FieldBuilder(std::shared_ptr<const RegionGraph> graph);
        using Id=RegionGraph::NodeId;
        using Item=std::pair<int,Id>;
        struct Component { unsigned size{}, landmarks{}; };
        enum class Phase { Init, Select, Fill, Widen, Done };
        template<class T>
        void AdvanceRows(std::vector<NavigationFields::Row<T>>& rows,unsigned budget,unsigned& spent);
        std::shared_ptr<NavigationFields> table_;
        std::vector<Component> components_;
        std::priority_queue<Item,std::vector<Item>,std::greater<>> open_;
        Phase phase_=Phase::Init;
        Id cursor_{},best_=RegionGraph::invalid;
        std::tuple<unsigned,int,int,int,int,int> best_key_{};
    };
}
