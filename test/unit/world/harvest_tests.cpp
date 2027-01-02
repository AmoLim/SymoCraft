#include "world_test_access.h"
#include <symocraft/simulation/session.h>
#include <symocraft/simulation/component.h>
#include <cstdlib>
#include <array>
#include <fstream>
#include <iostream>
#include <limits>
#include <new>

namespace {
    thread_local bool fail_allocation = false;
    void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
    // Only the World test fixture can exhaust a live chunk's revision.
    void PlacementAtRevisionLimit(SymoCraft::World::VoxelWorld& world) {
        using namespace SymoCraft;
        using namespace Simulation;
        ECS::Registry registry;
        registry.RegisterComponent<Transform>("Transform");
        registry.RegisterComponent<PhysicsStepOrder>("PhysicsStepOrder");
        registry.RegisterComponent<Physics::RigidBody>("RigidBody");
        registry.RegisterComponent<Physics::HitBox>("HitBox");
        registry.RegisterComponent<Character::CharacterComponent>("Character");
        registry.RegisterComponent<Character::PlayerComponent>("Player");
        InventoryConfig config;
        config.items = {{"stone"}, {"stick"}};
        config.items.front().block_placer = BlockPlacer{"stone"};
        config.initial_player = {{"stone",1}};
        config.initial_bindings = {"stone"};
        auto session = SimulationSession::Create(registry,world,{{.5f,200.9f,.5f},0,0},config);
        const auto owner = session->PlayerEntity();
        const auto before = session->InspectInventory(owner);
        const World::BlockCoord support{2,201,0}, target{1,201,0};
        world.TryEdit({World::EditOperation::Set,support,5});
        AdvanceInput input;
        input.place = true;
        const auto frame = session->Advance(0,input);
        Require(frame.edit && frame.edit->position==target, "Missing placement");
        World::WorldTestAccess::Chunk(world,{0,0}).content_revision = std::numeric_limits<World::Revision>::max();
        try {
            session->CommitFrame(world,frame);
            Require(false, "Placement ignored world revision exhaustion");
        } catch (const PlacementFailed& error) {
            Require(error.Stage()==PlacementStage::EditWorld && session->State()==SessionState::Failed &&
                    world.QueryBlock(target).block.block_id==1 &&
                    registry.GetComponent<InventoryStock>(owner)==before.stock &&
                    registry.GetComponent<PlayerInventory>(owner)==*before.player, "Partial placement");
            try { std::rethrow_if_nested(error); } catch (const std::overflow_error&) { return; }
            Require(false, "Lost World failure");
        }
    }
    template<class Exception, class Callback> void Throws(Callback callback) {
        try { callback(); } catch (const Exception&) { return; }
        throw std::runtime_error("Expected exception was not thrown");
    }
}
void* operator new(std::size_t bytes) {
    if (fail_allocation) throw std::bad_alloc();
    if (auto* result = std::malloc(bytes ? bytes : 1)) return result;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

int main(int argc, char** argv) {
    using namespace SymoCraft;
    using namespace SymoCraft::World;
    try {
        Require(argc == 2, "Expected block definition path");
        std::ifstream input(argv[1], std::ios::binary);
        const std::string base{std::istreambuf_iterator<char>(input), {}};
        const std::string entry = "\nresource_block:\n  id: 12\n  side: 2\n  top: 2\n  bottom: 2\n  isSolid: true\n  isTransparent: false\n  drops: [{item: stick, count: 2}]\n";
        const auto definition = BlockDefinition::FromConfig(base + entry);
        const auto loot = definition.LootDeclaration(12);
        Require(loot && loot->drops.size() == 1 && loot->drops[0].item == "stick" &&
                loot->drops[0].minimum == 2 && loot->drops[0].maximum == 2, "Block fields differ");
        Throws<std::runtime_error>([&]{ BlockDefinition::FromConfig(base + entry + "  harvest: {}\n"); });
        Throws<std::runtime_error>([&]{ BlockDefinition::FromConfig(base + entry + "  loot_table: invalid\n"); });
        auto air = base;
        air.insert(air.find("air_block:") + 10, "\n  break_time: 1");
        Throws<std::runtime_error>([&]{ BlockDefinition::FromConfig(air); });
        for (const auto bad : {"0.5", "0", "-1", ".nan", ".inf", "null"}) {
            try {
                BlockDefinition::FromConfig(base + entry + "  break_time: " + bad + "\n");
                Require(false, "Accepted retired field");
            } catch (const std::runtime_error& error) {
                const std::string message = error.what();
                Require(message.find("resource_block") != message.npos && message.find("break_time") != message.npos &&
                        message.find("mineable") != message.npos, "Missing migration diagnostic");
            }
        }
        for (const auto bad : {"0", "-1", "18446744073709551616"}) {
            auto invalid = entry;
            invalid.replace(invalid.find("count: 2"), 8, std::string("count: ") + bad);
            Throws<std::runtime_error>([&] { BlockDefinition::FromConfig(base + invalid); });
        }
        auto world = VoxelWorld::Create(definition, {424242, 2, false}, nullptr, true);
        auto other = VoxelWorld::Create(definition, {424242, 2, false}, nullptr, true);
        PlacementAtRevisionLimit(*other);
        const BlockCoord target{0, 200, 0};
        world->TryEdit({EditOperation::Set, target, 12});
        auto token = *world->CaptureTarget(target);
        Require(world->IsHarvestTargetValid(token) && !other->IsHarvestTargetValid(token), "World identity mismatch accepted");
        world->TryEdit({EditOperation::Set, {1, 200, 0}, 12});
        Require(world->TryEdit({EditOperation::Set, target, 12}).status == EditStatus::Unchanged &&
                world->IsHarvestTargetValid(token), "Unrelated/no-op edit invalidates original target");
        Require(world->TryRemove(world->PlanRemoval(token)).status == EditStatus::Changed, "Conditional remove failed");
        Require(world->TryRemove(world->PlanRemoval(token)).rejection == EditRejection::StaleTarget, "Duplicate remove accepted");
        world->TryEdit({EditOperation::Set, target, 12});
        Require(!world->IsHarvestTargetValid(token), "Same-type replacement resurrected target");
        token = *world->CaptureTarget(target);
        auto& chunk = WorldTestAccess::Chunk(*world, {0, 0});
        const auto content = chunk.content_revision;
        const auto mesh = chunk.mesh_input_revision;
        const BlockCoord fresh{2, 200, 0};
        bool failed = false;
        fail_allocation = true;
        try { world->TryEdit({EditOperation::Set, fresh, 12}); }
        catch (const std::bad_alloc&) { failed = true; }
        fail_allocation = false;
        Require(failed && world->QueryBlock(fresh).block.block_id == 1 &&
                chunk.content_revision == content && chunk.mesh_input_revision == mesh &&
                world->IsHarvestTargetValid(token), "Allocation failure partially committed cell versions");
        const auto old_revision = chunk.content_revision;
        chunk.content_revision = std::numeric_limits<Revision>::max();
        Throws<std::overflow_error>([&] { world->TryRemove(world->PlanRemoval(token)); });
        Require(world->IsHarvestTargetValid(token) && chunk.mesh_input_revision == mesh, "World revision exhaustion changed target");
        chunk.content_revision = old_revision;
        WorldTestAccess::ExhaustHarvestRevision(*world, target);
        auto exhausted = *world->CaptureTarget(target);
        Throws<std::overflow_error>([&] { world->TryRemove(world->PlanRemoval(exhausted)); });
        Require(world->IsHarvestTargetValid(exhausted) && chunk.content_revision == old_revision,
                "Single-cell revision exhaustion partially committed");
        const BlockCoord log{15,210,0}, leaf{16,212,0}, replacement{15,212,1}, adjacent{17,212,0};
        const std::array cells{log, leaf, replacement};
        auto set = [&](BlockCoord p, BlockId id) { world->TryEdit({EditOperation::Set,p,id}); };
        set(log,6); set(leaf,7); set(replacement,7); set(adjacent,7);
        world->RegisterTree(log,cells);
        Throws<std::invalid_argument>([&]{ world->RegisterTree(log,cells); });
        auto root = world->CaptureTarget(log).value();
        const auto stale = world->PlanRemoval(root);
        set(replacement,1); set(replacement,7);
        Require(!world->TryRemove(stale).Accepted(), "Replaced original leaf accepted");
        const auto plan = world->PlanRemoval(root);
        Require(plan.size()==2 && plan[1].target.position==leaf, "Foreign or replaced leaf included");
        auto& neighbor = WorldTestAccess::Chunk(*world,{1,0});
        const auto before = chunk.content_revision, other_mesh = neighbor.mesh_input_revision;
        neighbor.mesh_input_revision = std::numeric_limits<Revision>::max()-1;
        Throws<std::overflow_error>([&]{world->TryRemove(plan);});
        neighbor.mesh_input_revision = other_mesh;
        fail_allocation = true;
        Throws<std::bad_alloc>([&]{world->TryRemove(plan);});
        fail_allocation = false;
        Require(world->PlanRemoval(root)==plan && chunk.content_revision==before,"Partial tree change");
        Require(world->TryRemove(plan).status==EditStatus::Changed && neighbor.mesh_input_revision==other_mesh+2 &&
                chunk.content_revision==before+1 && world->QueryBlock(leaf).block.block_id==1 &&
                world->QueryBlock(adjacent).block.block_id==7 && world->QueryBlock(replacement).block.block_id==7,
                "Wrong cross-chunk tree change");

        const std::array crown{log,leaf,replacement,adjacent};
        for (auto p : crown) set(p, p==log ? BlockId{6} : BlockId{7});
        world->RegisterTree(log,crown);
        const auto all=world->PlanRemoval(world->CaptureTarget(log).value());
        Require(all.size()==4 && all==world->PlanRemoval(all.front().target) &&
                !all.front().original_tree_leaf && all.front().cause==RemovalCause::Direct, "Unexpected trunk plan");
        for (size_t i=1;i<all.size();++i) {
            const auto single=world->PlanRemoval(all[i].target);
            Require(all[i].original_tree_leaf && all[i].cause==RemovalCause::AutoClear &&
                    single.size()==1 && single.front().original_tree_leaf &&
                    single.front().cause==RemovalCause::Direct, "Wrong leaf facts");
        }
        auto invalid = all;
        invalid.back().original_tree_leaf = false;
        Require(!world->TryRemove(invalid).Accepted(), "Accepted stale leaf facts");
        world->TryRemove(world->PlanRemoval(all[1].target));
        const auto rest=world->PlanRemoval(all.front().target);
        Require(rest.size()==3 && rest[1]==all[2] && rest[2]==all[3],"Split crown changed");
        world->TryRemove(rest);
        set(log,6); world->RegisterTree(log,std::array{log});
        Require(world->PlanRemoval(*world->CaptureTarget(log)).size()==1,"Bare trunk cleared leaves");
        world->TryEdit({EditOperation::Remove,log});
        set(log,6); set(leaf,7);
        Require(!world->PlanRemoval(*world->CaptureTarget(leaf)).front().original_tree_leaf,"Placed leaf is original");
        world->RegisterTree(log,std::array{log,leaf});
        Require(world->PlanRemoval(*world->CaptureTarget(leaf)).front().original_tree_leaf,"Single remaining leaf");
        const Generation::Settings forest{424242,4,true};
        auto natural=VoxelWorld::Create(definition,forest,nullptr,true);
        auto original=VoxelWorld::Create(definition,forest);
        auto repeat=VoxelWorld::Create(definition,forest,nullptr,true);
        Require(natural->Digest()==original->Digest() && natural->FindSpawn()==original->FindSpawn(),
                "Tree tracking changed terrain or spawn");
        unsigned logs=0,leaves=0;
        for(int x=-64;x<80;++x) for(int z=-64;z<80;++z) for(int y=86;y<160;++y) {
            const BlockCoord p{x,y,z};
            if(natural->QueryBlock(p).block.block_id!=6) continue;
            auto a=natural->PlanRemoval(*natural->CaptureTarget(p));
            auto b=repeat->PlanRemoval(*repeat->CaptureTarget(p));
            Require(a.size()==b.size(),"Natural membership not reproducible");
            for(size_t i=0;i<a.size();++i)
                Require(a[i].target.position==b[i].target.position && a[i].original_tree_leaf==b[i].original_tree_leaf &&
                        a[i].cause==b[i].cause, "Natural leaf membership changed");
            ++logs;
            leaves+=static_cast<unsigned>(a.size()-1);
            natural->TryRemove(a); repeat->TryRemove(b);
        }
        Require(logs && leaves,"Missing natural trees");
        std::cout << "Harvest rules, target identity, ABA, no-op and failure atomicity passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_allocation = false;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
