// SPDX-License-Identifier: Apache-2.0
#include "item_drops.h"
#include "loot_roll.h"
#include "npc_runtime.h"
#include <symocraft/simulation/component.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>
#include <utility>

namespace SymoCraft::Simulation::Detail {
    namespace {
        constexpr float radius = 2.f;
        constexpr float half = .125f;
        constexpr float epsilon = .002f;

        bool SolidAt(Physics::TerrainCollisionQuery query, glm::vec3 p, float dy) {
            p.y += dy;
            return query.is_solid(query.context, glm::ivec3(glm::floor(p)));
        }
        // No lateral velocity. Piles stay centered in their original voxel column.
        bool Embedded(Physics::TerrainCollisionQuery query, glm::vec3 p) {
            return SolidAt(query,p,-half+epsilon) || SolidAt(query,p,half-epsilon);
        }
        struct Collector {
            ECS::EntityId entity;
            glm::vec3 center, feet;
            std::uint64_t key;
            float distance_squared{};
        };
        using Bucket = std::pair<int,int>;
        Bucket Neighborhood(glm::vec3 p) {
            return {int(std::floor(p.x / radius)), int(std::floor(p.z / radius))};
        }
        template<class T>
        void MakeRoom(std::vector<T>& values, std::size_t count) {
            if (count > values.max_size() - values.size()) throw std::length_error("Drop storage exhausted");
            if (values.capacity() - values.size() < count)
                values.reserve(std::max(values.size() + count, values.capacity() + values.capacity()/2));
        }
    }

    std::optional<ItemAmount> NpcDiagnosticsAdapter::Sample(const LootPool& pool, const World::RemovalCell& cell,
                                                            std::span<const std::uint64_t> draws) {
        auto result = Roll(pool, cell, [&](std::uint64_t low, std::uint64_t high) {
            if (draws.empty() || draws.front() < low || draws.front() > high)
                throw std::invalid_argument("Missing or out-of-range loot draw");
            const auto value = draws.front();
            draws = draws.subspan(1);
            return value;
        });
        if (!draws.empty()) throw std::invalid_argument("Unused loot draw");
        return result;
    }

    DropRuntime::DropRuntime(const World::VoxelWorld& world, const InventoryConfig& inventory,
                             const DropSettings& settings, const ContentDefinitions& content)
        : player_pickup_(settings.player_pickup), random_(world.GenerationSeed()) {
        if (!world.TracksTargets()) throw Rejected("Gameplay drops require tracked World targets");
        const auto fixed = [&](LootTable& pools, const std::string& rule, const ItemAmount& item) {
            if (!inventory.Find(item.id)) throw Rejected("Drop rule " + rule + " references unknown item " + item.id);
            if (!item.quantity) throw Rejected("Drop rule " + rule + " requires a positive quantity for " + item.id);
            auto& pool = pools.emplace_back();
            pool.entries.push_back({item.id, item.quantity, item.quantity, 1});
            pool.total_weight = 1;
        };
        for (const auto& [name,id] : world.BlockNames()) {
            if (name == "air_block" || name == "water_still") continue;
            auto& pools = products_[id];
            const auto it = content.products.find(id);
            if (it != content.products.end() && it->second.has_base) pools = it->second.base;
            else fixed(pools, name, {name, 1});
            if (it != content.products.end()) {
                const auto& added = it->second.appended;
                pools.insert(pools.end(), added.begin(), added.end());
            }
        }
        for (const auto& extra : settings.extras) {
            const auto key = std::to_string(extra.block);
            if (!products_.contains(extra.block)) throw Rejected("No material for extra product on block " + key);
            fixed(products_.at(extra.block), key, extra.item);
        }
    }

    void DropRuntime::BeginFrame() noexcept {
        previous_ = published_;
        pickups_.clear();
        metrics_ = {};
    }

    ActionFailure DropRuntime::Remove(World::VoxelWorld& world, const World::HarvestTarget& target,
                                      ECS::EntityId entity, ActionId action) {
        if (!world.IsHarvestTargetValid(target)) return ActionFailure::InvalidTarget;
        const auto fault = std::exchange(fault_, DropFault::None);
        World::RemovalPlan plan;
        std::vector<Pile> staged;
        auto random = random_;
        const auto draw = [&](std::uint64_t low, std::uint64_t high) {
            return std::uniform_int_distribution<std::uint64_t>(low, high)(random);
        };
        try {
            plan = world.PlanRemoval(target);
            if (plan.empty()) return ActionFailure::InvalidTarget;
            for (const auto& cell : plan) {
                Physics::BodyState body;
                body.position = glm::vec3(cell.target.position) + .5f;
                body.use_gravity = true;
                for (const auto& pool : products_.at(cell.target.block_id)) {
                    if (auto item = Roll(pool, cell, draw))
                        staged.push_back({0, std::move(*item), body});
                }
            }
            if (fault == DropFault::Overflow || staged.size() > std::numeric_limits<std::uint64_t>::max() - published_)
                return ActionFailure::DropOverflow;
            auto next = published_;
            for (auto& pile : staged) pile.id = ++next;
            MakeRoom(piles_, staged.size());
        } catch (const std::bad_alloc&) {
            return ActionFailure::DropPreparation;
        } catch (const std::length_error&) {
            return ActionFailure::DropOverflow;
        }
        try {
            if (fault == DropFault::WorldFailure) throw std::overflow_error("World removal fault");
            if (fault == DropFault::RejectRemoval || world.TryRemove(plan).status != World::EditStatus::Changed)
                return ActionFailure::WorldRejected;
        } catch (...) {
            std::throw_with_nested(HarvestCommitFailed(HarvestCommitStage::WorldRemove, entity, action, false, false));
        }
        if (fault == DropFault::AfterRemove)
            throw HarvestCommitFailed(HarvestCommitStage::PublishDrops, entity, action, true, false);
        // Capacity, IDs, strings and body state were prepared before the World write.
        static_assert(std::is_nothrow_move_constructible_v<Pile>);
        for (auto& pile : staged) piles_.push_back(std::move(pile));
        static_assert(std::is_nothrow_copy_assignable_v<decltype(random_)>);
        random_ = random;
        published_ += staged.size();
        return ActionFailure::None;
    }

    void DropRuntime::Step(const World::VoxelWorld& world) {
        if (piles_.empty()) return;
        const auto query = CollisionQuery(world);
        Physics::PhysicsSettings settings;
        settings.terminal_velocity.y = 12.f;
        for (auto& pile : piles_) {
            auto& body = pile.body;
            if (body.on_ground && SolidAt(query, body.position, -half-epsilon)) continue;
            if (Embedded(query, body.position)) continue;
            ++metrics_.steps;
            body = Physics::StepBody(body, {glm::vec3(2*half)}, query, settings).body;
        }
    }

    void DropRuntime::Collect(SimulationSession& session, ECS::Registry& registry, const World::VoxelWorld& world,
                              std::uint64_t session_id, std::uint64_t frame_id, bool advancing) {
        if (!advancing || piles_.empty()) return;
        const auto query = CollisionQuery(world);
        const auto eligible = [&](ECS::EntityId actor) {
            if (!registry.IsEntityValid(actor) || !registry.HasComponent<InventoryStock>(actor)) return false;
            if (actor == session.PlayerEntity()) return player_pickup_;
            return registry.IsComponentRegistered<NpcComponent>() && registry.HasComponent<NpcComponent>(actor) &&
                   registry.GetComponent<NpcComponent>(actor).config.kind == NpcKind::Human;
        };
        std::map<Bucket, std::vector<Collector>> buckets;
        registry.Each<const Transform, const Physics::HitBox, const Physics::RigidBody, const PhysicsStepOrder>(
            [&](ECS::EntityId actor, const Transform& transform, const Physics::HitBox& box,
                const Physics::RigidBody& body, const PhysicsStepOrder& order) {
                if (!body.is_sensor && eligible(actor)) {
                    const auto center = transform.position + box.offset;
                    auto feet = center;
                    feet.y -= box.size.y / 2;
                    buckets[Neighborhood(feet)].push_back({actor, center, feet, order.value});
                }
            });

        std::vector<Collector> nearby;
        for (auto& pile : piles_) {
            if (pile.id > previous_) break;
            const auto p = pile.body.position;
            if (!pile.body.on_ground) continue;
            if (Embedded(query,p) || !SolidAt(query,p,-half-epsilon)) {
                pile.body.on_ground = false;
                continue;
            }
            pile.checked = true;
            nearby.clear();
            const auto [x,z] = Neighborhood(p);
            for (int i = x-1; i <= x+1; ++i) for (int j = z-1; j <= z+1; ++j) {
                const auto bucket = buckets.find({i,j});
                if (bucket == buckets.end()) continue;
                for (auto actor : bucket->second) {
                    ++metrics_.candidates;
                    const auto delta = actor.feet - p;
                    actor.distance_squared = glm::dot(delta,delta);
                    if (actor.distance_squared <= radius*radius) nearby.push_back(actor);
                }
            }
            std::sort(nearby.begin(), nearby.end(), [](const Collector& a, const Collector& b) {
                return a.distance_squared != b.distance_squared ? a.distance_squared < b.distance_squared : a.key < b.key;
            });
            for (const auto& actor : nearby) {
                if (!eligible(actor.entity)) continue;
                const auto direction = p - actor.center;
                const float length = glm::length(direction);
                ++metrics_.rays;
                if (length > epsilon && Physics::RayCast(actor.center, direction/length, length, query).hit) continue;
                ++metrics_.capacities;
                auto version = session.VersionOf(actor.entity);
                const auto count = std::min(pile.item.quantity, session.ItemCapacity(actor.entity, pile.item.id));
                if (!count) continue;
                Pickup record{session_id, frame_id, pile.id, actor.entity, {pile.item.id,count}};
                MakeRoom(pickups_, 1);
                if (reject_store_ == actor.entity) {
                    reject_store_.reset();
                    ++version.revision;
                }
                if (session.TransferAtBoundary(version, Transfer::Store, {&record.item,1}) != InventoryError::None)
                    continue;
                static_assert(std::is_nothrow_move_constructible_v<Pickup>);
                pile.item.quantity -= count;
                pickups_.push_back(std::move(record));
                if (!pile.item.quantity) break;
            }
        }
        std::erase_if(piles_, [](const auto& pile) { return !pile.item.quantity; });
    }

    std::vector<ItemDrop> DropRuntime::Snapshot() const {
        std::vector<ItemDrop> result;
        result.reserve(piles_.size());
        for (const auto& pile : piles_)
            result.push_back({pile.id, pile.item, pile.body.position, pile.body.on_ground, pile.checked});
        return result;
    }
}
