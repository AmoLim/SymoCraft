// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG (LICENSE-MIT).
// Modified for standalone planning. Changes to traversal and input checks are Apache-2.0 (LICENSE).

#include <symocraft/simulation/navigation.h>
#include <symocraft/physics/physics.h>
#include <symocraft/world/constants.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace SymoCraft::Simulation::Navigation {
    namespace {
        Material Read(const World::VoxelWorld& world, Cell cell, Material air,
                      const std::function<bool(Cell,World::BlockId)>& unstable,
                      std::span<const World::BlockId> forbidden) {
            const auto value = world.QueryBlock(cell);
            if (value.status != World::BlockQueryStatus::Found) return Material::Forbidden;
            if (value.block == BlockConstants::AIR_BLOCK) return air;
            if (std::ranges::find(forbidden,value.block.block_id)!=forbidden.end()) return Material::Forbidden;
            const auto block = world.DescribeBlock(value.block.block_id);
            if (!block) throw std::logic_error("Undefined block in navigation terrain");
            if (unstable && unstable(cell,value.block.block_id)) return Material::Obstacle;
            return block->m_is_solid ? Material::Solid : Material::Clear;
        }
        bool Within(Cell p, Cell low, Cell high) {
            return glm::all(glm::greaterThanEqual(p,low)) && glm::all(glm::lessThanEqual(p,high));
        }
    }

    Terrain::Terrain(World::WorldId world, Cell low, Cell high, const Source& read)
        : world_(world), low_(low), high_(high) {
        const Cell limit{1000000,k_chunk_height-1,1000000};
        if (!world || !read || !Within(low,{-limit.x,0,-limit.z},limit) || !Within(high,low,limit))
            throw std::invalid_argument("Invalid terrain identity, range or source");
        const Cell size = high-low+Cell(1);
        const auto columns = static_cast<std::size_t>(size.x)*size.z;
        if (columns > 131072 || columns*size.y > 8*1024*1024)
            throw std::length_error("Navigation volume exceeds capacity");
        domain_=std::make_shared<FieldDomain>();
        pages_.reserve((columns*size.y+page_size-1)/page_size);
        std::size_t index=0;
        for (int z=low.z;z<=high.z;++z)
            for (int x=low.x;x<=high.x;++x)
                for (int y=low.y;y<=high.y;++y)
                {
                    if (!(index%page_size)) pages_.push_back(std::make_shared<Page>());
                    (*pages_.back())[index++%page_size]=read({x,y,z});
                }
    }

    std::shared_ptr<const Terrain> Terrain::Capture(const World::VoxelWorld& world, Cell low, Cell high,
                                                   const std::function<bool(Cell)>& known,
                                                   const std::function<bool(Cell,World::BlockId)>& unstable,
                                                   std::span<const World::BlockId> forbidden) {
        const auto air=std::ranges::find(forbidden,BlockConstants::AIR_BLOCK.block_id)==forbidden.end()
            ? Material::Clear : Material::Forbidden;
        auto view=std::make_shared<Terrain>(world.Identity(),low,high,[&](Cell p) {
            return known && !known(p) ? Material::Unknown : Read(world,p,air,unstable,forbidden);
        });
        view->air_=air;
        return view;
    }

    std::shared_ptr<const Terrain> Terrain::Without(std::span<const World::HarvestTarget> removed) const {
        auto next=std::make_shared<Terrain>(*this);
        const Cell size=high_-low_+Cell(1);
        for (const auto& block : removed) {
            if (block.world!=world_) throw std::invalid_argument("Mismatched removal world");
            const auto material=At(block.position);
            // A clear non-solid can become impassable when removal exposes banned air.
            if (material==Material::Unknown || material==Material::Forbidden || material==air_) continue;
            // Only temporary obstacles were accounted for in the relaxed graph.
            if (material!=Material::Obstacle && next->domain_==domain_)
                next->domain_=std::make_shared<FieldDomain>();
            const Cell i=block.position-low_;
            const auto index=(i.z*size.x+i.x)*size.y+i.y;
            auto& page=next->pages_[index/page_size];
            if (page==pages_[index/page_size]) page=std::make_shared<Page>(*page);
            (*page)[index%page_size]=air_;
        }
        return next;
    }

    std::shared_ptr<const Terrain> Terrain::Relaxed() const {
        auto next=std::make_shared<Terrain>(*this);
        next->relaxed_=true;
        // With forbidden air, temporary obstacles remain impassable even after removal.
        if (air_==Material::Forbidden) return next;
        for (auto& page : next->pages_) {
            if (std::find(page->begin(),page->end(),Material::Obstacle)==page->end()) continue;
            page=std::make_shared<Page>(*page);
            std::replace(page->begin(),page->end(),Material::Obstacle,air_);
        }
        return next;
    }

    Material Terrain::At(Cell cell) const noexcept {
        if (!Within(cell,low_,high_)) return Material::Forbidden;
        const Cell index = cell-low_, size = high_-low_+Cell(1);
        const auto offset=(index.z*size.x+index.x)*size.y+index.y;
        return (*pages_[offset/page_size])[offset%page_size];
    }

    namespace {
        // A definite obstacle dominates missing data on the same edge.
        struct Check {
            Access result = Access::Open;
            void Need(Material actual, Material expected) {
                if (actual == Material::Unknown) {
                    if (result == Access::Open) result = Access::Unknown;
                } else if (actual != expected) result = Access::Blocked;
            }
            template<class Reader>
            void Station(const Reader& read, Cell p, const Bounds& bounds) {
                if (!Within(p,{-1000000,1,-1000000},{1000000,k_chunk_height-2,1000000}) ||
                    (bounds.radius && !(*bounds.radius>0 && std::isfinite(*bounds.radius) &&
                                        glm::distance(Center(p),bounds.home)<=*bounds.radius)) ||
                    bounds.excluded_support == p-Cell(0,1,0)) {
                    result = Access::Blocked;
                    return;
                }
                Need(read(p-Cell(0,1,0)),Material::Solid);
                Need(read(p),Material::Clear);
                Need(read(p+Cell(0,1,0)),Material::Clear);
            }
        };

        // Integrate in StepBody order. Keep the feet on the launch side until
        // they clear the lip. Require full horizontal support before descent.
        struct JumpEnvelope {
            int highest{};
            float crossing_time{};
            JumpEnvelope() {
                const Physics::PhysicsSettings physics;
                float y=0, velocity=jump_speed;
                for (int i=0;i<120;++i) {
                    if (y>1.01f) crossing_time += physics.fixed_step;
                    y += velocity*physics.fixed_step;
                    velocity -= physics.gravity.y*physics.fixed_step;
                    highest = std::max(highest,static_cast<int>(std::floor(y+2*half_height)));
                    if (velocity<0 && y<1) break;
                }
            }
        };
        template<class Reader>
        Access Edge(const Reader& read, Cell a, Cell b, const Agent& agent) {
            // A descent is safe for a round trip only when the reverse
            // jump also fits. Its clearance contains the entire drop envelope.
            if (agent.round_trip && a.y>b.y) std::swap(a,b);
            Check check;
            check.Station(read,a,agent.bounds);
            check.Station(read,b,agent.bounds);
            if (check.result == Access::Blocked || std::abs(a.x-b.x)+std::abs(a.z-b.z)!=1 ||
                std::abs(a.y-b.y)>1 || !(agent.speed>0 && agent.speed<=20)) return Access::Blocked;
            // Use StepBody's float update on the moving axis. A step can make
            // progress at one center but stall after crossing a power of two.
            // Check both ends inward so the coarsest spacing on the edge is covered.
            const int axis=a.x!=b.x ? 0 : 2;
            const float from=Center(a)[axis], to=Center(b)[axis];
            const float velocity=to>from ? agent.speed : -agent.speed;
            const float step=velocity*Physics::PhysicsSettings{}.fixed_step;
            if (from+step==from || to-step==to) return Access::Blocked;
            if (a.y<b.y) {
                static const JumpEnvelope jump;
                if (agent.speed*jump.crossing_time < .5f+half_width+.02f) return Access::Blocked;
                for (int y=a.y+2;y<=a.y+jump.highest;++y) {
                    check.Need(read({a.x,y,a.z}),Material::Clear);
                    check.Need(read({b.x,y,b.z}),Material::Clear);
                }
            } else if (a.y>b.y) {
                // The body still overlaps the upper level as it clears the edge.
                check.Need(read(b+Cell(0,2,0)),Material::Clear);
            }
            return check.result;
        }
    }

    Access Stand(const Terrain& terrain, Cell feet, const Bounds& bounds) {
        Check check;
        check.Station([&](Cell p){return terrain.At(p);},feet,bounds);
        return check.result;
    }
    Access Traverse(const Terrain& terrain, Cell from, Cell to, const Agent& agent) {
        return Edge([&](Cell p){return terrain.At(p);},from,to,agent);
    }
}
