#include <symocraft/simulation/session.h>
#include <symocraft/profiling/profiling.h>
#include <symocraft/simulation/component.h>
#include <symocraft/simulation/character_system.h>
#include <symocraft/simulation/transform_system.h>
#include <symocraft/simulation/playercontroller.h>
#include <symocraft/simulation/physics_system.h>
#include <symocraft/simulation/player_math.h>
#include "physics_adapter.h"
#include "npc_runtime.h"
#include "item_drops.h"
#include "inventory_internal.h"
#include "diagnostics/session_diagnostics.h"
#include "diagnostics/npc_diagnostics.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <type_traits>

namespace SymoCraft::Simulation {
    namespace {
        std::uint64_t NextSessionIdentity() {
            static std::atomic<std::uint64_t> next{1};
            auto value = next.load(std::memory_order_relaxed);
            do {
                if (value == (std::numeric_limits<std::uint64_t>::max)()) throw Rejected("Session identity exhausted");
            } while (!next.compare_exchange_weak(value, value + 1, std::memory_order_relaxed));
            return value;
        }
        void CheckPointer(double value) {
            if (!std::isfinite(value) || std::abs(value) > (std::numeric_limits<float>::max)())
                throw Rejected("Advance: pointer value is not finite/float-representable");
        }
        void CheckPointer(const PointerInput& value) {
            CheckPointer(value.mouse_dx); CheckPointer(value.mouse_dy); CheckPointer(value.scroll_y);
        }
        void ResolveBlockPlacers(InventoryConfig& inventory, const World::VoxelWorld& world) {
            std::map<World::BlockId, std::string_view> owners;
            for (auto& item : inventory.items) {
                if (!item.block_placer) continue;
                auto& placer = *item.block_placer;
                const auto path = "Item " + item.id + ".components.block_placer.block (" + placer.block + "): ";
                if (item.slot != EquipmentSlot::None)
                    throw Rejected(path + "equipment cannot place blocks");
                const auto id = world.FindBlockId(placer.block);
                if (!id || placer.block.starts_with('#')) throw Rejected(path + "unknown or invalid block");
                if (placer.block == "air_block" || placer.block == "water_still" || !world.DescribeBlock(*id)->m_is_solid)
                    throw Rejected(path + "expected solid construction material");
                const auto [it, inserted] = owners.emplace(*id, item.id);
                if (!inserted) throw Rejected(path + "also placed by " + std::string(it->second));
                placer.resolved = id;
            }
        }
        // Only already-borrowed components and the prepared snapshot may cross this boundary.
        ActionFailure PublishPlacement(World::EditResult result, InventoryStock& stock, PlayerInventory& layout,
                                       InventorySnapshot&& draft) noexcept {
            static_assert(std::is_nothrow_move_assignable_v<PlayerInventory>);
            static_assert(std::is_nothrow_move_assignable_v<InventoryStock>);
            if (result.status != World::EditStatus::Changed) return ActionFailure::WorldRejected;
            layout = std::move(*draft.player);
            stock = std::move(draft.stock);
            return ActionFailure::None;
        }
        PlayerPose ReadPose(const ECS::Registry& registry, ECS::EntityId player) {
            const auto& transform = registry.GetComponent<Transform>(player);
            if (!PlayerMath::IsFinite(transform.position) || !PlayerMath::IsFinite(transform.front) ||
                !PlayerMath::IsFinite(transform.up) || !std::isfinite(transform.yaw) || !std::isfinite(transform.pitch))
                throw std::runtime_error("Session player pose is not finite");
            return {transform.position, transform.yaw, transform.pitch, transform.front, transform.up};
        }
    }

    struct SimulationSession::Impl {
        ECS::Registry& registry;
        const World::VoxelWorld& world;
        ECS::EntityId player;
        InventoryConfig inventory;
        ContentDefinitions content;
        const InventoryStock& Stock(ECS::EntityId actor) const {
            if (state == SessionState::Failed || !registry.IsEntityValid(actor) ||
                (actor != player && (!npcs || !registry.HasComponent<Detail::NpcComponent>(actor))) ||
                !registry.HasComponent<InventoryStock>(actor))
                throw Rejected("Inventory: failed session or invalid actor");
            return registry.GetComponent<InventoryStock>(actor);
        }
        void Editable() const {
            if (state != SessionState::Ready || pending_frame)
                throw Rejected("Inventory: session is not at an editable boundary");
        }
        void Publish(InventorySnapshot&& draft) {
            auto& stock = registry.GetComponent<InventoryStock>(draft.actor);
            if (draft.player) registry.GetComponent<PlayerInventory>(draft.actor) = std::move(*draft.player);
            stock = std::move(draft.stock);
        }
        PlayerMath::FixedStepBudget budget;
        LensState lens;
        float edit_cooldown = 0;
        SessionState state = SessionState::Ready;
        bool resume_pending = false;
        std::unique_ptr<Detail::NpcRuntime> npcs;
        std::uint64_t identity = NextSessionIdentity();
        std::uint64_t frame_id{};
        Detail::DropRuntime drops;
        std::optional<World::HarvestTarget> pending_target;
        std::optional<Detail::BreakProgress> mining;

        ActionFailure player_failure{};
        bool advancing{};
        bool pending_frame = false;
        std::optional<World::EditRequest> pending_edit;
        struct Placement {
            InventoryVersion version;
            int slot;
            ItemAmount debit;
        };
        std::optional<Placement> pending_placement;

        bool UpdateBreaking(const AdvanceInput& input, std::optional<World::BlockCoord> hit,
                            const AdvanceStatistics& time) {
            if (input.remove_released || time.recovered) mining.reset();
            if (!input.allow_interaction || input.place || !input.remove || !hit ||
                edit_cooldown > 0 || !drops.Enabled()) {
                mining.reset();
                return false;
            }
            if (mining && mining->target.position == *hit && world.IsHarvestTargetValid(mining->target))
                return mining->Advance(time.rule_seconds);

            // The first sample establishes identity. Never charge time spent on a previous target.
            const auto target = world.CaptureTarget(*hit);
            mining = target ? Detail::BreakProgress::Begin(content, *target, 1.0) : std::nullopt;
            return false;
        }

        const ItemDefinition* SelectedMaterial() const {
            const auto& layout = registry.GetComponent<PlayerInventory>(player);
            if (layout.selected < 0 || layout.selected >= layout.unlocked) return nullptr;
            const auto& id = layout.bindings.at(layout.selected);
            const auto* item = inventory.Find(id);
            return item && item->PlacementBlock() && Stock(player).Count(id) ? item : nullptr;
        }

        ActionFailure Place(World::VoxelWorld& terrain, PlacementStage& stage) {
            const auto& request = *pending_edit;
            const auto& source = pending_placement.value();
            auto& stock = registry.GetComponent<InventoryStock>(player);
            auto& layout = registry.GetComponent<PlayerInventory>(player);
            const auto* item = SelectedMaterial();
            if (!item || item->id != source.debit.id || item->PlacementBlock() != request.id ||
                source.version != InventoryVersion{player, stock.revision} || layout.selected != source.slot)
                return ActionFailure::InvalidTarget;

            // Recheck reach, support, destination and overlap without charging a second cooldown.
            float unused = 0;
            const auto current = PlayerController::DoRayCast(registry, terrain, player,
                {true, true, false, request.id}, unused);
            if (!current.edit || current.edit->position != request.position) return ActionFailure::InvalidTarget;

            InventorySnapshot draft{player, stock, layout};
            if (Detail::TransferItems(inventory, draft, Transfer::Take, {&source.debit, 1}) != InventoryError::None)
                return ActionFailure::InvalidTarget;

            stage = PlacementStage::EditWorld;
            const auto result = terrain.TryEdit(request);
            return PublishPlacement(result, stock, layout, std::move(draft));
        }

        Impl(ECS::Registry& storage, const World::VoxelWorld& terrain)
            : registry(storage), world(terrain) {}
        void RequirePlayer() const {
            if (!registry.IsEntityValid(player) || !registry.HasComponent<Transform>(player) ||
                !registry.HasComponent<Physics::RigidBody>(player) || !registry.HasComponent<Physics::HitBox>(player) ||
                !registry.HasComponent<Character::CharacterComponent>(player) ||
                !registry.HasComponent<Character::PlayerComponent>(player))
                throw std::runtime_error("Session player storage is missing");
        }
        LensState CurrentLens() const {
            auto result = lens;
            result.eye_offset = registry.GetComponent<Character::PlayerComponent>(player).camera_offset;
            return result;
        }
    };

    AdvanceFailed::AdvanceFailed(AdvanceStage stage, unsigned steps, std::uint64_t commits)
        : std::runtime_error("Advance failed; session cannot continue"), stage_(stage), steps_(steps), commits_(commits) {}
    SimulationSession::SimulationSession(std::unique_ptr<Impl> implementation) : impl_(std::move(implementation)) {}
    SimulationSession::~SimulationSession() = default;
    std::unique_ptr<SimulationSession> SimulationSession::Create(ECS::Registry& registry,
        const World::VoxelWorld& world, PlayerPose initial, InventoryConfig inventory,
        std::optional<DropSettings> drops, std::span<const ContentDocument> documents) {
        if (!PlayerMath::IsFinite(initial.position) || !std::isfinite(initial.yaw) ||
            !std::isfinite(initial.pitch) || std::abs(initial.pitch) > 89.0f)
            throw Rejected("CreateSession: initial pose is invalid");
        if (!registry.IsComponentRegistered<Transform>() || !registry.IsComponentRegistered<Physics::RigidBody>() ||
            !registry.IsComponentRegistered<Physics::HitBox>() ||
            !registry.IsComponentRegistered<PhysicsStepOrder>() ||
            !registry.IsComponentRegistered<Character::CharacterComponent>() ||
            !registry.IsComponentRegistered<Character::PlayerComponent>())
            throw Rejected("CreateSession: caller must register all player components");
        auto implementation = std::make_unique<Impl>(registry, world);
        if (!drops && inventory.items.empty() && documents.empty()) {
            // World-only profiling sessions have no item catalogue for resolving block references.
            Detail::ValidateInventory(inventory);
        } else {
            implementation->content = ContentDefinitions::Build(world, inventory, documents);
        }
        ResolveBlockPlacers(inventory, world);
        if (drops) implementation->drops = Detail::DropRuntime(world, inventory, *drops, implementation->content);
        auto initial_items = Detail::InitialInventory(inventory, true, inventory.initial_player);
        registry.RegisterComponent<InventoryStock>("InventoryStock");
        registry.RegisterComponent<PlayerInventory>("PlayerInventory");
        const auto player = CreatePlayer(registry, initial.position, initial.yaw, initial.pitch);
        registry.Emplace<InventoryStock>(player, std::move(initial_items.stock));
        registry.Emplace<PlayerInventory>(player, std::move(*initial_items.player));
        implementation->player = player;
        implementation->inventory = std::move(inventory);
        TransformSystem::Update(registry);
        static_cast<void>(ReadPose(registry, player));
        return std::unique_ptr<SimulationSession>(new SimulationSession(std::move(implementation)));
    }
    SessionState SimulationSession::State() const noexcept { return impl_->state; }
    ECS::EntityId SimulationSession::PlayerEntity() const noexcept { return impl_->player; }
    const ContentDefinitions& SimulationSession::Content() const noexcept { return impl_->content; }
    const InventoryConfig& SimulationSession::InventoryRules() const noexcept { return impl_->inventory; }
    InventoryVersion SimulationSession::VersionOf(ECS::EntityId actor) const {
        return {actor, impl_->Stock(actor).revision};
    }
    InventorySnapshot SimulationSession::InspectInventory(ECS::EntityId actor) const {
        InventorySnapshot snapshot{actor, impl_->Stock(actor), {}};
        if (actor == impl_->player) snapshot.player = impl_->registry.GetComponent<PlayerInventory>(actor);
        return snapshot;
    }
    std::uint64_t SimulationSession::ItemCount(ECS::EntityId actor, std::string_view id) const {
        if (!impl_->inventory.Find(id)) throw Rejected("ItemCount: unknown item");
        return impl_->Stock(actor).Count(id);
    }
    std::uint64_t SimulationSession::ItemCapacity(ECS::EntityId actor, std::string_view id) const {
        const auto* item = impl_->inventory.Find(id);
        if (!item) throw Rejected("ItemCapacity: unknown item");
        const auto& stock = impl_->Stock(actor);
        const auto* layout = actor == impl_->player ? &impl_->registry.GetComponent<PlayerInventory>(actor) : nullptr;
        return Detail::Capacity(impl_->inventory, stock, layout, *item);
    }
    InventoryError SimulationSession::PreviewInventory(InventoryVersion version, const InventoryEdit& edit,
                                                        InventoryPreview* preview) const {
        if (preview) *preview = {};
        impl_->Editable();
        if (version != VersionOf(version.actor)) return InventoryError::Stale;
        auto draft = InspectInventory(version.actor);
        return Detail::ApplyEdit(impl_->inventory, draft, edit, preview);
    }
    InventoryError SimulationSession::EditInventory(InventoryVersion version, const InventoryEdit& edit) {
        impl_->Editable();
        if (version != VersionOf(version.actor)) return InventoryError::Stale;
        auto draft = InspectInventory(version.actor);
        const auto error = Detail::ApplyEdit(impl_->inventory, draft, edit);
        if (error == InventoryError::None) impl_->Publish(std::move(draft));
        return error;
    }
    InventoryError SimulationSession::TransferInventory(InventoryVersion version, Transfer direction,
                                                       std::span<const ItemAmount> batch) {
        impl_->Editable();
        return TransferAtBoundary(version, direction, batch);
    }
    InventoryError SimulationSession::TransferAtBoundary(InventoryVersion version, Transfer direction,
                                                        std::span<const ItemAmount> batch) {
        if (version != VersionOf(version.actor)) return InventoryError::Stale;
        auto draft = InspectInventory(version.actor);
        auto error = Detail::TransferItems(impl_->inventory, draft, direction, batch);
        if (error == InventoryError::None) impl_->Publish(std::move(draft));
        return error;
    }
    ECS::EntityId SimulationSession::AddNpc(const NpcConfig& config, std::span<const ItemAmount> initial) {
        if (impl_->state != SessionState::Ready || impl_->pending_frame) throw Rejected("AddNpc: session is not at an editable boundary");
        if (!impl_->npcs) impl_->npcs = std::make_unique<Detail::NpcRuntime>(impl_->registry, impl_->world);
        auto inventory = Detail::InitialInventory(impl_->inventory, false, initial);
        return impl_->npcs->Add(config, std::move(inventory.stock));
    }
    void SimulationSession::RemoveNpc(ECS::EntityId entity) {
        if (impl_->state == SessionState::Failed || !impl_->npcs) throw Rejected("RemoveNpc: no active NPC runtime");
        impl_->npcs->Remove(entity);
    }
    ActionId SimulationSession::StartHarvest(ECS::EntityId entity, World::BlockCoord target) {
        if (impl_->state != SessionState::Ready || impl_->pending_frame || !impl_->npcs)
            throw Rejected("StartHarvest: session is not at an editable boundary");
        if (!impl_->drops.Enabled()) throw Rejected("StartHarvest requires gameplay drop rules");
        return impl_->npcs->Start(entity, target, impl_->content);
    }
    void SimulationSession::CancelAction(ECS::EntityId entity, ActionId action) {
        if (impl_->state == SessionState::Failed || !impl_->npcs) throw Rejected("CancelAction: no active NPC runtime");
        impl_->npcs->Cancel(entity, action);
    }
    NpcSnapshot SimulationSession::InspectNpc(ECS::EntityId entity) const {
        if (impl_->state == SessionState::Failed || !impl_->npcs) throw Rejected("InspectNpc: no readable NPC runtime");
        return impl_->npcs->Inspect(entity);
    }
    std::vector<NpcDisplay> SimulationSession::NpcDisplays() const {
        if (impl_->state == SessionState::Failed) throw Rejected("NpcDisplays: session has failed");
        auto values = impl_->npcs ? impl_->npcs->Displays() : std::vector<NpcDisplay>{};
        for (auto& value : values) {
            value.session_id = impl_->identity;
            value.advance_id = impl_->frame_id;
        }
        return values;
    }
    void SimulationSession::CommitFrame(World::VoxelWorld& world, const AdvanceResult& result) {
        if (impl_->state != SessionState::Ready || !impl_->pending_frame || &world != &impl_->world ||
            result.frame_owner != impl_->identity || result.frame_id != impl_->frame_id)
            throw Rejected("CommitFrame: stale, foreign or consumed frame batch");
        auto& state = *impl_;
        try {
            state.player_failure = ActionFailure::None;
            if (state.pending_edit) {
                if (state.pending_edit->operation == World::EditOperation::Set) {
                    auto stage = PlacementStage::PrepareInventory;
                    try {
                        state.player_failure = state.Place(world, stage);
                    } catch (...) {
                        std::throw_with_nested(PlacementFailed(stage));
                    }
                } else {
                    state.player_failure = state.pending_target
                        ? state.drops.Remove(world, *state.pending_target, state.player, 0)
                        : ActionFailure::InvalidTarget;
                }
            }
            if (state.npcs) state.npcs->Commit(world, state.drops);
            state.drops.Collect(*this, state.registry, world, state.identity, state.frame_id, state.advancing);
            state.pending_edit.reset();
            state.pending_placement.reset();
            state.pending_target.reset();
            state.pending_frame = false;
        } catch (...) {
            state.state = SessionState::Failed;
            throw;
        }
    }
    std::vector<ItemDrop> SimulationSession::Drops() const { return impl_->drops.Snapshot(); }
    std::vector<Pickup> SimulationSession::LastPickups() const { return impl_->drops.Pickups(); }
    ActionFailure SimulationSession::LastPlayerFailure() const noexcept { return impl_->player_failure; }
    void Detail::NpcDiagnosticsAdapter::Inject(SimulationSession& session, DropFault fault) {
        session.impl_->drops.fault_ = fault;
    }
    void Detail::NpcDiagnosticsAdapter::RejectStoreOnce(SimulationSession& session, ECS::EntityId entity) {
        session.impl_->drops.reject_store_ = entity;
    }
    Detail::DropMetrics Detail::NpcDiagnosticsAdapter::Metrics(const SimulationSession& session) {
        const auto& drops = session.impl_->drops;
        auto metrics = drops.metrics_;
        metrics.storage_bytes = drops.piles_.capacity() * sizeof(DropRuntime::Pile) + drops.pickups_.capacity() * sizeof(Pickup);
        return metrics;
    }
    void SimulationSession::Pause() {
        if (impl_->state == SessionState::Failed) throw Rejected("Pause: session has failed");
        if (impl_->state == SessionState::Paused) return;
        try {
            impl_->RequirePlayer();
            auto& character = impl_->registry.GetComponent<Character::CharacterComponent>(impl_->player);
            auto& body = impl_->registry.GetComponent<Physics::RigidBody>(impl_->player);
            character.movement_axis = glm::vec3(0.0f);
            character.apply_jump_force = false;
            body.velocity.x = body.velocity.z = 0.0f;
            impl_->budget.Reset();
            if (impl_->npcs) impl_->npcs->Pause();
            impl_->pending_frame = false;
            impl_->pending_edit.reset();
            impl_->pending_placement.reset();
            impl_->pending_target.reset();
            impl_->mining.reset();
            impl_->state = SessionState::Paused;
        } catch (...) { impl_->state = SessionState::Failed; throw; }
    }
    void SimulationSession::Resume() {
        if (impl_->state != SessionState::Paused) throw Rejected("Resume: session must be paused");
        impl_->budget.Reset();
        impl_->resume_pending = true;
        impl_->state = SessionState::Ready;
    }

    AdvanceResult SimulationSession::Advance(double seconds, const AdvanceInput& input,
                                              std::span<const PointerInput> pointer) {
        SYMOCRAFT_PROFILE_ZONE("simulation.advance");
        if (impl_->state != SessionState::Ready) throw Rejected("Advance: session is not Ready");
        if (impl_->pending_frame) throw Rejected("Advance: previous frame requires commit or pause");
        if (impl_->frame_id == (std::numeric_limits<std::uint64_t>::max)()) throw Rejected("Frame identity exhausted");
        if (!std::isfinite(seconds) || seconds < 0) throw Rejected("Advance: seconds must be finite/nonnegative");
        const PointerInput aggregate{input.player.mouse_dx, input.player.mouse_dy, input.player.scroll_y};
        CheckPointer(aggregate);
        for (const auto& event : pointer) CheckPointer(event);
        if (!pointer.empty() && (aggregate.mouse_dx != 0 || aggregate.mouse_dy != 0 || aggregate.scroll_y != 0))
            throw Rejected("Advance: ordered pointer events and aggregate cannot both be applied");
        const float delta = impl_->resume_pending ? 0.0f : static_cast<float>(std::min(seconds, 0.1));
        auto stage = AdvanceStage::Input;
        AdvanceStatistics statistics{delta};
        try {
            impl_->RequirePlayer();
            impl_->drops.BeginFrame();
            impl_->edit_cooldown -= delta;
            for (const auto& event : pointer)
                ApplyPointerInput(impl_->registry, impl_->player, impl_->lens, event.mouse_dx, event.mouse_dy, event.scroll_y);
            if (pointer.empty()) ApplyPointerInput(impl_->registry, impl_->player, impl_->lens,
                aggregate.mouse_dx, aggregate.mouse_dy, aggregate.scroll_y);
            ApplyControlInput(impl_->registry, impl_->player, input.player);
            stage = AdvanceStage::Character;
            if (impl_->npcs) impl_->npcs->BeforeAdvance(delta);
            TransformSystem::Update(impl_->registry);
            Character::Player::Update(impl_->registry);
            stage = AdvanceStage::Physics;
            const auto steps = impl_->budget.Consume(delta);
            for (unsigned step = 0; step < steps; ++step) {
                if (impl_->npcs) impl_->npcs->BeforePhysics();
                Detail::StepBodies(impl_->registry, impl_->world, statistics.body_commits);
                if (impl_->npcs) impl_->npcs->AfterPhysics();
                impl_->drops.Step(impl_->world);
                ++statistics.physical_steps;
            }
            stage = AdvanceStage::Recovery;
            auto& transform = impl_->registry.GetComponent<Transform>(impl_->player);
            if (transform.position.y < -8.0f) {
                transform.position = impl_->world.FindSpawn();
                auto& body = impl_->registry.GetComponent<Physics::RigidBody>(impl_->player);
                body.zero_forces(); body.on_ground = false;
                auto& character = impl_->registry.GetComponent<Character::CharacterComponent>(impl_->player);
                character.is_jumping = false; character.apply_jump_force = false;
                impl_->budget.Reset();
                statistics.recovered = true;
            }
            stage = AdvanceStage::Interaction;
            const auto lens = impl_->CurrentLens();
            const auto hit = Physics::RayCast(transform.position + lens.eye_offset, transform.front, 3.0f,
                                              Detail::CollisionQuery(impl_->world));
            RaycastStaticResult legacy_hit{};
            legacy_hit.hit = hit.hit;
            legacy_hit.block_center = glm::vec3(hit.cell) + glm::vec3(0.5f);
            legacy_hit.hit_normal = hit.normal;
            const auto* material = input.place && input.allow_interaction ? impl_->SelectedMaterial() : nullptr;
            const bool ready = impl_->UpdateBreaking(input, hit.hit ? std::optional{hit.cell} : std::nullopt, statistics);
            const auto interaction = PlayerController::EvaluateHit(impl_->registry, impl_->world, impl_->player,
                legacy_hit, {input.allow_interaction, input.place, ready, material ? material->PlacementBlock() : std::nullopt},
                impl_->edit_cooldown);
            stage = AdvanceStage::Result;
            // Caller owns this small result; later advances cannot mutate it. Revisit an
            // output buffer only after measured, persistent result-transfer cost (D09).
            AdvanceResult result{ReadPose(impl_->registry, impl_->player), lens, {}, interaction.edit, statistics};
            if (impl_->mining) result.break_progress = impl_->mining->elapsed / impl_->mining->duration;
            if (hit.hit) result.selection = SelectionHit{hit.cell, hit.normal, hit.distance};
            result.frame_owner = impl_->identity;
            result.frame_id = ++impl_->frame_id;
            if ((impl_->npcs && !impl_->npcs->Empty()) || !impl_->drops.Empty() || interaction.edit) {
                result.requires_commit = true;
                impl_->advancing = delta > 0;
                impl_->pending_edit = interaction.edit;
                if (interaction.edit && interaction.edit->operation == World::EditOperation::Set) {
                    const auto& layout = impl_->registry.GetComponent<PlayerInventory>(impl_->player);
                    impl_->pending_placement = Impl::Placement{VersionOf(impl_->player), layout.selected, {material->id, 1}};
                }
                if (ready && interaction.edit) {
                    impl_->pending_target = impl_->mining->target;
                    impl_->mining.reset();
                }
                impl_->pending_frame = true;
            }
            impl_->resume_pending = false;
            return result;
        } catch (...) {
            impl_->state = SessionState::Failed;
            std::throw_with_nested(AdvanceFailed(stage, statistics.physical_steps, statistics.body_commits));
        }
    }
    PlayerView DeriveView(const PlayerPose& pose, const LensState& lens, double aspect_ratio) {
        if (!std::isfinite(aspect_ratio) || aspect_ratio <= 0 || aspect_ratio > (std::numeric_limits<float>::max)() ||
            !PlayerMath::IsFinite(pose.position) || !PlayerMath::IsFinite(pose.forward) || !PlayerMath::IsFinite(pose.up) ||
            !PlayerMath::IsFinite(lens.eye_offset) || !std::isfinite(lens.fov) || lens.fov <= 0 || lens.fov >= 180 ||
            !std::isfinite(lens.near_plane) || !std::isfinite(lens.far_plane) ||
            lens.near_plane <= 0 || lens.far_plane <= lens.near_plane)
            throw Rejected("DeriveView: invalid pose, lens or aspect ratio");
        const auto eye = pose.position + lens.eye_offset;
        if (!PlayerMath::IsFinite(eye)) throw Rejected("DeriveView: eye position overflow");
        return {eye, pose.forward, pose.up, lens.fov, lens.near_plane, lens.far_plane};
    }
    PlayerView SimulationSession::View() const {
        impl_->RequirePlayer();
        return DeriveView(ReadPose(impl_->registry, impl_->player), impl_->CurrentLens(), 1.0);
    }
    InventorySnapshot Detail::SessionDiagnosticsAdapter::AfterPlacement(World::EditResult result,
                                                                        InventorySnapshot before,
                                                                        InventorySnapshot prepared) {
        if (!prepared.player || !before.player) throw Rejected("Expected player inventories");
        PublishPlacement(result, before.stock, *before.player, std::move(prepared));
        return before;
    }
    Detail::SessionDiagnostics Detail::SessionDiagnosticsAdapter::Capture(const SimulationSession& session) {
        const auto& state = *session.impl_;
        SessionDiagnostics result{state.state, state.budget.Remainder(), state.edit_cooldown,
            state.resume_pending, {}};
        if (state.registry.GetStatus().health == ECS::RegistryHealth::Failed) return result;
        try {
            state.RequirePlayer();
            const auto& layout = state.registry.GetComponent<PlayerInventory>(state.player);
            result.selected_slot = layout.selected;
            result.binding = layout.bindings.at(layout.selected);
            if (const auto* item = state.inventory.Find(result.binding)) result.material = item->PlacementBlock();
            const auto& body = state.registry.GetComponent<Physics::RigidBody>(state.player);
            const auto& character = state.registry.GetComponent<Character::CharacterComponent>(state.player);
            if (PlayerMath::IsFinite(body.velocity) && PlayerMath::IsFinite(body.acceleration))
                result.motion = MotionDiagnostics{ReadPose(state.registry, state.player), body, character, state.CurrentLens()};
        } catch (const ECS::RegistryError&) { /* No unsafe ECS access escapes into diagnostics. */ }
        catch (const std::runtime_error&) { /* Missing/unsafe storage is explicitly unavailable. */ }
        return result;
    }
}
