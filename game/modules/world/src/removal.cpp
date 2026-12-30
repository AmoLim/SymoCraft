// SPDX-License-Identifier: Apache-2.0
#include "world_internal.h"
#include <algorithm>
#include <limits>
#include <random>
#include <stdexcept>

namespace SymoCraft::World {
    void VoxelWorld::Impl::Register(BlockCoord root, std::span<const BlockCoord> cells) {
        if (!track_harvest_targets || cells.empty() || !Read(root).block_id)
            throw std::invalid_argument("Invalid tree registration");
        if (tree_generation == std::numeric_limits<Revision>::max())
            throw std::overflow_error("Tree generation exhausted");
        auto tree = std::make_shared<Tree>();
        decltype(members) pending;
        for (const auto p : cells) {
            const auto id = Read(p).block_id;
            if (id == 7) tree->leaves.push_back(p);
            else if (id == 6) ++tree->logs;
            else throw std::invalid_argument("Expected oak log or leaf");
            if (members.contains(Key(p)) || !pending.emplace(Key(p),tree).second)
                throw std::invalid_argument("Duplicate tree member");
        }

        // Never consume the terrain generator's random stream. Choose a uniform
        // subset once, before any individual leaves can be removed or replaced.
        auto& leaves = tree->leaves;
        std::sort(leaves.begin(), leaves.end(), [](auto a, auto b) { return Key(a) < Key(b); });
        std::seed_seq seed{settings.seed, unsigned(root.x), unsigned(root.y), unsigned(root.z),
                           unsigned(tree_generation), unsigned(tree_generation >> 32)};
        std::mt19937 random(seed);
        if (!leaves.empty()) {
            const auto count = leaves.size();
            const bool two = count > 1 && (random() & 1u);
            const auto first = std::uniform_int_distribution<std::size_t>(0, count - 1)(random);
            tree->seeds.push_back(leaves[first]);
            if (two) {
                const auto second = std::uniform_int_distribution<std::size_t>(0, count - 2)(random);
                tree->seeds.push_back(leaves[second + (second >= first)]);
            }
        }
        members.merge(pending);
        ++tree_generation;
    }

    void VoxelWorld::RegisterTree(BlockCoord root, std::span<const BlockCoord> cells) {
        impl_->EnsureMutable();
        if (impl_->Read(root).block_id != 6 || std::find(cells.begin(), cells.end(), root) == cells.end())
            throw std::invalid_argument("Tree root must be a registered log");
        impl_->Register(root, cells);
    }

    void VoxelWorld::Impl::Detach(BlockCoord position, BlockId id) noexcept {
        const auto it = members.find(Key(position));
        if (it == members.end()) return;
        if (id == 6) --it->second->logs;
        members.erase(it);
    }

    RemovalPlan VoxelWorld::PlanRemoval(const HarvestTarget& target) const {
        if (!IsHarvestTargetValid(target) || target.block_id == 1) return {};
        RemovalPlan plan{{target}};
        const auto& members = impl_->members;
        const auto found = members.find(Impl::Key(target.position));
        if (found == members.end()) return plan;
        const auto& tree = *found->second;
        const auto selected = [&](BlockCoord p) {
            return std::find(tree.seeds.begin(), tree.seeds.end(), p) != tree.seeds.end();
        };
        if (target.block_id == 7) plan.front().seed = selected(target.position);
        if (target.block_id == 6 && tree.logs == 1) {
            for (const auto p : tree.leaves) {
                const auto it = members.find(Impl::Key(p));
                if (it != members.end() && it->second == found->second)
                    plan.push_back({CaptureTarget(p).value(), selected(p)});
            }
        }
        return plan;
    }

    EditResult VoxelWorld::TryRemove(const RemovalPlan& plan) {
        impl_->EnsureMutable();
        // Recompute the complete set, including leaves affected by other edits.
        if (plan.empty() || PlanRemoval(plan.front().target) != plan)
            return {EditStatus::Rejected, EditRejection::StaleTarget};

        struct Change { BlockCoord position; Block* block; Revision* version; };
        std::vector<Change> changes;
        changes.reserve(plan.size());
        std::map<Revision*, Revision> increments;
        for (const auto& cell : plan) {
            const auto p = cell.target.position;
            const auto divide = [](int v) { return v / 16 - (v % 16 < 0); };
            const ChunkCoord c{divide(p.x), divide(p.z)};
            auto* chunk = impl_->Lookup(c);
            const int x = p.x - c.x * 16, z = p.z - c.y * 16;
            ++increments[&chunk->content_revision];
            ++increments[&chunk->mesh_input_revision];
            if (x == 0 || x == 15)
                if (auto* n = impl_->Lookup(c + ChunkCoord{x ? 1 : -1,0})) ++increments[&n->mesh_input_revision];
            if (z == 0 || z == 15)
                if (auto* n = impl_->Lookup(c + ChunkCoord{0,z ? 1 : -1})) ++increments[&n->mesh_input_revision];
            // A newly materialized revision 1 is identical to an absent entry.
            auto& version = impl_->cell_revisions.try_emplace(Impl::Key(p), Revision{1}).first->second;
            if (version == std::numeric_limits<Revision>::max()) throw std::overflow_error("Cell revision exhausted");
            changes.push_back({p, &chunk->blocks[Detail::Chunk::Index(x,p.y,z)], &version});
        }
        for (auto [value, count] : increments)
            if (*value > std::numeric_limits<Revision>::max() - count)
                throw std::overflow_error("RevisionExhausted: gameplay removal");

        // No allocation or external calls after the first write.
        for (auto [p, block, version] : changes) {
            impl_->Detach(p, block->block_id);
            block->block_id = 1;
            block->SetTransparency(true);
            block->SetBlendability(false);
            block->SetLightSource(false);
            ++*version;
        }
        for (auto [value, count] : increments) *value += count;
        return {EditStatus::Changed};
    }
}
