// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG (LICENSE-MIT).
// Modified for standalone planning. New CurrentFieldBuild API, planning status and snapshot changes are Apache-2.0 (LICENSE).

#pragma once

#include <symocraft/world/world.h>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace SymoCraft::Simulation::Navigation {
    using Cell = World::BlockCoord;
    enum class Material : unsigned char { Clear, Solid, Unknown, Forbidden, Obstacle };
    enum class Access { Open, Unknown, Blocked };

    // Both bounds are inclusive. The source is borrowed only while copying the volume.
    class Terrain final {
    public:
        using Source = std::function<Material(Cell)>;
        Terrain(World::WorldId world, Cell low, Cell high, const Source& read);
        Terrain(const Terrain&)=default;
        Terrain& operator=(const Terrain&)=delete;
        // The known mask is applied first. Permanent exclusions remain blocked
        // even in the distance fields. Only unstable obstacles may be relaxed.
        static std::shared_ptr<const Terrain> Capture(const World::VoxelWorld& world, Cell low, Cell high,
                                                      const std::function<bool(Cell)>& known = {},
                                                      const std::function<bool(Cell, World::BlockId)>& unstable = {},
                                                      std::span<const World::BlockId> forbidden = {});
        World::WorldId WorldId() const noexcept { return world_; }
        Material At(Cell cell) const noexcept;
        Cell Low() const noexcept { return low_; }
        Cell High() const noexcept { return high_; }
        // Pass every removed cell from this snapshot. Only world and position
        // are used. Additions, replacements and mask changes require recapture.
        std::shared_ptr<const Terrain> Without(std::span<const World::HarvestTarget> removed) const;
    private:
        friend class VillageMap;
        friend class NavigationFields;
        // An immutable lineage includes only edits that open temporary obstacles.
        bool SameFieldDomain(const Terrain& other) const noexcept { return domain_==other.domain_; }
        bool IsRelaxed() const noexcept { return relaxed_; }
        std::shared_ptr<const Terrain> Relaxed() const;
        struct FieldDomain {};
        std::shared_ptr<const FieldDomain> domain_;
        // Removing a block and relaxing a temporary obstacle both expose air.
        Material air_=Material::Clear;
        bool relaxed_{};
        World::WorldId world_;
        Cell low_, high_;
        // Immutable pages are shared between simultaneous searches and
        // terrain revisions. Only pages touched by a harvest are copied.
        static constexpr std::size_t page_size=1024;
        using Page=std::array<Material,page_size>;
        std::vector<std::shared_ptr<Page>> pages_;
    };

    struct Bounds {
        glm::vec3 home{};
        std::optional<float> radius;
        std::optional<Cell> excluded_support;
    };

    // NPC colliders are centered and narrower than one voxel. A centered foot cell
    // therefore occupies one column, even with the final horizontal tolerance.
    inline constexpr float half_width = .275f, half_height = .9f;
    inline constexpr float jump_speed = 7.6f;
    inline glm::vec3 Center(Cell cell) { return glm::vec3(cell) + glm::vec3(.5f,half_height,.5f); }
    struct Agent {
        float speed = 2;
        Bounds bounds;
        // Require a legal reverse step as well. Only this profile can share a graph.
        bool round_trip{};
    };
    Access Stand(const Terrain& terrain, Cell feet, const Bounds& bounds = {});
    Access Traverse(const Terrain& terrain, Cell from, Cell to, const Agent& agent = {});

    // Ready means a complete plan is available. It does not imply movement or arrival.
    enum class Status { Idle, Pending, Ready, InvalidInput, NoPath, UnknownTerrain, LimitReached };
    struct Path {
        // Parent chains are produced from goal to start. The next destination is at the back.
        std::vector<Cell> reversed;
        int cost{};
        Cell goal{};
    };
    struct Limits {
        unsigned nodes=8192, steps=1024;
    };

    class RegionGraph;
    class NavigationFields;
    class FieldBuilder;

    // Shared, immutable routing data for one known terrain and traversal profile.
    // It owns no resident, resource, claim or destination information.
    class VillageMap final {
    public:
        // An optional relaxed field can fail independently of the exact map.
        // Null map means use the requested terrain directly. If Without fails,
        // apply the same complete removal batch to View() before searching.
        static std::shared_ptr<const VillageMap> Build(std::shared_ptr<const Terrain> terrain, const Agent& agent,
                                                       bool* relaxed_failed = nullptr);
        std::shared_ptr<const VillageMap> Without(std::span<const World::HarvestTarget> removed) const;
        std::shared_ptr<const Terrain> View() const noexcept { return terrain_; }
        unsigned RegionCount() const noexcept;
        unsigned ComponentCount() const noexcept;
        unsigned RebuiltRegions() const noexcept;
        unsigned FieldCount() const noexcept;
        std::size_t FieldBytes() const noexcept;
        std::size_t CurrentFieldBytes() const noexcept;
        bool Connected(Cell from, Cell to) const;
        // Conservative preflight for optional destinations. Unknown frontiers
        // and unrepresented endpoints must still be handled by the search.
        bool KnownDisconnected(Cell from, Cell to) const;
        int LowerBound(Cell from, Cell to) const;
    private:
        friend class Search;
        friend class FieldBuilder;
        VillageMap()=default;
        std::shared_ptr<const NavigationFields> FieldsFor(Cell start) const noexcept;
        std::shared_ptr<const Terrain> terrain_;
        std::shared_ptr<const RegionGraph> regions_;
        std::shared_ptr<const NavigationFields> fields_,current_;
    };

    // Caller-driven build for one exact graph. Destroying the object cancels work.
    // Done includes allocation failure (Failed) and a successful empty graph.
    class CurrentFieldBuild final {
    public:
        explicit CurrentFieldBuild(const VillageMap& map);
        ~CurrentFieldBuild();
        CurrentFieldBuild(const CurrentFieldBuild&)=delete;
        CurrentFieldBuild& operator=(const CurrentFieldBuild&)=delete;
        // Charges initialized or widened rows, landmark candidates and heap pops,
        // including stale entries, retries and work before allocation failure.
        unsigned Advance(unsigned budget);
        bool Done() const noexcept;
        bool Failed() const noexcept { return !builder_; }
        // Null for incomplete, empty, mismatched or failed builds. Never changes map.
        std::shared_ptr<const VillageMap> Publish(const VillageMap& map);
    private:
        std::unique_ptr<FieldBuilder> builder_;
    };

    // Reusable search slot. One work unit expands a node or reconstructs an edge.
    class Search final {
    public:
        Search();
        ~Search();
        // Begin pins the view and copies up to 64 goals. Reset after a storage exception.
        void Begin(std::shared_ptr<const Terrain> terrain, Cell start, std::span<const Cell> goals,
                   const Agent& agent={}, Limits limits={}, std::shared_ptr<const VillageMap> village={});
        bool UsedGraph() const noexcept;
        bool UsedFields() const noexcept;
        bool UsedCurrentFields() const noexcept;
        // Distinct standable goals proven unreachable by the matching graph.
        // Zero without a graph or when the start component touches unknown terrain.
        unsigned DisconnectedGoals() const noexcept;
        unsigned Advance(unsigned budget);
        Status State() const noexcept;
        unsigned Expanded() const noexcept;
        unsigned Nodes() const noexcept;
        // Only valid in Ready. Transfers ownership and returns the slot to Idle.
        Path TakePath();
        void Reset() noexcept;
    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
