#include <symocraft/simulation/session.h>
#include <symocraft/simulation/component.h>
#include "npc_diagnostics.h"
#include <symocraft/foundation/document_io.h>
#include <algorithm>
#include <array>
#include <random>
#include <chrono>
#include <filesystem>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace {
    thread_local bool fail_next_allocation = false;
    using namespace SymoCraft;
    using namespace Simulation;
    void Require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
    template<class Error, class Call> void Throws(Call&& call) {
        try { call(); } catch (const Error&) { return; }
        throw std::runtime_error("Expected exception was not thrown");
    }
    void Register(ECS::Registry& registry) {
        registry.RegisterComponent<Transform>("Transform");
        registry.RegisterComponent<PhysicsStepOrder>("PhysicsStepOrder");
        registry.RegisterComponent<Physics::RigidBody>("RigidBody");
        registry.RegisterComponent<Physics::HitBox>("HitBox");
        registry.RegisterComponent<Character::CharacterComponent>("Character");
        registry.RegisterComponent<Character::PlayerComponent>("Player");
    }
    InventoryConfig rules;
    std::vector<ContentDocument> shipped;
    constexpr World::BlockCoord origin{0,200,0};
    struct Fixture {
        ECS::Registry registry;
        std::unique_ptr<World::VoxelWorld> world;
        std::unique_ptr<SimulationSession> session;
        explicit Fixture(const World::BlockDefinition& definition, DropSettings settings = {},
                         InventoryConfig config = rules, PlayerPose pose = {{-2.5f, 200.9f, .5f}, 0, -20},
                         std::span<const ContentDocument> docs = shipped, std::uint32_t seed = 424242) {
            Register(registry);
            world = World::VoxelWorld::Create(definition, {seed, 2, false}, nullptr, true);
            for (int x = -6; x <= 6; ++x) for (int z = -6; z <= 6; ++z)
                world->TryEdit({World::EditOperation::Set, {x, 199, z}, 5});
            world->TryEdit({World::EditOperation::Set, {0, 200, 0}, 6});
            session = SimulationSession::Create(registry, *world, pose, std::move(config), settings, docs);
        }
        ECS::EntityId Add(std::uint64_t key = 1, glm::vec3 position = {-.5f, 200.9f, .5f}, NpcKind kind = NpcKind::Human,
                          std::vector<ItemAmount> stock = {}) {
            NpcConfig config;
            config.kind = kind;
            config.order_key = key;
            config.position = position;
            return session->AddNpc(config,stock);
        }
        AdvanceResult Advance(double seconds = .1) { return session->Advance(seconds, {}); }
        void Step(double seconds = .1) {
            const auto result = Advance(seconds);
            if (result.requires_commit) session->CommitFrame(*world, result);
        }
        AdvanceResult Aim(World::BlockCoord expected = origin) {
            AdvanceInput input;
            input.remove = true;
            for (int i = 0; i < 50; ++i) {
                const auto result = session->Advance(.1, input);
                if (result.edit) {
                    Require(result.requires_commit && result.edit->position == expected &&
                            result.break_progress == 1.0, "Wrong target or unfinished removal");
                    return result;
                }
                if (result.requires_commit) session->CommitFrame(*world, result);
            }
            throw std::runtime_error("No timed player removal");
        }
        void Break() { const auto frame = Aim(); session->CommitFrame(*world,frame); }
        void WaitForPickup(int limit = 10) {
            for (int i=0; i<limit; ++i) {
                Step();
                if (!session->LastPickups().empty()) return;
            }
            throw std::runtime_error("No pickup after landing");
        }
        AdvanceResult Ready(ECS::EntityId entity) {
            for (unsigned frame = 0; frame < 120; ++frame) {
                auto result = Advance();
                const auto action = session->InspectNpc(entity).action;
                if (action.phase == ActionPhase::Ready) return result;
                Require(action.phase != ActionPhase::Failed, ActionFailureName(action.failure));
                session->CommitFrame(*world, result);
            }
            throw std::runtime_error("NPC did not reach harvest-ready within bounded sequence");
        }
    };
    const PlayerPose close_pose{{-1.f,200.9f,.5f},0,-35};
    void DefaultMaterialDrops(const World::BlockDefinition& definition) {
        for (auto name : {"grass_block", "sand", "dirt", "stone", "cobblestone",
                          "oak_log", "oak_leaves", "oak_planks", "birch_planks"}) {
            Fixture f(definition);
            const auto id = f.world->FindBlockId(name).value();
            f.world->TryEdit({World::EditOperation::Set, origin, id});
            f.Break();
            const auto drops = f.session->Drops();
            Require(drops.size() == 1 && drops.front().item == ItemAmount{name, 1},
                    "Expected one matching material per block");
        }
    }
    void DropAssembly(const World::BlockDefinition& definition) {
        for (const auto* missing : {"oak_log","stone","oak_seed"}) {
            auto config = rules;
            std::erase_if(config.items,[&](const auto& item){ return item.id == missing; });
            Throws<Rejected>([&] { Fixture f(definition,{},config); });
        }
        for (const auto& extra : std::vector<ExtraProduct>{{6,{"absent",1}},{6,{"oak_log",0}},{9,{"oak_log",1}}})
            Throws<Rejected>([&] { Fixture f(definition,{true,{extra}}); });

        Fixture f(definition,{true,{{6,{"fruit",3}}}});
        const auto player = f.session->PlayerEntity();
        const auto before = f.session->InspectInventory(player);
        const auto frame = f.Aim();
        Require(f.session->Drops().empty(),"Scenery edit spawned drops");
        auto changed = frame;
        changed.edit.reset();
        Throws<Rejected>([&] { f.session->EditInventory(before.Version(),{}); });
        Throws<Rejected>([&] { f.session->TransferInventory(before.Version(),Transfer::Take,{}); });
        Fixture foreign(definition);
        const auto other = foreign.Aim();
        Throws<Rejected>([&] { f.session->CommitFrame(*foreign.world,frame); });
        Throws<Rejected>([&] { f.session->CommitFrame(*f.world,other); });
        f.session->CommitFrame(*f.world,changed);
        Throws<Rejected>([&] { f.session->CommitFrame(*f.world,frame); });
        const auto piles = f.session->Drops();
        Require(piles.size()==2 && piles.front().item==ItemAmount{"oak_log",1} && piles.back().item==ItemAmount{"fruit",3} &&
                f.session->InspectInventory(player)==before, "Player product mismatch or immediate inventory credit");
        foreign.world->TryEdit({World::EditOperation::Remove,origin});
        foreign.world->TryEdit({World::EditOperation::Set,origin,6});
        foreign.session->CommitFrame(*foreign.world,other);
        Require(foreign.session->Drops().empty() && foreign.session->LastPlayerFailure()==ActionFailure::InvalidTarget &&
                foreign.world->QueryBlock(origin).block.block_id==6,"Stale player batch affected replacement");

        Fixture stone(definition);
        stone.world->TryEdit({World::EditOperation::Set,origin,5});
        Require(stone.session->Content().mineable.contains(5),"Stone component missing");
        stone.Break();
        Require(stone.session->Drops().size()==1 && stone.session->Drops().front().item==ItemAmount{"stone",1},
                "No ordinary material from player removal");
        stone.world->TryEdit({World::EditOperation::Set,origin,5});
        AdvanceInput input;
        input.place = input.remove = true;
        auto cooldown = stone.session->Advance(.05,input);
        Require(!cooldown.edit,"Cooldown lost after removal");
        stone.session->CommitFrame(*stone.world,cooldown);
        stone.Step();
        Require(stone.session->EditInventory(stone.session->VersionOf(stone.session->PlayerEntity()),
                {EditKind::Select, {}, {}, 0, false, 2}) == InventoryError::None, "Select oak planks");
        const auto stock = stone.session->InspectInventory(stone.session->PlayerEntity());
        const auto placement = stone.session->Advance(.1,input);
        Require(placement.edit && placement.edit->operation==World::EditOperation::Set,"Placement lost priority");
        stone.session->CommitFrame(*stone.world,placement);
        Require(placement.edit->id == 8 && stone.session->ItemCount(stock.actor, "oak_planks") == 6 &&
                stone.session->Drops().size()==1, "Placement debit or pile count wrong");

        Fixture tree(definition);
        const World::BlockCoord leaf{0,201,0};
        tree.world->TryEdit({World::EditOperation::Set,leaf,7});
        tree.world->RegisterTree(origin,std::array{origin,leaf});
        tree.Break();
        const auto canopy = tree.session->Drops();
        Require(canopy.size() >= 2 && canopy[0].item == ItemAmount{"oak_log",1} &&
                canopy[1].item == ItemAmount{"oak_leaves",1}, "Missing trunk or leaf material");
        for (size_t i=1; i<canopy.size(); ++i)
            Require(canopy[i].position == glm::vec3(leaf)+.5f, "Wrong origin for leaf drops");
    }

    void SharedBreaking(const World::BlockDefinition& definition) {
        Fixture f(definition);
        AdvanceInput held;
        held.remove = true;
        const auto tick = [&](double dt, const AdvanceInput& input) {
            const auto result = f.session->Advance(dt,input);
            Require(!result.edit && f.session->Drops().empty(), "Early removal");
            if (result.requires_commit) f.session->CommitFrame(*f.world,result);
            return result.break_progress;
        };
        Require(tick(.1,held)==0, "Charged the start frame");
        const auto tiny = tick(.00001,held);
        Require(tiny && *tiny>0 && *tiny<.00001, "Ignored zero-step input");
        Require(std::abs(tick(5,held).value()-*tiny-.05)<1e-7, "Player used unclipped dt");
        auto release = held;
        release.remove_released = true;
        Require(tick(.1,release)==0, "Re-press inherited progress");
        Require(tick(.1,held).value()>0 && !tick(.1,{}) && tick(.1,held)==0, "Release did not reset");
        auto ui = held;
        ui.allow_interaction = false;
        Require(tick(.1,held).value()>0 && !tick(.1,ui) && tick(.1,held)==0, "Inventory input broke a block");
        f.session->Pause();
        f.session->Resume();
        Require(tick(6,held)==0 && tick(.1,held).value()>0, "Pause carried player progress");
        f.world->TryEdit({World::EditOperation::Set,{4,200,1},6});
        f.world->TryEdit({World::EditOperation::Set,origin,6});
        Require(tick(.1,held).value()>.09, "Unrelated or unchanged edit cancelled progress");
        f.world->TryEdit({World::EditOperation::Remove,origin});
        f.world->TryEdit({World::EditOperation::Set,origin,6});
        Require(tick(.1,held)==0, "Replacement inherited progress");
        auto& pose = f.registry.GetComponent<Transform>(f.session->PlayerEntity());
        pose.position.z = 1.5f;
        Require(!tick(.1,held), "Lost target still accumulating");
        f.world->TryEdit({World::EditOperation::Set,{0,200,1},6});
        Require(tick(.1,held)==0 && tick(.1,held).value()>0, "Failed to acquire new cell");
        pose.position.z = .5f;
        Require(tick(.1,held)==0 && tick(.1,held).value()>0, "Changed target inherited progress");
        auto place = held;
        place.place = true;
        Require(!tick(.1,place) && !tick(.1,held) && tick(.1,held)==0, "Placement priority or cooldown");

        NpcConfig worker;
        worker.position = {-.5f,200.9f,.5f};
        for (double bad : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN()}) {
            worker.efficiency = bad;
            Throws<Rejected>([&]{ f.session->AddNpc(worker); });
        }
        worker.efficiency = std::numeric_limits<double>::denorm_min();
        const auto slow = f.session->AddNpc(worker);
        Throws<Rejected>([&]{ f.session->StartHarvest(slow,origin); });
        f.session->RemoveNpc(slow);
        worker.efficiency = 2;
        const auto actor = f.session->AddNpc(worker);
        f.session->StartHarvest(actor,origin);
        Require(f.session->InspectNpc(actor).action.duration_seconds==1, "NPC efficiency ignored");
        for (int i=0; i<15 && f.world->QueryBlock(origin).block.block_id==6; ++i) tick(.1,held);
        Require(f.session->InspectNpc(actor).action.phase==ActionPhase::Succeeded &&
                f.session->Drops().size()==1, "Incomplete player action reserved the block");
        const auto after = f.session->Advance(.1,held);
        Require(!after.break_progress && !after.edit, "Progress survived NPC removal");
        f.session->CommitFrame(*f.world,after);

        Fixture unbound(definition, {}, rules, close_pose, {});
        const auto human = unbound.Add();
        unbound.session->StartHarvest(human,origin);
        Require(unbound.session->InspectNpc(human).action.failure == ActionFailure::Unharvestable,
                "No component should mean no target");
        for (int i=0; i<25; ++i) {
            const auto frame = unbound.session->Advance(.1,held);
            Require(!frame.break_progress && !frame.edit,"Player bypassed missing component");
            unbound.session->CommitFrame(*unbound.world,frame);
        }
    }

    void PoolSelection(const World::BlockDefinition& definition, std::string blocks) {
        using Detail::NpcDiagnosticsAdapter;
        Fixture base(definition);
        const auto& products = base.session->Content().products.at(7);
        const auto& pools = products.appended;
        Require(!products.has_base && pools.size()==3, "Expected three leaf pools and default material");
        for (auto cause : {World::RemovalCause::Direct, World::RemovalCause::AutoClear}) {
            const bool direct = cause==World::RemovalCause::Direct;
            const World::RemovalCell original{{},true,cause};
            for (const auto& pool : pools)
                Require(!NpcDiagnosticsAdapter::Sample(pool, {{},false,cause},{}), "Placed leaf drew loot");
            Require(!NpcDiagnosticsAdapter::Sample(pools[direct ? 2 : 1], original, {}),
                    "Wrong removal cause drew a stick");
            const unsigned slots = direct ? 2 : 20;
            unsigned seeds=0, sticks=0, both=0;
            for (std::uint64_t a=0; a<20; ++a) for (std::uint64_t b=0; b<slots; ++b) {
                const auto seed = NpcDiagnosticsAdapter::Sample(pools[0],original,std::array{a});
                const auto stick = NpcDiagnosticsAdapter::Sample(pools[direct ? 1 : 2],original,std::array{b});
                if (seed) {
                    ++seeds;
                    Require(*seed==ItemAmount{"oak_seed",1}, "Incorrect seed entry");
                }
                if (stick) {
                    ++sticks;
                    Require(*stick==ItemAmount{"stick",1}, "Incorrect stick entry");
                }
                if (seed && stick) ++both;
            }
            Require(seeds==slots && sticks==20 && both==1, "Incorrect independent leaf probabilities");
        }
        const std::array docs{ContentDocument{"pools", Data::LoadYaml(R"(
block_components: [{target: oak_log, components: {mineable: {hardness: 0.5}}}]
block_tags: [{id: logs, members: [oak_log]}]
loot_tables:
  - id: timber
    pools: [{entries: [{item: stone, count: 2}]}]
  - id: extra
    pools:
      - entries: [{item: fruit, count: 3}]
      - entries: [{empty: true}]
  - id: ranged
    pools:
      - entries: [{empty: true, weight: 3}, {item: stick, count: {min: 2, max: 5}, weight: 2}]
bindings:
  - {target: oak_log, mode: append, loot_table: extra}
  - {target: "#logs", mode: append, loot_table: extra}
)")}};
        const auto custom = [&](std::string declaration) {
            auto config = blocks;
            config.insert(config.find("oak_log:")+8,"\n  "+declaration);
            return World::BlockDefinition::FromConfig(config);
        };
        for (const auto* rule : {"drops: [{item: stone, count: 2}]", "loot_table: timber", "drops: []", ""}) {
            Fixture f(custom(rule), {}, rules, close_pose, docs);
            const auto& pool = f.session->Content().tables.at("ranged").front();
            for (std::uint64_t offset=0; offset<3; ++offset)
                Require(!NpcDiagnosticsAdapter::Sample(pool, {}, std::array{offset}), "Empty weight lost");
            for (std::uint64_t count : {2,5}) for (std::uint64_t offset : {3,4})
                Require(NpcDiagnosticsAdapter::Sample(pool, {}, std::array{offset,count})==ItemAmount{"stick",count},
                        "Weighted count range is not inclusive");
            f.Break();
            const auto piles = f.session->Drops();
            const bool empty = std::string_view(rule)=="drops: []";
            Require(piles.size()==(empty ? 1 : 2) && piles.back().item==ItemAmount{"fruit",3},
                    "Explicit empty, default or duplicate append");
            if (!empty) Require(piles.front().item==(*rule ? ItemAmount{"stone",2} : ItemAmount{"oak_log",1}),
                                "Wrong resolved base");
        }
        const std::array none{ContentDocument{"none",Data::LoadYaml(R"(
block_components: [{target: oak_log, components: {mineable: {hardness: 0.5}}}]
loot_tables: [{id: nothing, pools: [{entries: [{empty: true}]}]}]
bindings: [{target: oak_log, loot_table: nothing}]
)")}};
        auto no_seed = rules;
        std::erase_if(no_seed.items,[](const auto& item){return item.id=="oak_seed";});
        Fixture f(definition,{},no_seed,close_pose,none);
        const auto actor = f.Add();
        f.session->StartHarvest(actor,origin);
        const auto frame = f.Ready(actor);
        f.session->CommitFrame(*f.world,frame);
        Require(f.world->QueryBlock(origin).block.block_id==1 && f.session->Drops().empty() &&
                f.session->InspectNpc(actor).action.phase==ActionPhase::Succeeded, "Empty harvest failed");
        Throws<Rejected>([&]{ f.session->CommitFrame(*f.world, frame); });
    }

    Data::Value& OakLeafPools(std::vector<ContentDocument>& docs) {
        for (auto& doc : docs) {
            const auto& tables = std::as_const(doc.data)["loot_tables"];
            for (std::size_t i = 0; i < tables.size(); ++i)
                if (tables[i]["id"].as<std::string>() == "symocraft:oak_leaf_extras")
                    return doc.data["loot_tables"][i]["pools"];
        }
        throw std::runtime_error("Missing oak leaf loot table");
    }

    void LeafDrops(const World::BlockDefinition& definition) {
        const PlayerPose pose{{-2.5f,200.9f,.5f},0,-20};
        const World::BlockCoord log{1,200,0}, other_log{1,200,3}, other_leaf{0,200,3};
        const std::array<World::BlockCoord,3> leaves{origin,World::BlockCoord{0,200,1},World::BlockCoord{0,200,2}};
        auto prepare = [&](Fixture& f) {
            for (auto p : leaves) f.world->TryEdit({World::EditOperation::Set,p,7});
            f.world->TryEdit({World::EditOperation::Set,log,6});
            f.world->RegisterTree(log,std::array{log,leaves[2],leaves[1],leaves[0]});
            f.world->TryEdit({World::EditOperation::Set,other_log,6});
            f.world->TryEdit({World::EditOperation::Set,other_leaf,7});
            f.world->RegisterTree(other_log,std::array{other_log,other_leaf});
        };
        auto aim = [&](Fixture& f, World::BlockCoord p) {
            auto& player = f.registry.GetComponent<Transform>(f.session->PlayerEntity());
            player.position = glm::vec3(p) + glm::vec3(p==log ? 3.5f : -2.5f,.9f,.5f);
            player.yaw = p==log ? 180.f : 0.f;
            return f.Aim(p);
        };
        const auto submit = [&](Fixture& f, World::BlockCoord p) {
            const auto frame = aim(f,p);
            f.session->CommitFrame(*f.world,frame);
            Throws<Rejected>([&]{ f.session->CommitFrame(*f.world,frame); });
        };
        // PLANT-D03: force each extreme through data, not statistical sampling.
        for (const std::string entry : {"item: oak_seed","empty: true",""}) {
            auto docs = shipped;
            auto& pools = OakLeafPools(docs);
            if (entry.empty()) pools = Data::LoadYaml("[{entries: [{empty: true}]}]");
            else pools = Data::LoadYaml("[{condition: original_tree_leaf, entries: [{" + entry + "}]}]");
            for (int direct : {0,1,3}) {
                Fixture f(definition,{false},rules,pose,docs);
                prepare(f);
                for (int i=0;i<direct;++i) submit(f,leaves[i]);
                submit(f,log);
                const auto neighbor = f.world->PlanRemoval(f.world->CaptureTarget(other_leaf).value());
                Require(neighbor.size()==1 && neighbor.front().original_tree_leaf, "Neighbor lost leaf eligibility");
                std::array<unsigned,3> seeds{};
                unsigned material = 0;
                for (const auto& pile : f.session->Drops()) {
                    if (pile.item.id=="oak_leaves") ++material;
                    if (pile.item.id!="oak_seed") continue;
                    const auto p = World::BlockCoord(glm::floor(pile.position));
                    Require(p.x==0 && p.z>=0 && p.z<3 && pile.item.quantity==1,"Wrong seed origin");
                    ++seeds[p.z];
                }
                Require(material==3, "Lost leaf material");
                for (auto count : seeds) Require(count==unsigned(entry=="item: oak_seed"), "Hidden seed quota");
            }
        }

        // The same first draw must be used after a rejected whole-canopy attempt.
        using Fault = Detail::DropFault;
        auto trial = [&](Fault fault, unsigned direct, unsigned seed) {
            Fixture f(definition,{false},rules,pose,shipped,seed);
            prepare(f);
            for (unsigned i=0;i<direct;++i) submit(f,leaves[i]);
            if (fault!=Fault::None) {
                const auto target = *f.world->CaptureTarget(log);
                const auto before = f.world->PlanRemoval(target);
                const auto frame = aim(f,log);
                Detail::NpcDiagnosticsAdapter::Inject(*f.session,fault);
                f.session->CommitFrame(*f.world,frame);
                Require(f.world->PlanRemoval(target)==before && f.session->Drops().empty(),
                        "Failed canopy removal leaked changes");
            }
            submit(f,log);
            // A later removal also checks the random stream after publication.
            f.world->TryEdit({World::EditOperation::Set,log,6});
            f.world->TryEdit({World::EditOperation::Set,origin,7});
            f.world->RegisterTree(log,std::array{log,origin});
            submit(f,origin);
            std::vector<std::pair<std::string,int>> results;
            for (const auto& pile : f.session->Drops())
                results.emplace_back(pile.item.id,int(std::floor(pile.position.z)));
            return results;
        };
        // Pick deterministic inputs with a seed only at the second leaf. Each
        // original also consumes its own stick draw, even on automatic removal.
        for (unsigned direct : {0,1,3}) {
            for (unsigned seed=1;;++seed) {
                Require(seed<1000,"No controlled sequence found");
                std::mt19937_64 rng(seed);
                std::vector<std::pair<std::string,int>> expected;
                unsigned hits=0;
                for (int i=0;i<4;++i) {
                    if (i==int(direct)) expected.emplace_back("oak_log",0);
                    const int z=i%3;
                    expected.emplace_back("oak_leaves",z);
                    if (std::uniform_int_distribution<std::uint64_t>(0,19)(rng)==0) {
                        hits |= 1u<<i;
                        expected.emplace_back("oak_seed",z);
                    }
                    const bool manual = i<int(direct) || i==3;
                    if (std::uniform_int_distribution<std::uint64_t>(0,manual ? 1 : 19)(rng)==0)
                        expected.emplace_back("stick",z);
                }
                if (hits!=2) continue;
                Require(trial(Fault::None,direct,seed)==expected,"Wrong leaf draw sequence");
                if (!direct) for (auto fault : {Fault::Overflow,Fault::RejectRemoval})
                    Require(trial(fault,direct,seed)==expected,"Retry changed random state");
                break;
            }
        }

        // PLANT-D04: even guaranteed rolls must exclude a replacement and a placed leaf.
        auto docs = shipped;
        OakLeafPools(docs) = Data::LoadYaml(R"(
- {condition: original_tree_leaf, entries: [{item: oak_seed}]}
- {condition: original_tree_leaf, removal: direct, entries: [{item: stick}]}
)");
        for (bool original : {false,true}) {
            Fixture f(definition,{false},rules,pose,docs);
            prepare(f);
            if (!original) {
                f.world->TryEdit({World::EditOperation::Remove,origin});
                f.world->TryEdit({World::EditOperation::Set,origin,7});
            }
            const auto actor = f.Add();
            f.session->StartHarvest(actor,origin);
            f.session->CommitFrame(*f.world,f.Ready(actor));
            const auto items = f.session->Drops();
            Require(items.size()==(original ? 3 : 1) && items[0].item==ItemAmount{"oak_leaves",1},
                    "NPC leaf eligibility");
            if (original) Require(items[1].item==ItemAmount{"oak_seed",1} &&
                                  items[2].item==ItemAmount{"stick",1},"Missing simultaneous outcomes");
        }
    }

    void LogRoundTrip(const World::BlockDefinition& definition) {
        auto empty = rules;
        empty.initial_player.clear();
        empty.initial_bindings.clear();
        Fixture f(definition,{},empty,{{-1.35f,200.9f,.5f},0,-24});
        f.world->TryEdit({World::EditOperation::Set,{1,200,0},5});
        const auto player = f.session->PlayerEntity();
        f.Break();
        Require(f.session->Drops().size()==1 && f.session->ItemCount(player,"oak_log")==0, "Instant credit");
        f.WaitForPickup();
        Require(f.session->ItemCount(player,"oak_log")==1 &&
                f.session->EditInventory(f.session->VersionOf(player),{EditKind::Bind,{0,0}})==InventoryError::None,
                "Log cannot be selected after pickup");
        f.Step();
        AdvanceInput place;
        place.place=true;
        const auto frame=f.session->Advance(.1,place);
        Require(frame.edit && frame.edit->position==origin && frame.edit->id==6, "Log not placeable");
        f.session->CommitFrame(*f.world,frame);
        Require(f.world->QueryBlock(origin).block.block_id==6 && !f.session->ItemCount(player,"oak_log"),
                "Log failed to round-trip");
    }

    void ExplicitPlacement(const World::BlockDefinition& definition, const std::filesystem::path& root) {
        auto config = rules;
        for (auto& item : config.items) if (item.id == "stone") item.block_placer.reset();
        config.items.push_back({"stone_kit"});
        config.items.back().block_placer = BlockPlacer{"stone"};
        config.initial_player = {{"stone_kit",1}, {"stone",2}};
        config.initial_bindings = {"stone_kit","stone"};
        const std::array docs{ContentDocument{"items.yaml", Data::LoadYamlFile(root / "content/items.yaml")},
                              ContentDocument{"blocks.yaml", Data::LoadYamlFile(root / "content/blocks.yaml")}};
        Fixture f(definition, {}, config, {{-1.6f,200.9f,.5f},0,-30}, docs);
        auto& session = *f.session;
        const auto player = session.PlayerEntity();
        Require(session.Content().item_tags.TagsOf("stone_kit").empty(), "Unexpected kit tags");
        AdvanceInput use;
        use.place = true;
        auto frame = session.Advance(.1, use);
        Require(frame.edit && frame.edit->id == 5 && frame.requires_commit, "Wrong explicit block target");
        const auto target = frame.edit->position;
        session.CommitFrame(*f.world, frame);
        Require(f.world->QueryBlock(target).block.block_id == 5 && session.ItemCount(player,"stone_kit") == 0 &&
                session.ItemCount(player,"stone") == 2 && session.Drops().empty(), "Wrong source debited");
        f.Step();
        use.place = false;
        use.remove = true;
        frame = f.Aim(target);
        Require(frame.edit && frame.edit->position == target, "Stone not targeted");
        session.CommitFrame(*f.world, frame);
        const auto drops = session.Drops();
        Require(drops.size() == 1 && drops[0].item == ItemAmount{"stone",1}, "Placement changed removal loot");
        f.WaitForPickup();
        Require(session.ItemCount(player,"stone") == 3 && !session.ItemCount(player,"stone_kit"), "Kit refunded");
        Require(session.EditInventory(session.VersionOf(player), {EditKind::Select, {}, {}, 0, false, 1})
                == InventoryError::None, "Cannot select stone");
        f.Step();
        use.place = true;
        use.remove = false;
        frame = session.Advance(.1, use);
        Require(frame.selection && !frame.edit && session.ItemCount(player,"stone") == 3,
                "Same name, tags or loot implicitly granted placement");
        if (frame.requires_commit) session.CommitFrame(*f.world, frame);
    }

    void BuildingAndPickup(const World::BlockDefinition& definition) {
        Fixture oak(definition,{},rules,{{-1.6f,200.9f,.5f},0,-30});
        const auto owner = oak.session->PlayerEntity();
        Require(oak.session->EditInventory(oak.session->VersionOf(owner),
                {EditKind::SwapBindings, {}, {}, 0, false, 0, EquipmentSlot::None, 2})==InventoryError::None,
                "Swap to oak");
        AdvanceInput intent;
        intent.place = true;
        auto frame = oak.session->Advance(.1,intent);
        Require(frame.edit && frame.edit->id==8, "No oak placement");
        const auto placed = frame.edit->position;
        oak.session->CommitFrame(*oak.world,frame);
        Require(oak.session->ItemCount(owner,"oak_planks")==6 && oak.session->Drops().empty(), "Oak debit");
        oak.Step();
        intent.place = false;
        intent.remove = true;
        frame = oak.Aim(placed);
        Require(frame.edit && frame.edit->position==placed, "Did not hit placed block");
        oak.session->CommitFrame(*oak.world,frame);
        Require(oak.session->Drops().size()==1 && oak.session->Drops()[0].item==ItemAmount{"oak_planks",1} &&
                oak.session->ItemCount(owner,"oak_planks")==6, "Removal credited wrong item or too soon");
        oak.WaitForPickup();
        Require(oak.session->Drops().empty() && oak.session->ItemCount(owner,"oak_planks")==7, "Oak round trip");

        auto config = rules;
        config.initial_player = {{"stone",1}};
        config.initial_bindings = {"stone"};
        Fixture f(definition,{},config);
        const auto player = f.session->PlayerEntity();
        f.world->TryEdit({World::EditOperation::Set,origin,5});
        f.Break();
        constexpr World::BlockCoord tree{4,200,0};
        f.world->TryEdit({World::EditOperation::Set,tree,6});
        f.world->TryEdit({World::EditOperation::Set,{2,200,0},5});
        const auto npc = f.Add(1,{3.5f,200.9f,.5f});
        f.session->StartHarvest(npc,tree);
        for (int i=0; i<30; ++i) {
            const auto action = f.session->InspectNpc(npc).action;
            if (action.phase!=ActionPhase::Harvesting || action.elapsed_seconds+.10001<action.duration_seconds) {
                f.Step();
                continue;
            }
            Require(f.session->Drops().size()==1 && f.session->Drops().front().grounded,"Missing old drop");
            auto& pose = f.registry.GetComponent<Transform>(player);
            pose.position = {-.5f,200.9f,.5f};
            pose.pitch = -20;
            AdvanceInput place;
            place.place = true;
            const auto last = f.session->Advance(.1,place);
            Require(last.edit && last.edit->id==5 && f.session->InspectNpc(npc).action.phase==ActionPhase::Ready,
                    "Expected simultaneous placement and harvest");
            f.session->CommitFrame(*f.world,last);
            const auto stock = f.session->InspectInventory(player);
            const auto pickups = f.session->LastPickups();
            Require(stock.player->bindings.front().empty() && stock.stock.Count("stone")==1 &&
                    f.world->QueryBlock(last.edit->position).block.block_id==5 &&
                    pickups.size()==1 && pickups[0].actor==player && pickups[0].item==ItemAmount{"stone",1} &&
                    f.session->InspectNpc(npc).action.phase==ActionPhase::Succeeded &&
                    f.session->Drops().size()==1 && f.session->Drops().front().item==ItemAmount{"oak_log",1},
                    "Player debit, NPC harvest and old pickup are out of order");
            return;
        }
        throw std::runtime_error("No simultaneous harvest");
    }

    void CommitFaults(const World::BlockDefinition& definition) {
        using Fault = Detail::DropFault;
        for (bool player : {false,true}) {
            for (auto fault : {Fault::None,Fault::Overflow,Fault::RejectRemoval,Fault::WorldFailure,Fault::AfterRemove}) {
                Fixture f(definition);
                const auto actor = player ? f.session->PlayerEntity() : f.Add();
                if (!player) f.session->StartHarvest(actor,origin);
                const auto frame = player ? f.Aim() : f.Ready(actor);
                const auto before = f.session->InspectInventory(actor);
                const auto target = f.world->CaptureTarget(origin);
                Detail::NpcDiagnosticsAdapter::Inject(*f.session,fault);
                fail_next_allocation = fault==Fault::None;
                try {
                    f.session->CommitFrame(*f.world,frame);
                    Require(fault!=Fault::WorldFailure && fault!=Fault::AfterRemove,"Fatal commit fault did not escape");
                    const auto reason = player ? f.session->LastPlayerFailure() : f.session->InspectNpc(actor).action.failure;
                    Require(reason==(fault==Fault::None ? ActionFailure::DropPreparation :
                            fault==Fault::Overflow ? ActionFailure::DropOverflow : ActionFailure::WorldRejected) &&
                            f.session->InspectInventory(actor)==before && f.session->State()==SessionState::Ready,
                            "Recoverable removal fault changed inventory or reason");
                } catch (const HarvestCommitFailed& error) {
                    const bool changed = fault==Fault::AfterRemove;
                    Require(error.Entity()==actor && (error.Action()==0)==player && error.WorldChanged()==changed &&
                            !error.DropsPublished() && f.session->State()==SessionState::Failed &&
                            error.Stage()==(changed ? HarvestCommitStage::PublishDrops : HarvestCommitStage::WorldRemove),
                            "Wrong committed range");
                    if (!changed) Throws<std::overflow_error>([&]{ std::rethrow_if_nested(error); });
                    Throws<Rejected>([&]{ f.Step(); });
                }
                Require(!fail_next_allocation && f.session->Drops().empty() &&
                        f.world->IsHarvestTargetValid(*target)==(fault!=Fault::AfterRemove),"Fault changed target or pile");
                Throws<Rejected>([&]{ f.session->CommitFrame(*f.world,frame); });
            }
        }
    }

    void Falling(const World::BlockDefinition& definition) {
        for (const auto rate : {30,60,120}) {
            Fixture f(definition);
            f.world->TryEdit({World::EditOperation::Remove,{0,199,0}});
            f.world->TryEdit({World::EditOperation::Set,{0,186,0},5});
            f.world->TryEdit({World::EditOperation::Set,{0,182,0},5});
            f.Break();
            auto pile = [&]{ return f.session->Drops().at(0); };
            const auto initial = pile();
            f.Step(.00001);
            Require(pile().position==initial.position && !pile().grounded,"Zero-step fall");
            f.Step(.1);
            const auto moving = pile();
            Require(moving.position.y<initial.position.y && !moving.checked,"No fixed-step falling");
            f.session->Pause();
            f.session->Resume();
            f.Step(5);
            Require(pile().position==moving.position,"Caught up paused motion");
            for(int i=0;i<rate*2;++i) f.Step(1./rate);
            Require(pile().grounded && pile().checked && std::abs(pile().position.y-187.125f)<.002f,"Missed high platform");
            f.world->TryEdit({World::EditOperation::Remove,{0,186,0}});
            for(int i=0;i<rate;++i) f.Step(1./rate);
            Require(pile().grounded && pile().id==initial.id && std::abs(pile().position.y-183.125f)<.002f &&
                    pile().item==initial.item,"Lost or duplicated unsupported pile");
        }
        Fixture f(definition,{},rules,close_pose);
        f.Break();
        f.world->TryEdit({World::EditOperation::Set,origin,5});
        for (int i=0;i<8;++i) f.Step();
        Require(f.session->Drops().size()==1 && !f.session->Drops()[0].checked,"Collected through new block");
        f.world->TryEdit({World::EditOperation::Remove,origin});
        f.WaitForPickup();
        Require(f.session->Drops().empty() && f.session->ItemCount(f.session->PlayerEntity(),"oak_log")==1,
                "Unblocked pile did not reach nearby player");
    }

    void Sharing(const World::BlockDefinition& definition) {
        auto config = rules;
        config.npc_cells = 1;
        Fixture f(definition,{true,{{6,{"fruit",5}}}},config);
        const auto cutter=f.Add(1,{-.5f,200.9f,.5f},NpcKind::Human,{{"stone",32}});
        const auto first=f.Add(2,{1.5f,200.9f,.5f},NpcKind::Human,{{"fruit",10}});
        const auto second=f.Add(3,{.5f,200.9f,1.5f},NpcKind::Human,{{"fruit",4}});
        f.session->StartHarvest(cutter,origin);
        f.session->CommitFrame(*f.world,f.Ready(cutter));
        Require(f.session->Drops().size()==2 && f.session->InspectNpc(cutter).action.phase==ActionPhase::Succeeded &&
                f.session->InspectNpc(cutter).resources.front().resource_id=="stone","Full cutter lost stock or failed harvest");
        Detail::NpcDiagnosticsAdapter::RejectStoreOnce(*f.session,second);
        f.WaitForPickup();
        const auto partial = f.session->LastPickups();
        const auto rest = f.session->Drops();
        Require(partial.size()==1 && partial[0].actor==first && partial[0].item==ItemAmount{"fruit",2} &&
                rest.size()==2 && rest[1].id==partial[0].drop && rest[1].item.quantity==3 &&
                f.session->ItemCount(second,"fruit")==4,"Stale second store changed a share");
        f.Step();
        const auto final = f.session->LastPickups();
        Require(final.size()==1 && final[0].actor==second && final[0].item.quantity+partial[0].item.quantity==5 &&
                final[0].drop==partial[0].drop && final[0].frame!=partial[0].frame && final[0].session==partial[0].session &&
                f.session->ItemCount(first,"fruit")==12 && f.session->ItemCount(second,"fruit")==7,
                "Failed to collect the remainder exactly once");
        f.Step();
        Require(f.session->Drops().size()==1 && f.session->Drops()[0].item==ItemAmount{"oak_log",1} &&
                f.session->LastPickups().empty(),"Full inventory discarded log");
        Require(f.session->TransferInventory(f.session->VersionOf(cutter),Transfer::Take,
                std::array{ItemAmount{"stone",32}})==InventoryError::None,"Cannot release space");
        f.Step();
        Require(f.session->Drops().empty() && f.session->ItemCount(cutter,"oak_log")==1,"Space release ignored");

        Fixture contest(definition);
        const auto winner=contest.Add(1,{-.5f,200.9f,.5f},NpcKind::Human,{{"oak_log",3}});
        const auto loser=contest.Add(2,{1.5f,200.9f,.5f},NpcKind::Human,{{"oak_log",4}});
        contest.session->StartHarvest(winner,origin);
        contest.session->StartHarvest(loser,origin);
        contest.session->CommitFrame(*contest.world,contest.Ready(winner));
        contest.registry.GetComponent<Transform>(loser).position.x=1.25f;
        contest.WaitForPickup();
        Require(contest.session->InspectNpc(loser).action.phase==ActionPhase::Failed &&
                contest.session->InspectNpc(loser).resources[0].quantity==5 &&
                contest.session->InspectNpc(winner).resources[0].quantity==3 &&
                contest.session->LastPickups()[0].actor==loser,"Credited cutter instead of nearer collector");
    }

    void CapacityAndIdentity(const World::BlockDefinition& definition) {
        auto config = rules;
        config.initial_player.clear();
        config.initial_bindings.clear();
        config.columns = config.rows = 1;
        for (auto& item : config.items) if (item.id=="oak_log") item.stack_limit=2;
        Fixture f(definition,{true,{{6,{"stone",1}}}},config,close_pose);
        const auto player = f.session->PlayerEntity();
        const auto old = f.session->InspectInventory(player);
        f.Break();
        const auto published = f.session->Drops();
        f.WaitForPickup();
        Require(published.size()==2 && f.session->LastPickups().size()==1 &&
                f.session->LastPickups()[0].drop==published[0].id && f.session->Drops().size()==1 &&
                f.session->Drops()[0].id==published[1].id && f.session->ItemCount(player,"oak_log")==1 &&
                old.stock.totals.empty() && f.session->EditInventory(old.Version(),{})==InventoryError::Stale,
                "Last cell was spent twice or old snapshot changed");
        config.rows=4;
        config.initial_player={{"oak_log",2}};
        config.npc_cells=4;
        Fixture rotated(definition,{true,{{6,{"stick",1}}}},config,close_pose);
        rotated.Break();
        rotated.WaitForPickup();
        Require(rotated.session->InspectInventory(rotated.session->PlayerEntity()).player->stacks.back().rotated,
                "Pickup ignored rotatable space");
        config.rows=1;
        config.columns=8;
        config.initial_player={{"oak_log",6}};
        Fixture split(definition,{true,{{6,{"chest",1}}}},config,close_pose);
        const auto farther=split.Add(1,{2.25f,200.9f,.5f});
        const auto move = [&](int from, int to) {
            const auto v = split.session->VersionOf(split.session->PlayerEntity());
            Require(split.session->EditInventory(v,{EditKind::Move,{from,0},{to,0}})==InventoryError::None,
                    "Cannot prepare noncontiguous player cells");
        };
        move(2,6);
        move(1,4);
        split.Break();
        split.WaitForPickup();
        Require(split.session->InspectInventory(split.session->PlayerEntity()).stock.used==4 &&
                split.session->ItemCount(farther,"chest")==1 && split.session->InspectInventory(farther).stock.used==4 &&
                split.session->ItemCount(split.session->PlayerEntity(),"chest")==0,"NPC equivalent cells ignored");

        Fixture blocked(definition,{false},rules,close_pose);
        const auto zombie=blocked.Add(1,{.5f,200.9f,1.5f},NpcKind::Zombie);
        const auto behind=blocked.Add(2,{2.25f,200.9f,.5f});
        blocked.Break();
        blocked.world->TryEdit({World::EditOperation::Set,{1,200,0},5});
        for(int i=0;i<8;++i) blocked.Step();
        Require(blocked.session->Drops().size()==1 && blocked.session->Drops()[0].checked &&
                blocked.session->ItemCount(zombie,"oak_log")==0 && blocked.session->ItemCount(behind,"oak_log")==0,
                "Observer, zombie or occluded NPC collected");
        const auto frame=blocked.Advance();
        blocked.session->RemoveNpc(behind);
        blocked.world->TryEdit({World::EditOperation::Remove,{1,200,0}});
        blocked.session->CommitFrame(*blocked.world,frame);
        const auto replacement=blocked.Add(2,{2.25f,200.9f,.5f});
        blocked.session->Pause();
        blocked.session->Resume();
        blocked.Step(2);
        Require(blocked.session->Drops().size()==1 && blocked.session->LastPickups().empty(),"Zero-time pickup");
        blocked.Step();
        Require(replacement!=behind && blocked.session->Drops().empty() && blocked.session->LastPickups()[0].actor==replacement,
                "Pickup reused removed identity");

        Fixture tie(definition,{},rules,{{-.5f,200.9f,.5f},0,-55});
        tie.Add(2,{1.5f,200.9f,.5f});
        tie.Add(1,{.5f,200.9f,1.5f});
        tie.Break();
        tie.WaitForPickup();
        Require(tie.session->LastPickups()[0].actor==tie.session->PlayerEntity(),"Player tie key changed");
    }

    void BoundedBacklog(const World::BlockDefinition& definition) {
        DropSettings settings;
        settings.extras.assign(511,{6,{"oak_log",2}});
        auto config=rules;
        config.npc_cells=1;
        Fixture f(definition,settings,config);
        f.Add(1,{-.5f,200.9f,.5f},NpcKind::Human,{{"stone",32}});
        for(unsigned key=2;key<=33;++key) f.Add(key,{-5.5f,200.9f,-5.5f});
        f.Break();
        const auto measure=[&](const char* phase, int frames) {
            const auto start=std::chrono::steady_clock::now();
            Detail::DropMetrics total;
            for(int i=0;i<frames;++i) {
                f.Step(1./60);
                const auto m=Detail::NpcDiagnosticsAdapter::Metrics(*f.session);
                total.steps+=m.steps;
                total.candidates+=m.candidates;
                total.rays+=m.rays;
                total.capacities+=m.capacities;
                total.storage_bytes=m.storage_bytes;
            }
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/frames;
            std::cout<<"512 piles "<<phase<<" ms/frame="<<ms<<" steps="<<total.steps/frames
                     <<" candidates="<<total.candidates/frames<<" rays="<<total.rays/frames
                     <<" capacities="<<total.capacities/frames<<" reserved pile/record bytes="<<total.storage_bytes<<'\n';
            Require(f.session->Drops().size()==512 && total.candidates<=1024u*frames,"Unbounded scan or lost backlog");
            return total;
        };
        Require(measure("falling",8).steps>0,"No active physics in falling workload");
        for(int i=0;i<10;++i) f.Step(1./60);
        Require(measure("full",30).capacities==512*30,"Missing grounded capacity checks");
    }

    void AssemblyAndIsolation(const World::BlockDefinition& definition) {
        Fixture f(definition);
        const auto human = f.Add();
        const auto zombie = f.Add(2, {-.5f, 200.9f, .5f}, NpcKind::Zombie);
        Throws<Rejected>([&] { f.Add(1); });
        Throws<Rejected>([&] { f.session->StartHarvest(zombie, {0,200,0}); });
        const auto action = f.session->StartHarvest(human, {0,200,0});
        f.session->CancelAction(human, action);
        Require(f.session->InspectNpc(human).action.phase == ActionPhase::Cancelled, "Cancel did not terminate action");
        Require(f.session->InspectNpc(zombie).action.phase == ActionPhase::Idle, "Zombie action state leaked");
        auto old = f.session->InspectNpc(human);
        f.session->RemoveNpc(human);
        Throws<Rejected>([&] { f.session->InspectNpc(human); });
        const auto replacement = f.Add(1);
        Require(replacement != human && old.action.id == action, "Old identity or snapshot was reused");
        Throws<Rejected>([&] { f.session->CancelAction(replacement, action); });
    }
    void TimingAndPause(const World::BlockDefinition& definition) {
        Fixture f(definition);
        const auto human = f.Add();
        f.session->StartHarvest(human, {0,200,0});
        for (unsigned i=0; i<10 && f.session->InspectNpc(human).action.phase==ActionPhase::Moving; ++i) f.Step();
        Require(f.session->InspectNpc(human).action.phase==ActionPhase::Harvesting, "No legal harvest stage");
        const auto before = f.session->InspectNpc(human);
        auto frame = f.Advance(.00001);
        Require(frame.statistics.physical_steps == 0, "Timing fixture expected zero physical steps");
        const auto elapsed = f.session->InspectNpc(human).action.elapsed_seconds;
        Require(std::abs(elapsed-before.action.elapsed_seconds-frame.statistics.rule_seconds)<1e-9, "Zero-step harvest clock mismatch");
        f.session->CommitFrame(*f.world, frame);
        frame = f.Advance(.3);
        Require(std::abs(f.session->InspectNpc(human).action.elapsed_seconds-elapsed-frame.statistics.rule_seconds)<1e-9,
                "Long frame used raw time or physical-step time");
        f.session->CommitFrame(*f.world, frame);
        const auto paused = f.session->InspectNpc(human).action.elapsed_seconds;
        f.session->Pause();
        f.session->Resume();
        f.Step(5);
        Require(f.session->InspectNpc(human).action.elapsed_seconds==paused, "Resume caught up paused time");
        const auto id=f.session->InspectNpc(human).action.id;
        f.session->CancelAction(human,id);
        f.session->StartHarvest(human,{0,200,0});
        Require(f.session->InspectNpc(human).action.elapsed_seconds==0, "New action inherited progress");
    }
    void OrderedContest(const World::BlockDefinition& definition) {
        for (bool reverse : {false, true}) {
            Fixture f(definition);
            ECS::EntityId first, second;
            if (reverse) { second=f.Add(2); first=f.Add(1); }
            else { first=f.Add(1); second=f.Add(2); }
            f.session->StartHarvest(second,{0,200,0});
            f.session->StartHarvest(first,{0,200,0});
            const auto inventory = f.session->InspectInventory(first);
            const auto frame=f.Ready(first);
            f.session->CommitFrame(*f.world,frame);
            const auto winner=f.session->InspectNpc(first);
            const auto loser=f.session->InspectNpc(second);
            Require(winner.action.phase==ActionPhase::Succeeded && winner.resources.empty() &&
                    f.session->InspectInventory(first)==inventory && f.session->Drops().size()==1 &&
                    f.session->Drops()[0].item==ItemAmount{"oak_log",1}, "Expected exactly one uncredited pile");
            Require(loser.action.phase==ActionPhase::Failed && loser.resources.empty(), "Loser received resources");
            Throws<Rejected>([&] { f.session->CommitFrame(*f.world,frame); });
            f.WaitForPickup();
            Require(f.session->LastPickups().front().actor==first, "Tied collectors did not use scene key");
            for (unsigned i=0;i<4;++i) f.Step();
            Require(f.session->InspectNpc(first).resources[0].quantity==1, "Repeated advance credited a terminal action");
            Require(f.session->ItemCount(first,"oak_log")==1 && f.session->InspectInventory(second).stock.totals.empty() &&
                    f.session->Drops().empty(), "Inventory does not match collected pile");
        }
    }
    void TargetReplacementAndRemoval(const World::BlockDefinition& definition) {
        Fixture f(definition);
        const auto human=f.Add();
        f.session->StartHarvest(human,{0,200,0});
        const auto frame=f.Ready(human);
        f.world->TryEdit({World::EditOperation::Remove,{0,200,0}});
        f.world->TryEdit({World::EditOperation::Set,{0,200,0},6});
        f.session->CommitFrame(*f.world,frame);
        Require(f.session->InspectNpc(human).resources.empty() && f.world->QueryBlock({0,200,0}).block.block_id==6,
                "Old action consumed a replacement block");
        f.session->StartHarvest(human,{0,200,0});
        const auto ready=f.Ready(human);
        f.session->RemoveNpc(human);
        // Batch owner remains valid, but the removed entity has no eligible action.
        f.session->CommitFrame(*f.world,ready);
        Require(f.world->QueryBlock({0,200,0}).block.block_id==6, "Removed NPC still consumed target");
    }
    void DropPreparation(const World::BlockDefinition& definition) {
        Fixture f(definition);
        const auto first=f.Add(1), second=f.Add(2);
        Detail::NpcDiagnosticsAdapter::Inject(*f.session,Detail::DropFault::Overflow);
        f.session->StartHarvest(first,{0,200,0});
        f.session->StartHarvest(second,{0,200,0});
        auto frame=f.Ready(first);
        f.session->CommitFrame(*f.world,frame);
        Require(f.session->InspectNpc(first).action.failure==ActionFailure::DropOverflow, "Counter overflow was not rejected");
        Require(f.session->InspectNpc(second).action.phase==ActionPhase::Succeeded, "Recoverable failure blocked later contender");
        Fixture allocation(definition);
        const auto actor=allocation.Add();
        allocation.session->StartHarvest(actor,{0,200,0});
        frame=allocation.Ready(actor);
        fail_next_allocation=true;
        allocation.session->CommitFrame(*allocation.world,frame);
        Require(!fail_next_allocation, "Preparation allocation fault was not reached");
        Require(allocation.session->InspectNpc(actor).action.failure==ActionFailure::DropPreparation &&
                allocation.world->QueryBlock({0,200,0}).block.block_id==6, "Allocation failure consumed the block");
    }
    void PostRemovalFailure(const World::BlockDefinition& definition) {
        Fixture f(definition);
        const auto human=f.Add();
        f.session->StartHarvest(human,{0,200,0});
        const auto frame=f.Ready(human);
        Detail::NpcDiagnosticsAdapter::Inject(*f.session,Detail::DropFault::AfterRemove);
        try { f.session->CommitFrame(*f.world,frame); throw std::runtime_error("Missing commit fault"); }
        catch (const HarvestCommitFailed& failure) {
            Require(failure.Stage()==HarvestCommitStage::PublishDrops && failure.WorldChanged() && !failure.DropsPublished(),
                    "Partial commit facts are incorrect");
        }
        Require(f.session->State()==SessionState::Failed && f.world->QueryBlock({0,200,0}).block.block_id==1,
                "Post-removal fault did not stop session or incorrectly restored target");
        Throws<Rejected>([&] { f.Advance(); });
    }
    void PlayerPriority(const World::BlockDefinition& definition, bool reject_player) {
        Fixture f(definition);
        const auto human=f.Add();
        f.Step(); // Establish ground contact before both actors begin.
        f.session->StartHarvest(human,origin);
        for (unsigned frame=0;frame<30;++frame) {
            AdvanceInput intent;
            intent.remove = true;
            const auto result=f.session->Advance(.1,intent);
            const auto action=f.session->InspectNpc(human).action;
            Require(result.break_progress && std::abs(*result.break_progress -
                    action.elapsed_seconds/action.duration_seconds)<1e-8, "Player/NPC clock mismatch");
            if (result.edit && reject_player)
                Detail::NpcDiagnosticsAdapter::Inject(*f.session,Detail::DropFault::RejectRemoval);
            f.session->CommitFrame(*f.world,result);
            if (result.edit) {
                Require(action.phase==ActionPhase::Ready, "NPC was not ready with player");
                const auto npc=f.session->InspectNpc(human);
                Require(npc.action.phase==(reject_player ? ActionPhase::Succeeded : ActionPhase::Failed) &&
                        f.session->LastPlayerFailure()==(reject_player ? ActionFailure::WorldRejected : ActionFailure::None) &&
                        npc.resources.empty() && f.session->Drops().size()==1 && f.session->LastPickups().empty(),
                        "Player priority, rejection or same-frame isolation failed");
                return;
            }
        }
        throw std::runtime_error("Player priority fixture did not finish");
    }
    void RealMovementAndBlockage(const World::BlockDefinition& definition) {
        Fixture moving(definition);
        const auto human=moving.Add(1,{-3.5f,200.9f,.5f});
        moving.session->StartHarvest(human,{0,200,0});
        moving.Step();
        const auto early=moving.session->InspectNpc(human);
        Require(early.position.x>-3.5f && early.position.x<-.5f, "NPC did not move by physical substeps");
        const auto frame=moving.Ready(human);
        moving.session->CommitFrame(*moving.world,frame);
        Require(moving.session->InspectNpc(human).action.phase==ActionPhase::Succeeded,"Real movement did not reach harvest");
        Fixture blocked(definition);
        for(int z=-6;z<=6;++z) for(int y=200;y<203;++y) blocked.world->TryEdit({World::EditOperation::Set,{-2,y,z},5});
        const auto actor=blocked.Add(1,{-3.5f,200.9f,.5f});
        blocked.session->StartHarvest(actor,{0,200,0});
        for(unsigned i=0;i<70 && blocked.session->InspectNpc(actor).action.phase!=ActionPhase::Failed;++i) blocked.Step();
        Require(blocked.session->InspectNpc(actor).action.failure==ActionFailure::Blocked,"Terrain obstruction did not terminate movement");
    }
    void OwnedDisplayFacts(const World::BlockDefinition& definition) {
        Fixture f(definition);
        const auto human = f.Add(1, {-3.5f, 200.9f, .5f});
        const auto action = f.session->StartHarvest(human, {0, 200, 0});
        const auto initial = f.session->NpcDisplays().front();
        Require(initial.session_id != 0 && initial.advance_id == 0 && initial.action.id == action &&
                initial.horizontal_distance == 0 && initial.resources.empty(), "Initial display facts invalid");
        f.Step();
        const auto moving = f.session->NpcDisplays().front();
        const auto repeated = f.session->NpcDisplays().front();
        Require(moving.session_id == initial.session_id && moving.advance_id > initial.advance_id &&
                moving.horizontal_distance > 0 && moving.horizontal_distance == repeated.horizontal_distance &&
                moving.action.elapsed_seconds == repeated.action.elapsed_seconds,
                "Display reads consumed motion or changed action facts");
        f.session->Pause();
        const auto paused = f.session->NpcDisplays().front();
        Require(paused.advance_id == moving.advance_id && paused.position == moving.position &&
                paused.horizontal_distance == moving.horizontal_distance, "Pause changed pose facts");
        f.session->Resume();
        f.Step(5);
        Require(f.session->NpcDisplays().front().horizontal_distance == moving.horizontal_distance,
                "Resume caught up paused movement");
        const auto frame = f.Ready(human);
        auto ready = f.session->NpcDisplays().front();
        Require(ready.advance_id == frame.frame_id && ready.session_id == frame.frame_owner &&
                ready.action.phase == ActionPhase::Ready && ready.resources.empty(),
                "Ready display claimed credit before commit");
        f.session->CommitFrame(*f.world, frame);
        Require(f.session->NpcDisplays().front().resources.empty(),"Display credited uncollected products");
        f.WaitForPickup();
        const auto completed = f.session->NpcDisplays().front();
        Require(completed.action.phase == ActionPhase::Succeeded && completed.resources.size() == 1 &&
                completed.resources.front().quantity == 1 && ready.resources.empty() &&
                ready.action.phase == ActionPhase::Ready, "Display result was aliased or not committed");
        ready.resources.push_back({"fake", 999});
        f.Step();
        const auto idle = f.session->NpcDisplays().front();
        Require(idle.horizontal_distance == completed.horizontal_distance && idle.resources.front().quantity == 1 &&
                idle.resources.size() == 1, "Display copy mutated production state or idle motion");
        Fixture next(definition);
        next.Add();
        Require(next.session->NpcDisplays().front().session_id != initial.session_id,
                "Fresh run reused display session identity");
    }
    void WorkPositionIsRevalidatedAtCommit(const World::BlockDefinition& definition) {
        for (bool remove_support : {true, false}) {
            Fixture f(definition);
            const auto human = f.Add();
            f.session->StartHarvest(human, {0, 200, 0});
            const auto frame = f.Ready(human);
            // A player edit is allowed after physics, before NPC commit. The
            // cached grounded flag must not authorize work against changed terrain.
            if (remove_support) f.world->TryEdit({World::EditOperation::Remove, {-1, 199, 0}});
            else f.world->TryEdit({World::EditOperation::Set, {-1, 200, 0}, 5});
            f.session->CommitFrame(*f.world, frame);
            const auto result = f.session->InspectNpc(human);
            Require(result.action.phase == ActionPhase::Failed && result.action.failure == ActionFailure::Interrupted,
                    "Commit trusted a stale grounded or clear-space fact");
            Require(result.resources.empty() && f.world->QueryBlock({0, 200, 0}).block.block_id == 6,
                    "Invalid work position consumed target or credited resources");
        }
    }
}

void* operator new(std::size_t size) {
    if (fail_next_allocation) { fail_next_allocation=false; throw std::bad_alloc(); }
    if (void* value=std::malloc(size ? size : 1)) return value;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* value) noexcept { std::free(value); }
void operator delete[](void* value) noexcept { std::free(value); }
void operator delete(void* value,std::size_t) noexcept { std::free(value); }
void operator delete[](void* value,std::size_t) noexcept { std::free(value); }

int main(int argc,char** argv) {
    try {
        Require(argc==2,"Expected block definition path");
        const auto configs = std::filesystem::path(argv[1]).parent_path();
        rules = InventoryConfig::FromDocuments(Data::LoadYamlFile(configs / "inventory.yaml"),
                                                Data::LoadYamlFile(configs / "items.yaml"));
        std::ifstream file(argv[1],std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(file)),{});
        shipped = {{"items.yaml", Data::LoadYamlFile(configs / "content/items.yaml")},
                   {"blocks.yaml", Data::LoadYamlFile(configs / "content/blocks.yaml")}};
        const auto definition=World::BlockDefinition::FromConfig(text);
        SharedBreaking(definition);
        PoolSelection(definition,text);
        LeafDrops(definition);
        LogRoundTrip(definition);
        DefaultMaterialDrops(definition);
        DropAssembly(definition);
        ExplicitPlacement(definition, configs);
        BuildingAndPickup(definition);
        CommitFaults(definition);
        Falling(definition);
        Sharing(definition);
        CapacityAndIdentity(definition);
        BoundedBacklog(definition);
        AssemblyAndIsolation(definition);
        TimingAndPause(definition);
        OrderedContest(definition);
        TargetReplacementAndRemoval(definition);
        DropPreparation(definition);
        PostRemovalFailure(definition);
        PlayerPriority(definition,false);
        PlayerPriority(definition,true);
        RealMovementAndBlockage(definition);
        WorkPositionIsRevalidatedAtCommit(definition);
        OwnedDisplayFacts(definition);
        std::cout<<"NPC and drop contracts passed\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"NPC action contracts failed: "<<error.what()<<'\n';
        return 1;
    }
}
