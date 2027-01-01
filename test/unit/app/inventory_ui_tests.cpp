// SPDX-License-Identifier: Apache-2.0
#include "inventory_ui.h"
#include <symocraft/simulation/component.h>
#include <fstream>
#include <filesystem>
#include <symocraft/foundation/document_io.h>
#include <iostream>

namespace {
    using namespace SymoCraft;
    using namespace Simulation;
    using namespace Application::Detail;
    void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
    PointerEvent Press(Key key) { return {0,0,0,InputKind::KeyPress,0,0,false,key}; }
    PointerEvent Button(InputKind kind, Box box) { return {0,0,0,kind,box.x+4,box.y+4}; }
    void Test(World::VoxelWorld& world, InventoryConfig config) {
        ECS::Registry registry;
        registry.RegisterComponent<Transform>("Transform");
        registry.RegisterComponent<PhysicsStepOrder>("PhysicsStepOrder");
        registry.RegisterComponent<Physics::RigidBody>("RigidBody");
        registry.RegisterComponent<Physics::HitBox>("HitBox");
        registry.RegisterComponent<Character::CharacterComponent>("Character");
        registry.RegisterComponent<Character::PlayerComponent>("Player");
        config.initial_player = {{"stone",6}};
        config.initial_bindings = {"stone"};
        for (int x=-2;x<=1;++x) world.TryEdit({World::EditOperation::Set,{x,199,0},5});
        auto session = SimulationSession::Create(registry,world,{{-1.f,200.9f,.5f},0,-35},config,DropSettings{});
        const auto mine = [&] {
            world.TryEdit({World::EditOperation::Set,{0,200,0},5});
            AdvanceInput intent;
            intent.remove = true;
            const auto frame = session->Advance(.1,intent);
            Require(frame.edit && frame.requires_commit,"No real player removal");
            session->CommitFrame(world,frame);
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
}
int main(int argc, char** argv) {
    try {
        Require(argc==2,"Block configuration path missing");
        std::ifstream file(argv[1],std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)),{});
        const auto definition = SymoCraft::World::BlockDefinition::FromConfig(text);
        auto world = SymoCraft::World::VoxelWorld::Create(definition,{424242,2,false},nullptr,true);
        const auto configs = std::filesystem::path(argv[1]).parent_path();
        Test(*world, SymoCraft::Simulation::InventoryConfig::FromDocuments(
            SymoCraft::Data::LoadYamlFile(configs / "inventory.yaml"), SymoCraft::Data::LoadYamlFile(configs / "items.yaml")));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
