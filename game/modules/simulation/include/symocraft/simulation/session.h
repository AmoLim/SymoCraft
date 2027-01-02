#pragma once

#include <symocraft/foundation/math.h>
#include <symocraft/simulation/player.h>
#include <symocraft/simulation/npc.h>
#include <symocraft/simulation/inventory.h>
#include <symocraft/simulation/content.h>
#include <symocraft/world/world.h>
#include <cstdint>
#include <memory>
#include <exception>
#include <optional>
#include <span>
#include <stdexcept>

namespace SymoCraft::Simulation {
    namespace Detail { struct SessionDiagnosticsAdapter; struct NpcDiagnosticsAdapter; class DropRuntime; }
    enum class SessionState { Ready, Paused, Failed };
    enum class AdvanceStage { Input, Character, Physics, Recovery, Interaction, Result };
    struct PointerInput { double mouse_dx{}, mouse_dy{}, scroll_y{}; };
    struct PlayerPose {
        glm::vec3 position{0.0f};
        float yaw = -90.0f, pitch = 0.0f;
        glm::vec3 forward{0.0f, 0.0f, -1.0f}, up{0.0f, 1.0f, 0.0f};
    };
    struct LensState {
        float fov = 45.0f, near_plane = 0.1f, far_plane = 2000.0f;
        glm::vec3 eye_offset{0.0f, 0.65f, 0.0f};
    };
    struct PlayerView {
        glm::vec3 position, forward, up;
        float fov, near_plane, far_plane;
    };
    struct SelectionHit { glm::ivec3 cell; glm::vec3 normal; float distance; };
    struct AdvanceInput {
        PlayerIntent player;
        bool allow_interaction = true, place = false, remove = false;
        bool remove_released = false; // Includes release followed by re-press in one frame.
    };
    struct AdvanceStatistics {
        float rule_seconds{};
        unsigned physical_steps{};
        std::uint64_t body_commits{};
        bool recovered = false;
    };
    struct ExtraProduct {
        World::BlockId block;
        ItemAmount item;
    };
    struct DropSettings {
        bool player_pickup = true;
        std::vector<ExtraProduct> extras;
    };
    struct ItemDrop {
        std::uint64_t id{};
        ItemAmount item;
        glm::vec3 position{};
        bool grounded{}, checked{};
    };
    struct Pickup {
        std::uint64_t session{}, frame{}, drop{};
        ECS::EntityId actor;
        ItemAmount item;
    };
    struct AdvanceResult {
        PlayerPose pose;
        LensState lens;
        std::optional<SelectionHit> selection;
        std::optional<World::EditRequest> edit;
        AdvanceStatistics statistics;
        // Commit only the original, session-owned requests identified by this batch.
        bool requires_commit{};
        std::uint64_t frame_owner{}, frame_id{};
        std::optional<double> break_progress;
    };
    class Rejected : public std::runtime_error { public: using std::runtime_error::runtime_error; };
    enum class PlacementStage { PrepareInventory, EditWorld };
    // Either failure precedes publication. The original exception is nested.
    class PlacementFailed : public std::exception {
    public:
        explicit PlacementFailed(PlacementStage stage) noexcept : stage_(stage) {}
        PlacementStage Stage() const noexcept { return stage_; }
        const char* what() const noexcept override {
            return stage_ == PlacementStage::EditWorld ? "Placement failed during world edit" :
                                                         "Placement failed during inventory preparation";
        }
    private:
        PlacementStage stage_;
    };
    class AdvanceFailed : public std::runtime_error {
    public:
        AdvanceFailed(AdvanceStage stage, unsigned steps, std::uint64_t commits);
        AdvanceStage Stage() const noexcept { return stage_; }
        unsigned CompletedSteps() const noexcept { return steps_; }
        std::uint64_t BodyCommits() const noexcept { return commits_; }
    private:
        AdvanceStage stage_;
        unsigned steps_;
        std::uint64_t commits_;
    };

    // Serial, non-reentrant borrower of caller-owned, dedicated storage. Register the
    // required component types first; discard that assembly scope on factory failure.
    class SimulationSession final {
    public:
        static std::unique_ptr<SimulationSession> Create(ECS::Registry& registry,
            const World::VoxelWorld& world, PlayerPose initial = {}, InventoryConfig inventory = {},
            std::optional<DropSettings> drops = {}, std::span<const ContentDocument> content = {});
        ~SimulationSession();
        SimulationSession(const SimulationSession&) = delete;
        SimulationSession& operator=(const SimulationSession&) = delete;
        AdvanceResult Advance(double seconds, const AdvanceInput& input,
                              std::span<const PointerInput> pointer = {});
        void Pause();
        void Resume();
        SessionState State() const noexcept;
        PlayerView View() const;
        ECS::EntityId PlayerEntity() const noexcept;
        const ContentDefinitions& Content() const noexcept;
        const InventoryConfig& InventoryRules() const noexcept;
        InventoryVersion VersionOf(ECS::EntityId actor) const;
        InventorySnapshot InspectInventory(ECS::EntityId actor) const;
        std::uint64_t ItemCount(ECS::EntityId actor, std::string_view id) const;
        std::uint64_t ItemCapacity(ECS::EntityId actor, std::string_view id) const;
        InventoryError PreviewInventory(InventoryVersion version, const InventoryEdit& edit,
                                        InventoryPreview* preview = nullptr) const;
        InventoryError EditInventory(InventoryVersion version, const InventoryEdit& edit);
        InventoryError TransferInventory(InventoryVersion version, Transfer direction, std::span<const ItemAmount> batch);
        ECS::EntityId AddNpc(const NpcConfig& config, std::span<const ItemAmount> initial = {});
        void RemoveNpc(ECS::EntityId entity);
        ActionId StartHarvest(ECS::EntityId entity, World::BlockCoord target);
        void CancelAction(ECS::EntityId entity, ActionId action);
        NpcSnapshot InspectNpc(ECS::EntityId entity) const;
        std::vector<NpcDisplay> NpcDisplays() const;
        std::vector<ItemDrop> Drops() const;
        std::vector<Pickup> LastPickups() const;
        ActionFailure LastPlayerFailure() const noexcept;
        // Exactly once when requires_commit is set. Player first, then ordered NPCs,
        // then pickup of previously published drops only.
        void CommitFrame(World::VoxelWorld& world, const AdvanceResult& result);
    private:
        friend class Detail::DropRuntime;
        InventoryError TransferAtBoundary(InventoryVersion version, Transfer direction, std::span<const ItemAmount> batch);
        struct Impl;
        explicit SimulationSession(std::unique_ptr<Impl> implementation);
        std::unique_ptr<Impl> impl_;
        friend struct Detail::SessionDiagnosticsAdapter;
        friend struct Detail::NpcDiagnosticsAdapter;
    };
    // Pure view derivation: a bad ratio rejects only this request, never the session.
    PlayerView DeriveView(const PlayerPose& pose, const LensState& lens, double aspect_ratio);
}
