// SPDX-License-Identifier: Apache-2.0
#include <symocraft/simulation/session.h>
#include <symocraft/simulation/component.h>
#include <symocraft/foundation/document_io.h>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
    using namespace SymoCraft;
    using namespace Simulation;
    using Error = InventoryError;
    constexpr auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    void Check(bool condition, int line) {
        if (!condition) throw std::runtime_error("Inventory check failed at line " + std::to_string(line));
    }
#define CHECK(...) Check((__VA_ARGS__), __LINE__)
    template<class Call> void Rejects(Call call) {
        try { call(); } catch (const Rejected&) { return; }
        throw std::runtime_error("Expected rejection");
    }
    InventoryConfig Config() {
        return {2, 1, 3, 2, {{"seed", 1, 1, 4}, {"box", 2, 2}, {"board", 2, 1, 4, true}, {"fruit"}}};
    }
    struct Fixture {
        ECS::Registry registry;
        std::unique_ptr<SimulationSession> session;
        ECS::EntityId player;
        Fixture(World::VoxelWorld& world, InventoryConfig config, std::span<const ContentDocument> docs = {}) {
            registry.RegisterComponent<Transform>("Transform");
            registry.RegisterComponent<PhysicsStepOrder>("PhysicsStepOrder");
            registry.RegisterComponent<Physics::RigidBody>("RigidBody");
            registry.RegisterComponent<Physics::HitBox>("HitBox");
            registry.RegisterComponent<Character::CharacterComponent>("Character");
            registry.RegisterComponent<Character::PlayerComponent>("Player");
            session = SimulationSession::Create(registry, world, {}, std::move(config), {}, docs);
            player = session->PlayerEntity();
        }
        InventorySnapshot Read() const { return session->InspectInventory(player); }
        void Edit(InventoryEdit edit, Error expected = Error::None) {
            auto before = Read();
            CHECK(session->PreviewInventory(before.Version(), edit) == expected && before == Read());
            CHECK(session->EditInventory(before.Version(), edit) == expected);
            CHECK(before.stock.totals == Read().stock.totals);
            if (expected != Error::None) CHECK(before == Read());
        }
        Error Put(std::initializer_list<ItemAmount> items, Transfer op = Transfer::Store) {
            return session->TransferInventory(session->VersionOf(player), op, items);
        }
    };
    void Batches(World::VoxelWorld& world) {
        const auto c = Config();
        auto invalid = [&](auto change) {
            auto bad = c;
            change(bad);
            Rejects([&] { Fixture rejected(world, bad); });
        };
        invalid([](auto& v) { v.items[0].id.clear(); });
        invalid([](auto& v) { v.items[0].id = "box"; });
        invalid([](auto& v) { v.items[0].height = -1; });
        invalid([](auto& v) { v.items[0].stack_limit = 0; });
        invalid([](auto& v) { v.items[0].extra_slots = -1; });
        invalid([](auto& v) { v.items[0].extra_rows = INT_MAX; v.items[0].slot = EquipmentSlot::Back; });
        invalid([](auto& v) { v.columns = 0; });
        invalid([](auto& v) { v.hotbar_slots = 0; });
        invalid([](auto& v) { v.npc_cells = 0; });
        for (bool player : {false, true}) {
            std::vector<ItemAmount> initial{{"seed", 3}};
            auto config = c;
            if (player) config.initial_player = initial;
            Fixture f(world, config);
            auto& session = *f.session;
            auto actor = player ? f.player : session.AddNpc({}, initial);
            auto inv = session.InspectInventory(actor);
            auto capacity = [&] { return session.ItemCapacity(actor, "seed"); };
            auto test = [&](Transfer op, std::initializer_list<ItemAmount> entries, Error expected) {
                const auto old = inv;
                CHECK(session.TransferInventory(inv.Version(), op, entries) == expected);
                inv = session.InspectInventory(actor);
                if (expected != Error::None) CHECK(inv == old);
            };
            CHECK(capacity() == 5);
            test(Transfer::Store, {{"seed", 2}, {"box", 1}}, Error::NoSpace);
            test(Transfer::Take, {{"seed", 2}, {"seed", 2}}, Error::Insufficient);
            test(Transfer::Store, {{"x", 1}}, Error::UnknownItem);
            test(Transfer::Store, {{"seed", 0}}, Error::InvalidQuantity);
            test(Transfer::Store, {{"seed", maximum}, {"seed", 1}}, Error::Overflow);
            test(Transfer::Store, {{"seed", maximum}}, Error::Overflow);
            test(Transfer::Store, {{"box", maximum}}, Error::Overflow);
            test(Transfer::Store, {{"seed", 2}, {"seed", 1}}, Error::None);
            if (player) CHECK(inv.player->stacks[0].item.quantity == 4 && inv.player->stacks[1].item.quantity == 2);
            CHECK(capacity() == 2);
            test(Transfer::Store, {{"seed", capacity()}}, Error::None);
            CHECK(capacity() == 0);
            test(Transfer::Store, {{"seed", 1}}, Error::NoSpace);
            test(Transfer::Take, {{"seed", 4}}, Error::None);
            CHECK(inv.stock.used == 1 && capacity() == 4);
            initial.push_back({"box", 1});
            config.initial_player = initial;
            Rejects([&] { Fixture rejected(world, config); });
            Rejects([&] { NpcConfig npc; npc.order_key = 3; session.AddNpc(npc, initial); });
            CHECK(inv == session.InspectInventory(actor));
        }
    }
    void Equipment(World::VoxelWorld& world) {
        auto c = Config();
        c.columns = 4; c.rows = 2;
        c.items.push_back({"bag", 2, 1, 1, false, EquipmentSlot::Back, 1});
        c.items.push_back({"belt", 1, 1, 1, false, EquipmentSlot::Waist, 0, 2});
        c.items.push_back({"small", 1, 1, 1, false, EquipmentSlot::Back});
        c.initial_player = {{"bag", 1}, {"belt", 1}, {"fruit", 1}, {"seed", 8}};
        Fixture f(world, c);
        auto gear = [](EditKind kind, EquipmentSlot slot, Cell cell) {
            return InventoryEdit{kind, cell, cell, 0, false, 0, slot};
        };
        auto equip = [&](Cell cell, EquipmentSlot slot) { return gear(EditKind::Equip, slot, cell); };
        auto remove = [&](Cell cell, EquipmentSlot slot) { return gear(EditKind::Unequip, slot, cell); };
        constexpr auto back = EquipmentSlot::Back, waist = EquipmentSlot::Waist;
        f.Edit(equip({2,0}, back), Error::InvalidSlot);
        f.Edit(equip({0,0}, back));
        CHECK(f.Read().stock.cells == 12 && f.Read().player->unlocked == 3);
        f.Edit(equip({2,0}, waist));
        CHECK(f.Read().player->unlocked == 5 && f.Read().stock.used == 3);
        f.Edit({EditKind::Bind, {3,0}, {}, 0, false, 3});
        f.Edit({EditKind::Bind, {0,1}, {}, 0, false, 4});
        f.Edit({EditKind::Select, {}, {}, 0, false, 4});
        CHECK(f.Put({{"seed", 4}}, Transfer::Take) == Error::None);
        CHECK(f.Read().player->bindings[4] == "seed" && f.Read().stock.Count("seed") == 4);
        f.Edit(remove({2,0}, waist));
        CHECK(f.Read().player->selected == 2 && f.Read().player->unlocked == 3);
        f.Edit({EditKind::Select, {}, {}, 0, false, 4}, Error::InvalidSlot);
        CHECK(f.Put({{"seed", 4}}, Transfer::Take) == Error::None);
        CHECK(f.Put({{"seed", 2}}) == Error::None);
        f.Edit(equip({2,0}, waist));
        CHECK(f.Read().player->bindings[3] == "fruit" && f.Read().player->bindings[4].empty());
        CHECK(f.Put({{"small", 1}, {"fruit", 5}}) == Error::None);
        f.Edit(remove({0,1}, back), Error::NoSpace);
        f.Edit(equip({1,0}, back), Error::NoSpace);
        CHECK(f.Put({{"fruit", 5}}, Transfer::Take) == Error::None);
        f.Edit(remove({0,1}, back));
        CHECK(f.Read().stock.Count("bag") == 1 && f.Read().stock.cells == 8 && f.Read().player->unlocked == 5);
        f.Edit(equip({0,1}, back));
        f.Edit(equip({1,0}, back));
        CHECK(f.Read().player->equipment[0] == "small" && f.Read().stock.Count("bag") == 1);
        const auto worn = f.Read().player;
        f.Edit({EditKind::Organize});
        CHECK(worn->equipment == f.Read().player->equipment && worn->bindings == f.Read().player->bindings &&
              worn->selected == f.Read().player->selected);
    }

    void Layout(World::VoxelWorld& world) {
        auto c = Config();
        c.rows = c.columns = 3;
        c.npc_cells = 9;
        c.initial_player = {{"fruit", 5}};
        Fixture f(world, c);
        f.Edit({EditKind::Move, {0,0}, {1,2}});
        f.Edit({EditKind::Move, {2,0}, {2,1}});
        CHECK(f.session->ItemCapacity(f.player, "box") == 0 && f.Put({{"box",1}}) == Error::NoSpace);
        auto npc = f.session->AddNpc({}, c.initial_player);
        CHECK(f.session->ItemCapacity(npc, "box") == 1);
        const ItemAmount box{"box", 1};
        CHECK(f.session->TransferInventory(f.session->VersionOf(npc), Transfer::Store, {&box, 1}) == Error::None);
        CHECK(f.session->EditInventory(f.session->VersionOf(npc), {EditKind::Organize}) == Error::PlayerOnly);
        f.Edit({EditKind::Move, {1,1}, {0,0}});
        f.Edit({EditKind::Move, {2,1}, {2,0}});
        f.Edit({EditKind::Move, {1,2}, {0,2}});
        CHECK(f.session->ItemCapacity(f.player, "box") == 1 && f.Put({box}) == Error::None);
        f.Edit({EditKind::Move, {1,1}, {0,0}}, Error::NoSpace);
        f.Edit({EditKind::Move, {1,1}, {1,1}, 0, true}, Error::RotationForbidden);

        c.rows = 2;
        c.items[0].stack_limit = 8;
        c.initial_player = {{"seed", 6}};
        Fixture g(world, c);
        g.Edit({EditKind::Bind, {0,0}});
        g.Edit({EditKind::Move, {0,0}, {1,0}});
        g.Edit({EditKind::Move, {1,0}, {1,1}, 2});
        CHECK(g.Read().player->stacks[0].item.quantity == 4 && g.session->ItemCapacity(g.player, "box") == 0);
        g.Edit({EditKind::Move, {1,1}, {1,0}});
        CHECK(g.Read().stock.used == 1);
        g.Edit({EditKind::Move, {1,0}, {1,1}, 2});
        g.Edit({EditKind::Organize});
        CHECK(g.Read().stock.used == 1 && g.Read().player->bindings[0] == "seed");
        CHECK(g.session->ItemCapacity(g.player, "box") == 1);
        CHECK(g.Put({{"fruit", 1}}) == Error::None);
        g.Edit({EditKind::Move, {0,0}, {1,0}, 2}, Error::InvalidTarget);
        g.Edit({EditKind::Move, {0,0}, {1,0}});
        CHECK(g.Read().player->stacks[0].item.id == "fruit");
        CHECK(g.Put({{"seed", 3}}) == Error::None);
        g.Edit({EditKind::Move, {1,0}, {2,0}}, Error::StackFull);

        c.initial_player = {{"board", 3}, {"fruit", 2}};
        for (bool rotate : {true, false}) {
            c.items[2].rotatable = rotate;
            Fixture h(world, c);
            h.Edit({EditKind::Move, {2,0}, {1,1}});
            const auto room = h.session->ItemCapacity(h.player, "board");
            CHECK(room == (rotate ? 5 : 1));
            CHECK(h.Put({{"board", room}}) == Error::None);
            if (rotate) CHECK(h.Read().player->stacks[1].rotated);
        }
        c.items[2].rotatable = true;
        c.items.push_back({"pole", 1, 2});
        c.initial_player = {{"pole", 2}, {"board", 1}};
        Fixture full(world, c);
        full.Edit({EditKind::Organize}, Error::NoSpace);
        CHECK(full.Put({{"pole", 2}}, Transfer::Take) == Error::None);
        full.Edit({EditKind::Move, {2,0}, {0,0}});
        full.Edit({EditKind::Move, {0,0}, {2,1}, 0, true}, Error::NoSpace);
        full.Edit({EditKind::Move, {0,0}, {2,0}, 0, true});
        // A 3 x 2 grid can hold three rotatable pieces even with an odd row width.
        CHECK(full.session->ItemCapacity(full.player, "board") == 11);
        CHECK(full.Put({{"board", 11}}) == Error::None);
    }

    void TagIndependence(World::VoxelWorld& world) {
        auto config = Config();
        config.columns = 6;
        config.items.push_back({"apple", 1, 1, 4});
        config.initial_player = {{"seed", 2}, {"fruit", 1}, {"board", 1}};
        config.initial_bindings = {"fruit", "seed"};
        std::vector<ContentDocument> docs{{"test.yaml", Data::LoadYaml(R"(
item_tags:
  - {id: supplies, members: [seed, apple]}
  - {id: food, members: ["#supplies"]}
)")}};
        Fixture plain(world, config), tagged(world, config, docs);
        CHECK(!plain.session->Content().item_tags.Exists("food"));
        CHECK(tagged.session->Content().item_tags.TagsOf("apple").size() == 2);
        for (auto* fixture : {&plain, &tagged}) {
            CHECK(fixture->Put({{"apple", 2}}) == Error::None);
            CHECK(fixture->Put({{"apple", 1}}, Transfer::Take) == Error::None);
            const auto before = fixture->Read();
            fixture->Edit({EditKind::Organize});
            const auto after = fixture->Read();
            CHECK(before.player->bindings == after.player->bindings);
            const auto& stacks = after.player->stacks;
            CHECK(stacks.size() == 4 && stacks[0].item.id == "board" && stacks[1].item.id == "apple" &&
                  stacks[2].item.id == "fruit" && stacks[3].item.id == "seed");
        }
        CHECK(plain.Read().player == tagged.Read().player);
        const auto snapshot = tagged.Read();
        docs[0].data = Data::LoadYaml("item_tags: [{id: food, members: [missing]}]");
        Rejects([&]{ Fixture bad(world, config, docs); });
        docs[0].data = Data::LoadYaml("item_tags: [{id: food, members: [fruit]}]");
        Fixture reopened(world, config, docs);
        CHECK(!reopened.session->Content().item_tags.Contains("food", "apple"));
        CHECK(tagged.session->Content().item_tags.Contains("food", "apple") && snapshot == tagged.Read());
    }

    void Isolation(World::VoxelWorld& world) {
        auto c = Config();
        c.initial_player = {{"seed", 3}};
        Fixture f(world, c), foreign(world, c);
        auto& session = *f.session;
        const auto original = f.Read();
        CHECK(f.Put({{"seed", 1}}, Transfer::Take) == Error::None);
        CHECK(session.TransferInventory(original.Version(), Transfer::Take, c.initial_player) == Error::Stale);
        const auto a = session.AddNpc({}, c.initial_player);
        NpcConfig npc;
        npc.order_key = 2;
        const auto b = session.AddNpc(npc, c.initial_player);
        const auto saved = session.InspectInventory(a);
        CHECK(!saved.player && saved.stock.used == 1);
        CHECK(session.TransferInventory(saved.Version(), Transfer::Take, c.initial_player) == Error::None);
        CHECK(session.ItemCount(a, "seed") == 0 && session.ItemCount(b, "seed") == 3);
        CHECK(session.ItemCount(f.player, "seed") == 2 && original.stock.Count("seed") == 3);
        session.RemoveNpc(a);
        const auto replacement = session.AddNpc({}, c.initial_player);
        CHECK(replacement != a && session.InspectInventory(replacement).stock == saved.stock);
        for (auto invalid : {a, foreign.player}) {
            Rejects([&] { session.InspectInventory(invalid); });
            Rejects([&] { session.TransferInventory({invalid, 1}, Transfer::Take, c.initial_player); });
        }
        const auto frame = session.Advance(0, {});
        Rejects([&] { f.Put({{"seed", 1}}); });
        session.CommitFrame(world, frame);
        session.Pause();
        Rejects([&] { f.Put({{"seed", 1}}); });
        session.Resume();
        CHECK(f.Read().stock.Count("seed") == 2);

        c.columns = 3; c.rows = 2; c.npc_cells = 6;
        c.initial_player = {{"box", 1}, {"board", 3}};
        Fixture g(world, c);
        const auto other = g.session->AddNpc({}, c.initial_player);
        for (auto actor : {g.player, other}) {
            auto& sim = *g.session;
            CHECK(sim.ItemCapacity(actor, "board") == 1);
            for (int delta : {1, -1, -3}) {
                const ItemAmount amount{"board", static_cast<std::uint64_t>(std::abs(delta))};
                CHECK(sim.TransferInventory(sim.VersionOf(actor), delta > 0 ? Transfer::Store : Transfer::Take,
                                            {&amount, 1}) == Error::None);
                CHECK(sim.InspectInventory(actor).stock.used == (delta == -3 ? 4 : 6));
            }
        }
    }
}

int main(int argc, char** argv) {
    try {
        CHECK(argc == 2);
        std::ifstream file(argv[1], std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)), {});
        const auto definition = SymoCraft::World::BlockDefinition::FromConfig(text);
        auto world = SymoCraft::World::VoxelWorld::Create(definition, {424242, 2, false}, nullptr, true);
        Batches(*world);
        Isolation(*world);
        TagIndependence(*world);
        Layout(*world);
        Equipment(*world);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
