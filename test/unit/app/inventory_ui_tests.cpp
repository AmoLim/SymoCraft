// SPDX-License-Identifier: Apache-2.0
#include "inventory_ui.h"
#include <symocraft/simulation/component.h>
#include <fstream>
#include <iostream>

namespace {
    using namespace SymoCraft;
    using namespace Simulation;
    using namespace Application::Detail;
    void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
    PointerEvent Press(Key key) { return {0,0,0,InputKind::KeyPress,0,0,false,key}; }
    PointerEvent Button(InputKind kind, Box box) { return {0,0,0,kind,box.x+4,box.y+4}; }
    void Test(World::VoxelWorld& world) {
        ECS::Registry registry;
        registry.RegisterComponent<Transform>("Transform");
        registry.RegisterComponent<PhysicsStepOrder>("PhysicsStepOrder");
        registry.RegisterComponent<Physics::RigidBody>("RigidBody");
        registry.RegisterComponent<Physics::HitBox>("HitBox");
        registry.RegisterComponent<Character::CharacterComponent>("Character");
        registry.RegisterComponent<Character::PlayerComponent>("Player");
        InventoryConfig config;
        config.items = {{"seed",1,1,8},{"fruit"}};
        config.initial_player = {{"seed",6}};
        auto session = SimulationSession::Create(registry,world,{},config);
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
        const ItemAmount fruit{"fruit",1};
        Require(session->TransferInventory(old.Version(),Transfer::Store,{&fruit,1})==InventoryError::None,
                "Concurrent test setup failed");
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
    }
}
int main(int argc, char** argv) {
    try {
        Require(argc==2,"Block configuration path missing");
        std::ifstream file(argv[1],std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)),{});
        const auto definition = SymoCraft::World::BlockDefinition::FromConfig(text);
        auto world = SymoCraft::World::VoxelWorld::Create(definition,{424242,2,false},nullptr,true);
        Test(*world);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
