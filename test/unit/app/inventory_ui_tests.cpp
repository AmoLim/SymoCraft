// SPDX-License-Identifier: Apache-2.0
#include "inventory_ui.h"
#include <symocraft/simulation/component.h>
#include <array>
#include <fstream>
#include <filesystem>
#include <symocraft/foundation/document_io.h>
#include <iostream>
#include <span>

namespace {
    using namespace SymoCraft;
    using namespace Simulation;
    using namespace Application::Detail;
    void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
    PointerEvent Press(Key key) { return {0,0,0,InputKind::KeyPress,0,0,false,key}; }
    PointerEvent Button(InputKind kind, Box box, bool right=false) { return {0,0,0,kind,box.x+4,box.y+4,right}; }
    void Register(ECS::Registry& registry) {
        registry.RegisterComponent<Transform>("Transform");
        registry.RegisterComponent<PhysicsStepOrder>("PhysicsStepOrder");
        registry.RegisterComponent<Physics::RigidBody>("RigidBody");
        registry.RegisterComponent<Physics::HitBox>("HitBox");
        registry.RegisterComponent<Character::CharacterComponent>("Character");
        registry.RegisterComponent<Character::PlayerComponent>("Player");
    }
    void Test(World::VoxelWorld& world, InventoryConfig config, std::span<const ContentDocument> content) {
        ECS::Registry registry;
        Register(registry);
        config.initial_player = {{"stone",6}};
        config.initial_bindings = {"stone"};
        for (int x=-2;x<=1;++x) world.TryEdit({World::EditOperation::Set,{x,199,0},5});
        auto session = SimulationSession::Create(registry,world,{{-1.f,200.9f,.5f},0,-35},config,DropSettings{},content);
        const auto mine = [&] {
            world.TryEdit({World::EditOperation::Set,{0,200,0},5});
            AdvanceInput intent;
            intent.remove = true;
            for (int i=0; i<40; ++i) {
                const auto frame = session->Advance(.1,intent);
                if (frame.requires_commit) session->CommitFrame(world,frame);
                if (!frame.edit) continue;
                Require(i>0 && frame.requires_commit && frame.break_progress==1 &&
                        frame.edit->operation==World::EditOperation::Remove, "Expected a timed player removal");
                return;
            }
            throw std::runtime_error("No real player removal");
        };
        const auto collect = [&] {
            for (int i=0; i<10 && !session->Drops().empty(); ++i) {
                AdvanceInput intent;
                intent.allow_interaction = false;
                const auto frame = session->Advance(.1,intent);
                session->CommitFrame(world,frame);
            }
            Require(session->Drops().empty() && session->LastPickups().size()==1,"Pickup did not settle");
        };
        mine();
        const auto player = session->PlayerEntity();
        InventoryUi ui;
        InputFrame input;
        const auto route = [&](std::initializer_list<PointerEvent> events) {
            input.pointer_events = events;
            return ui.Route(*session,input,1024,768);
        };
        const auto read = [&] { return session->InspectInventory(player); };
        const auto redraw = [&] { return ui.Redraw(*session,1024,768).has_value(); };
        const auto toggle = Press(Key::I);
        const PointerEvent half{0,0,.5,InputKind::Wheel};
        route({half,toggle});
        const InventoryLayout layout(1024,768,*read().player);
        const auto start = Button(InputKind::Press,layout.Cells({0,0}));
        const auto drop = Button(InputKind::Release,layout.Cells({1,0}));
        Require(ui.View().open && redraw() && !redraw(),"Unchanged UI uploaded twice");
        const auto old = read();
        route({start});
        collect();
        Require(redraw() && ui.View().open && ui.View().inventory.stock.Count("stone")==7 &&
                ui.View().inventory.player->bindings[0]=="stone" && old.stock.Count("stone")==6,
                "Open inventory or bound hotbar missed pickup");
        const auto newer = read();
        route({drop});
        Require(read()==newer && ui.View().feedback==InventoryError::Stale,"A stale preview replaced its target");
        route({start,Button(InputKind::Release,{-100,-100,1,1})});
        Require(!ui.View().drag && read()==newer,"Release outside the panel changed inventory");
        input.left_button = input.right_button = true;
        const auto closed = route({start,Press(Key::Escape)});
        Require(!ui.View().open && !closed.close_window && closed.suppress_world && !ui.View().drag,"Escape leaked");
        input.held[static_cast<size_t>(Key::Escape)] = true;
        const auto held = route({half});
        Require(held.block_left && held.block_right && !held.close_window && read()==newer,"Held buttons or scroll leaked");
        input.Clear();
        route({});
        input.left_button = input.right_button = true;
        const auto again = route({});
        Require(!again.block_left && !again.block_right,"New click blocked after release");
        input.Clear();
        route({half});
        Require(read().player->selected==2 && read().player->bindings[2].empty(),"Empty hotbar slot skipped");
        route({Press(Key::Digit1),half});
        ui.ResetGestures();
        route({half});
        Require(read().player->selected==0,"Fractional wheel survived focus loss");
        Require(route({Press(Key::Escape)}).close_window,"Second Escape ignored");
        Require(session->TransferInventory(read().Version(),Transfer::Take,std::array{ItemAmount{"stone",7}})==InventoryError::None,
                "Cannot exhaust hotbar item");
        Require(read().player->bindings[0].empty(),"Empty item kept binding");
        mine();
        collect();
        Require(redraw() && ui.View().inventory.stock.Count("stone")==1 &&
                ui.View().inventory.player->bindings[0].empty(),"Pickup restored cleared binding");
    }

    void Gestures(World::VoxelWorld& world, InventoryConfig config) {
        ECS::Registry registry;
        Register(registry);
        for (auto& item : config.items) if (item.id == "stone") item.block_placer.reset();
        config.items.push_back({"stone_kit"});
        config.items.back().block_placer = BlockPlacer{"stone"};
        config.initial_player = {{"chest",1},{"furnace",1},{"stick",4},{"oak_planks",8},
                                 {"birch_planks",2},{"fruit",1},{"belt",1},{"stone",1},{"stone_kit",1}};
        config.initial_bindings = {"fruit","birch_planks","oak_planks"};
        const PlayerPose pose{{.5f,200.9f,.5f},0,0};
        auto session = SimulationSession::Create(registry,world,pose,config);
        const auto owner = session->PlayerEntity();
        const auto& rules = session->InventoryRules();
        const auto read = [&]{ return session->InspectInventory(owner); };
        InventoryUi ui;
        InputFrame input;
        const auto route = [&](std::initializer_list<PointerEvent> events) {
            input.pointer_events = events;
            return ui.Route(*session,input,1024,768);
        };
        const auto redraw = [&]{ return ui.Redraw(*session,1024,768).has_value(); };
        const auto toggle = Press(Key::I);
        const PointerEvent half{0,0,-.5,InputKind::Wheel};
        for (const auto seconds : {0.,.1}) {
            route({Press(Key::Digit1),{0,0,1,InputKind::Wheel},Press(Key::Digit5),half});
            Require(read().player->selected==2, "Wheel order or locked digit");
            route({half});
            Require(read().player->selected==0, "Wheel fraction");
            route({Press(Key::Digit2),Press(Key::Digit3),Press(Key::Q),Press(Key::E)});
            AdvanceInput stationary;
            stationary.player.sensor = true;
            session->Advance(seconds,stationary);
            Require(read().player->selected==2, "Repeated selection across physics steps");
        }
        const auto before = read();
        const InventoryLayout l(1024,768,*before.player);
        const auto a = l.hotbar[0], b = l.hotbar[1], c = l.hotbar[2];
        const auto down = [](Box box,bool right=false){ return Button(InputKind::Press,box,right); };
        const auto up = [](Box box,bool right=false){ return Button(InputKind::Release,box,right); };
        const auto hover = [](Box box){ return Button(InputKind::Motion,box); };
        const auto at = [&](std::string_view id) {
            for (const auto& s : ui.View().inventory.player->stacks) if (s.item.id==id) return s.cell;
            throw std::runtime_error("Missing fixture item");
        };
        route({toggle,down(a),hover(b)});
        Require(redraw() && ui.View().drag->binding==0 && ui.View().preview==InventoryError::None &&
                read()==before && !DescribeItem(l,ui.View(),rules), "Swap preview was committed");
        route({up(l.grid),down(a,true),up(b,true),down(c),up(c)});
        Require(read()==before && !ui.View().drag, "Cancelled gesture changed binding");
        const auto routed = route({down(a),up(b),down(b,true),up(b,true)});
        const auto swapped = read();
        Require(routed.suppress_world && swapped.stock.revision==before.stock.revision+2 &&
                swapped.player->bindings[0]=="birch_planks" && swapped.player->bindings[1].empty() &&
                swapped.player->bindings[2]=="oak_planks" && swapped.player->selected==2 &&
                swapped.stock.totals==before.stock.totals, "Ordered swap and unbind");
        route({down(c,true)});
        input.right_button = true;
        Require(route({toggle}).suppress_world && route({}).block_right, "Unbind leaked through close");
        input.right_button = false;
        route({up(c,true),toggle,down(c)});
        ui.ResetGestures();
        route({up(b)});
        Require(read()==swapped && !ui.View().drag, "Focus recovery committed an old swap");

        const auto oakCell = at("oak_planks");
        const auto oak = l.Cells(oakCell);
        const auto corner = l.Cells({7,3});
        route({down(oak,true),{0,0,-1,InputKind::Wheel},hover(corner)});
        Require(redraw() && ui.View().candidate.operation==InventoryPreview::Operation::Split &&
                ui.View().drag->count==3, "Split preview");
        route({up(corner,true)});
        const auto checkName = [&](Box box, std::string_view name) {
            route({hover(box)});
            const auto tip = DescribeItem(l,ui.View(),rules);
            Require(tip && tip->name==name && tip->scale>0 && tip->bounds.h<l.step &&
                    tip->bounds.x>=0 && tip->bounds.y>=0 && tip->bounds.x+tip->bounds.w<=1024 &&
                    tip->bounds.y+tip->bounds.h<=box.y,
                    "Wrong item name or tooltip bounds");
            return tip->bounds;
        };
        const auto oakCount = [&](Cell cell) {
            const auto* stack = StackAt(rules,*ui.View().inventory.player,cell);
            return stack && stack->item.id=="oak_planks" ? stack->item.quantity : 0;
        };
        Require(oakCount({7,3})==3 && oakCount(oakCell)==5 &&
                ui.View().inventory.stock.Count("oak_planks")==8, "Split quantities");
        const auto width = checkName(corner,"OAK PLANKS").w;
        Require(checkName(oak,"OAK PLANKS").w==width && checkName(c,"OAK PLANKS").w==width,
                "Stack and hotbar labels differ");
        Require(checkName(a,"BIRCH PLANKS").w>width, "Tooltip did not fit the longer name");
        checkName(l.Cells(at("stone_kit")),"STONE KIT");
        checkName(l.Cells(at("stone")),"STONE");
        checkName(l.Cells(at("chest")),"CHEST");
        Require(checkName(l.Cells(at("fruit")),"FRUIT").w<width, "Short tooltip retained extra space");
        route({hover(b)});
        Require(!DescribeItem(l,ui.View(),rules), "Empty slot retained tooltip");

        const auto chest = at("chest"), furnace = at("furnace");
        const auto to = l.Cells({furnace.x+1,furnace.y+1});
        route({down(l.Cells(chest)),hover(to)});
        Require(redraw() && ui.View().preview==InventoryError::None &&
                ui.View().candidate.primary==InventoryFootprint{furnace,2,2,false} &&
                ui.View().candidate.displaced==InventoryFootprint{chest,2,2,false} &&
                ui.View().candidate.item.id=="chest" && ui.View().candidate.other.id=="furnace",
                "Swap did not snap to origin");
        route({up(to)});
        Require(at("chest")==furnace && at("furnace")==chest, "Swap disagrees with preview");
        const auto original = read();
        route({down(corner),hover(to)});
        Require(redraw() && ui.View().preview==InventoryError::NoSpace &&
                ui.View().candidate.displaced==InventoryFootprint{{7,3},2,2,false}, "One-sided fit accepted");
        route({up(to)});
        Require(read()==original, "Invalid swap changed inventory");
        route({down(corner),hover(oak)});
        Require(redraw() && ui.View().candidate.operation==InventoryPreview::Operation::Merge &&
                ui.View().candidate.item==ItemAmount{"oak_planks",8} &&
                ui.View().candidate.primary->cell==at("oak_planks"), "Merge preview");
        route({up(oak)});
        checkName(oak,"OAK PLANKS");
        Require(oakCount(oakCell)==8 && !oakCount({7,3}), "Merge quantity");
        const auto stick = at("stick");
        checkName(l.Cells(stick),"STICK");
        route({down(l.Cells({stick.x+1,stick.y})),Press(Key::R),hover(corner)});
        Require(redraw() && ui.View().candidate.primary==InventoryFootprint{{7,2},1,2,true} &&
                ui.View().preview==InventoryError::None, "Lost grab offset during rotation");
        Require(!DescribeItem(l,ui.View(),rules), "Tooltip during drag");
        route({up(corner)});
        const auto top = checkName(l.Cells({7,2}),"STICK");
        const auto bottom = checkName(corner,"STICK");
        Require(top.x==bottom.x && top.y==bottom.y, "Tooltip moved within a rotated stack");
        route({down(corner),hover(l.Cells({2,3}))});
        Require(redraw() && ui.View().candidate.primary && ui.Redraw(*session,640,480) &&
                !ui.View().candidate.primary && ui.View().hover.region==Region::Outside, "Resize retained old preview");
        route({up({-50,-50,1,1}),down(l.Cells(at("belt"))),up(l.gear[1])});
        const InventoryLayout expanded(1024,768,*read().player);
        route({hover(expanded.gear[1])});
        const auto gear = DescribeItem(expanded,ui.View(),rules);
        Require(gear && gear->name=="BELT" && gear->bounds.h<expanded.step, "Equipment tooltip");
        route({toggle});
        Require(!DescribeItem(expanded,ui.View(),rules), "Closed inventory retained tooltip");
        route({toggle,hover(expanded.gear[1])});
        Require(DescribeItem(expanded,ui.View(),rules).has_value(), "No tooltip after reopening");
        ui.ResetGestures();
        Require(!DescribeItem(expanded,ui.View(),rules), "Focus loss retained tooltip");
        route({down(expanded.hotbar[0])});
        const auto stock = read();
        Require(session->TransferInventory(stock.Version(),Transfer::Store,std::array{ItemAmount{"fruit",1}})==InventoryError::None,
                "Cannot change gesture version");
        route({up(expanded.hotbar[2])});
        Require(read().player->bindings==stock.player->bindings && ui.View().feedback==InventoryError::Stale,
                "Stale hotbar request replayed");
        route({down(expanded.hotbar[0])});
        ECS::Registry fresh;
        Register(fresh);
        auto replacement = SimulationSession::Create(fresh,world,pose,config);
        input.pointer_events = {up(b)};
        ui.Route(*replacement,input,1024,768);
        Require(!ui.View().open && !ui.View().drag && ui.View().inventory.actor==replacement->PlayerEntity() &&
                ui.View().inventory.player->bindings==config.initial_bindings, "Session replacement retained gestures");
    }
}
int main(int argc, char** argv) {
    try {
        Require(argc==2,"Block configuration path missing");
        std::ifstream file(argv[1],std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)),{});
        const auto definition = SymoCraft::World::BlockDefinition::FromConfig(text);
        auto world = SymoCraft::World::VoxelWorld::Create(definition,{424242,2,false},nullptr,true);
        const auto configs = std::filesystem::path(argv[1]).parent_path();
        const auto config = SymoCraft::Simulation::InventoryConfig::FromDocuments(
            SymoCraft::Data::LoadYamlFile(configs / "inventory.yaml"), SymoCraft::Data::LoadYamlFile(configs / "items.yaml"));
        const std::array content{
            SymoCraft::Simulation::ContentDocument{"items.yaml", SymoCraft::Data::LoadYamlFile(configs / "content/items.yaml")},
            SymoCraft::Simulation::ContentDocument{"blocks.yaml", SymoCraft::Data::LoadYamlFile(configs / "content/blocks.yaml")}};
        Test(*world,config,content);
        Gestures(*world,config);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
