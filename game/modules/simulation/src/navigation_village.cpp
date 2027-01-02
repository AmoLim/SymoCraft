// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG (LICENSE-MIT).
// Modified for standalone planning. New CurrentFieldBuild and map allocation guards are Apache-2.0 (LICENSE).

#include <symocraft/simulation/navigation.h>
#include <symocraft/profiling/profiling.h>
#include "navigation_regions.h"
#include "navigation_fields.h"

#include <new>
#include <utility>

namespace SymoCraft::Simulation::Navigation {
    std::shared_ptr<const VillageMap> VillageMap::Build(std::shared_ptr<const Terrain> terrain, const Agent& agent,
                                                        bool* relaxed_failed) try {
        SYMOCRAFT_PROFILE_ZONE("npc.map_build");
        if (relaxed_failed) *relaxed_failed=false;
        auto graph=RegionGraph::Build(terrain,agent);
        if (!graph) return {};
        auto map=std::shared_ptr<VillageMap>(new VillageMap);
        map->terrain_=std::move(terrain);
        map->regions_=std::move(graph);
        // The field graph covers every route available after cutting temporary
        // obstacles. Only the exact graph above supplies traversable neighbours.
        try {
            auto relaxed=RegionGraph::Build(map->terrain_->Relaxed(),agent);
            if (relaxed) {
                // No stations is a valid empty graph, not a failed allocation.
                map->fields_=NavigationFields::Build(std::move(relaxed));
                return map;
            }
        } catch (const std::bad_alloc&) {
            // Keep connectivity and exact edges even if only the landmarks do not fit.
        }
        if (relaxed_failed) *relaxed_failed=true;
        return map;
    } catch (const std::bad_alloc&) {
        return {};
    }

    std::shared_ptr<const VillageMap> VillageMap::Without(std::span<const World::HarvestTarget> removed) const try {
        SYMOCRAFT_PROFILE_ZONE("npc.map_update");
        auto next=std::shared_ptr<VillageMap>(new VillageMap);
        next->terrain_=terrain_->Without(removed);
        next->regions_=regions_->Updated(next->terrain_,removed);
        if (!next->regions_) return {};
        // A new shortcut invalidates the current table even for distant
        // queries. Only the relaxed lower bound can outlive this edit.
        if (next->terrain_->SameFieldDomain(*terrain_)) next->fields_=fields_;
        return next;
    } catch (const std::bad_alloc&) {
        return {};
    }

    CurrentFieldBuild::CurrentFieldBuild(const VillageMap& map) {
        try {
            builder_=std::make_unique<FieldBuilder>(map);
        } catch (const std::bad_alloc&) {
            // A null builder is terminal. The input snapshot is still usable.
        }
    }
    CurrentFieldBuild::~CurrentFieldBuild()=default;
    bool CurrentFieldBuild::Done() const noexcept { return !builder_ || builder_->Done(); }
    unsigned CurrentFieldBuild::Advance(unsigned budget) {
        unsigned spent=0;
        try {
            if (builder_) builder_->Advance(budget,spent);
        } catch (const std::bad_alloc&) {
            builder_.reset();
        }
        return spent;
    }
    std::shared_ptr<const VillageMap> CurrentFieldBuild::Publish(const VillageMap& map) {
        if (!builder_) return {};
        try {
            return builder_->Publish(map);
        } catch (const std::bad_alloc&) {
            builder_.reset();
            return {};
        }
    }

    unsigned VillageMap::RegionCount() const noexcept { return regions_->RegionCount(); }
    unsigned VillageMap::ComponentCount() const noexcept { return regions_->ComponentCount(); }
    unsigned VillageMap::RebuiltRegions() const noexcept { return regions_->RebuiltRegions(); }
    unsigned VillageMap::FieldCount() const noexcept {
        return current_ ? current_->Count() : (fields_ ? fields_->Count() : 0);
    }
    std::size_t VillageMap::FieldBytes() const noexcept {
        return (fields_ ? fields_->Bytes() : 0)+CurrentFieldBytes();
    }
    std::size_t VillageMap::CurrentFieldBytes() const noexcept {
        return current_ ? current_->Bytes() : 0;
    }
    std::shared_ptr<const NavigationFields> VillageMap::FieldsFor(Cell start) const noexcept {
        if (current_ && current_->Matches(*regions_) && current_->Covers(start)) return current_;
        if (fields_ && fields_->Matches(*regions_) && fields_->Covers(start)) return fields_;
        return {};
    }

    bool VillageMap::Connected(Cell from, Cell to) const {
        const auto a=regions_->Find(from), b=regions_->Find(to);
        return a!=RegionGraph::invalid && b!=RegionGraph::invalid &&
               regions_->Component(a)==regions_->Component(b);
    }
    bool VillageMap::KnownDisconnected(Cell from, Cell to) const {
        const auto a=regions_->Find(from), b=regions_->Find(to);
        return a!=RegionGraph::invalid && b!=RegionGraph::invalid &&
               regions_->Component(a)!=regions_->Component(b) && !regions_->TouchesUnknown(a);
    }
    int VillageMap::LowerBound(Cell from, Cell to) const {
        const auto fields=FieldsFor(from);
        return fields ? fields->LowerBound(from,to) : 0;
    }
}
