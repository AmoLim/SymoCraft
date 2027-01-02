// SPDX-License-Identifier: Apache-2.0
#include <symocraft/simulation/session.h>
#include <symocraft/foundation/document_io.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
    using namespace SymoCraft;
    using namespace Simulation;
    using Docs = std::vector<ContentDocument>;
    using Ids = std::vector<std::string>;
    void Check(bool ok, int line) {
        if (!ok) throw std::runtime_error("Content check failed at line " + std::to_string(line));
    }
#define CHECK(...) Check((__VA_ARGS__), __LINE__)

    template<class Call> void Rejects(Call call, std::initializer_list<std::string_view> expected) {
        try { call(); }
        catch (const std::exception& error) {
            for (const auto token : expected)
                if (std::string_view(error.what()).find(token) == std::string_view::npos)
                    throw std::runtime_error("Unexpected diagnostic: " + std::string(error.what()));
            return;
        }
        throw std::runtime_error("Invalid content accepted: " + std::string(*expected.begin()));
    }
    ContentDocument Doc(std::string_view text, std::string name = "fixture.yaml") {
        return {name, Data::LoadYaml(text)};
    }
    std::string Read(const std::filesystem::path& path) {
        std::ifstream file(path);
        CHECK(file.good());
        return {std::istreambuf_iterator<char>(file), {}};
    }
    auto WorldWith(std::string text, const std::string& fields = {}) {
        if (!fields.empty()) text.insert(text.find("oak_log:") + 8, "\n  " + fields);
        return World::VoxelWorld::Create(World::BlockDefinition::FromConfig(text), {424242, 2, false}, nullptr, true);
    }

    void Components(const Data::Value& player) {
        const auto parse = [&](std::string fields) {
            const auto items = Data::LoadYaml("items: [{id: kit, width: 1, height: 1, limit: 16, rotate: false, " +
                                             fields + "}]");
            return InventoryConfig::FromDocuments(player, items);
        };
        CHECK(!parse("components: {}").items.front().block_placer);
        const auto config = parse("components: {block_placer: {block: stone}}");
        const auto& item = config.items.front();
        CHECK(item.block_placer && item.block_placer->block == "stone" && !item.PlacementBlock());
        Rejects([&]{ parse("places: stone"); }, {"kit", "places"});
        Rejects([&]{ parse("places: null, components: {}"); }, {"kit", "places"});
        Rejects([&]{ parse("components: {unknown: {}}"); }, {"kit", "components.unknown"});
        for (auto value : {"null", "[]", "true"}) {
            Rejects([&]{ parse(std::string("components: ") + value); }, {"kit", "components"});
            Rejects([&]{ parse(std::string("components: {block_placer: ") + value + "}"); },
                    {"kit", "components.block_placer"});
        }
        for (auto component : {"{}", "{block: null}", "{block: ''}", "{block: ' '}", "{block: 5}",
                               "{block: [stone]}", "{block: '#planks'}", "{block: stone, extra: true}"})
            Rejects([&]{ parse(std::string("components: {block_placer: ") + component + "}"); },
                    {"kit", "components.block_placer", "block"});
    }

    void Tags(const World::VoxelWorld& world, const InventoryConfig& config) {
        auto build = [&](const Docs& docs) { return ContentDefinitions::Build(world, config, docs); };
        const auto root = Doc(R"(
item_tags:
  - {id: test:all, members: ["#logs", "#fuel", oak_log]}
  - {id: fuel, members: ["#logs"]}
  - {id: logs, members: [oak_log]}
block_tags:
  - {id: logs, members: []}
)", "base.yaml");
        const auto initial = build({root});
        CHECK(initial.item_tags.Members("logs") == Ids{"oak_log"});
        const auto extra = Doc("item_tags: [{id: logs, members: [stick, oak_planks, oak_log]}]", "extra.yaml");
        const auto a = build({root, extra});
        const auto b = build({Doc("item_tags: [{id: logs, members: [oak_log, oak_planks, stick]}]", "extra.yaml"), root});
        for (const auto* data : {&a, &b}) {
            CHECK(data->item_tags.Members("test:all") == Ids{"oak_log", "oak_planks", "stick"});
            CHECK(data->item_tags.TagsOf("stick") == Ids{"fuel", "logs", "test:all"});
            CHECK(data->item_tags.Contains("fuel", "oak_log") && !data->item_tags.Contains("Fuel", "oak_log"));
            CHECK(data->block_tags.Exists("logs") && data->block_tags.Members("logs").empty());
            CHECK(data->block_tags.TagsOf("oak_log").empty());
            CHECK(data->block_tags.Members("fuel").empty() && !data->block_tags.Exists("fuel"));
        }
        for (const auto bad : {"''", "'bad name'", "'#'", "':bad'", "'bad:'", "'a:b:c'"})
            Rejects([&]{ build({Doc(std::string("block_tags: [{id: ") + bad + ", members: []}]")}); },
                    {"fixture.yaml", "block_tags", "id"});
        for (const auto bad : {"wood", "missing", "'#fuel'", "'#'"})
            Rejects([&]{ build({root, Doc(std::string("block_tags: [{id: test, members: [") + bad + "]}]")}); },
                    {"fixture.yaml", "block_tags", "test"});
        Rejects([&]{ build({Doc(R"(item_tags: [{id: self, members: ["#self"]}])")}); },
                {"item_tags", "self -> self"});
        Rejects([&]{ build({root, Doc(R"(item_tags: [{id: logs, members: ["#test:all"]}])")}); },
                {"item_tags", "fuel -> logs -> test:all -> fuel"});
        CHECK(initial.item_tags.Members("logs") == Ids{"oak_log"});
    }

    void DefaultItemTags(const World::VoxelWorld& world, const InventoryConfig& config,
                         const Docs& docs, const TagRegistry& tags) {
        CHECK(!tags.Exists("wooden_materials"));
        CHECK(tags.Members("wood") == Ids{"birch_planks", "oak_log", "oak_planks", "stick"});
        CHECK(tags.Members("fuel") == tags.Members("wood"));
        CHECK(tags.TagsOf("stick") == Ids{"fuel", "wood"});
        CHECK(tags.Members("blocks") == Ids{"birch_planks", "chest", "cobblestone", "dirt", "furnace",
                                           "grass_block", "oak_leaves", "oak_log", "oak_planks", "sand", "stone"});
        CHECK(tags.TagsOf("oak_log") == Ids{"blocks", "fuel", "logs", "wood"});
        for (auto id : {"oak_planks", "birch_planks"})
            CHECK(tags.TagsOf(id) == Ids{"blocks", "fuel", "planks", "wood"});
        for (auto id : {"chest", "furnace", "stick"}) CHECK(!config.Find(id)->block_placer);
        CHECK(tags.Exists("crops") && tags.Members("crops").empty());
        CHECK(tags.Members("seeds") == Ids{"oak_seed", "seed"});
        for (auto id : {"seed", "oak_seed"}) CHECK(tags.TagsOf(id) == Ids{"seeds"});

        // Extend each group independently to detect a flattened copy of its current members.
        auto extended = config;
        for (auto id : {"test_log", "test_planks", "test_wood"}) extended.items.push_back({id});
        auto fragments = docs;
        fragments.push_back(Doc(R"(
item_tags:
  - {id: logs, members: [test_log]}
  - {id: planks, members: [test_planks]}
  - {id: wood, members: [test_wood]}
)"));
        const auto expanded = ContentDefinitions::Build(world, extended, fragments);
        for (auto id : {"test_log", "test_planks"})
            for (auto tag : {"wood", "fuel", "blocks"}) CHECK(expanded.item_tags.Contains(tag, id));
        CHECK(expanded.item_tags.TagsOf("test_wood") == Ids{"fuel", "wood"});
    }

    void Mining(const World::VoxelWorld& world, const InventoryConfig& inventory) {
        auto build = [&](const Docs& docs) { return ContentDefinitions::Build(world, inventory, docs); };
        const auto tags = Doc(R"(
item_tags: [{id: axes, members: []}]
block_tags: [{id: logs, members: [oak_log]}, {id: timber, members: ["#logs", oak_log]}]
)");
        auto rule = [](std::string target, std::string fields) {
            return Doc("block_components: [{target: '" + target + "', components: {mineable: {" + fields + "}}}]");
        };
        const auto general = rule("#timber", "hardness: 2, preferred_tool: '#axes'");
        const auto conflict = rule("#logs", "hardness: 3");
        const auto exact = rule("oak_log", "hardness: 1.25");
        const auto original = build({general, tags});
        CHECK(original.mineable.size() == 1 && original.mineable.at(6) == Mineable{2, ItemTag{"axes"}});
        for (auto docs : {Docs{tags, general, conflict}, Docs{conflict, general, tags}}) {
            Rejects([&]{ build(docs); }, {"oak_log", "#logs", "#timber"});
            docs.push_back(exact);
            CHECK(build(docs).mineable.at(6) == Mineable{1.25, std::nullopt});
        }
        for (auto target : {"air_block", "water_still", "#axes", "missing"})
            Rejects([&]{ build({tags, rule(target, "hardness: 1")}); }, {target, "block_components"});
        for (auto bad : {"", "hardness: 0", "hardness: -1", "hardness: true", "hardness: '2'"})
            Rejects([&]{ build({tags, exact, rule("#logs", bad)}); }, {"fixture.yaml", "#logs", "hardness"});
        for (auto invalid : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            auto doc = exact;
            doc.data["block_components"][0]["components"]["mineable"]["hardness"] = invalid;
            Rejects([&]{ build({doc}); }, {"hardness"});
        }
        for (auto tool : {"axes", "stick", "'#unknown'", "'#logs'", "['#axes']", "null"})
            Rejects([&]{ build({tags, rule("stone", std::string("hardness: 1, preferred_tool: ") + tool)}); },
                    {"fixture.yaml", "stone", "preferred_tool"});
        Rejects([&]{ build({Doc("block_components: [{target: stone, components: {wrong: {}}}]")}); },
                {"stone", "wrong"});
        CHECK(original.mineable.at(6).preferred_tool->id == "axes");
        CHECK(build({}).mineable.empty());
    }

    void Pools(const World::VoxelWorld& world, const InventoryConfig& config) {
        auto build = [&](std::string_view text) {
            return ContentDefinitions::Build(world, config, Docs{Doc(text)});
        };
        std::string raw = R"(
loot_tables:
  - id: foliage
    pools:
      - entries: [{item: oak_leaves}]
      - condition: original_tree_leaf
        entries: [{item: oak_seed, weight: 1}, {empty: true, weight: 19}]
      - entries: [{item: stick, count: {min: 1, max: 2}, weight: 5}, {item: fruit}, {empty: true, weight: 44}]
bindings:
  - {target: oak_leaves, loot_table: foliage}
)";
        const auto table = build(raw).products.at(7).base;
        CHECK(table.size() == 3 && !table[0].original_tree_leaf && table[0].total_weight == 1);
        CHECK(table[1].original_tree_leaf && table[1].total_weight == 20 && table[1].entries[0].weight == 1);
        CHECK(!table[1].entries[1].item && table[1].entries[1].weight == 19);
        CHECK(table[2].entries.size() == 3 && table[2].total_weight == 50);
        CHECK(table[2].entries[0] == LootEntry{"stick", 1, 2, 5} && table[2].entries[1].item == "fruit");
        raw.replace(raw.find("weight: 1"), 9, "weight: 2");
        const auto changed = build(raw).products.at(7).base;
        CHECK(changed[1].entries[0].weight == 2 && changed[1].total_weight == 21);
        CHECK(table[0] == changed[0] && table[2] == changed[2]);

        for (const auto entries : {"", "{item: missing}", "{item: oak_planks, empty: true}", "{empty: true, count: 1}",
                 "{item: oak_planks, count: {min: 2, max: 1}}", "{item: oak_planks, count: 0}", "{item: oak_planks, weight: 0}",
                 "{item: oak_planks, weight: -1}", "{item: oak_planks, weight: 1.5}", "{item: oak_planks, weight: null}",
                 "{item: oak_planks, weight: 18446744073709551616}", "{item: oak_planks, weight: 18446744073709551615}, {empty: true}"})
            Rejects([&]{ build(std::string("loot_tables: [{id: unused, pools: [{entries: [") + entries + "]}]}]"); },
                    {"fixture.yaml", "unused", "pools[0]"});
        Rejects([&]{ build("loot_tables: [{id: bad, pools: []}]"); }, {"bad", "pools"});
        Rejects([&]{ build("loot_tables: [{id: bad, pools: [{removal: unknown, entries: [{empty: true}]}]}]"); },
                {"bad", "removal"});
        Rejects([&]{ build("loot_tables: [{id: bad, pools: [{condition: unknown, entries: [{empty: true}]}]}]"); },
                {"bad", "condition"});
    }

    void Bindings(const std::string& text, const World::VoxelWorld& world, const InventoryConfig& config) {
        auto build = [&](const Docs& docs) { return ContentDefinitions::Build(world, config, docs); };
        const auto base = Doc(R"(
block_tags:
  - {id: logs, members: [oak_log, oak_planks]}
  - {id: all_logs, members: ["#logs", oak_log]}
loot_tables:
  - {id: timber, pools: [{entries: [{item: oak_planks, count: 2}]}]}
  - {id: twigs, pools: [{entries: [{item: stick, weight: 3, count: {min: 1, max: 2}}, {empty: true, weight: 9}]}]}
bindings:
  - {target: "#logs", loot_table: timber}
  - {target: "#all_logs", loot_table: timber}
  - {target: "#logs", loot_table: twigs, mode: append}
  - {target: "#all_logs", loot_table: twigs, mode: append}
  - {target: oak_leaves, loot_table: twigs, mode: append}
)", "base.yaml");
        const auto table = build({base});
        CHECK(!table.products.contains(5));
        CHECK(table.products.at(6).base.size() == 1 && table.products.at(6).appended.size() == 1);
        CHECK(table.products.at(7).base.empty() && table.products.at(7).appended == table.tables.at("twigs"));
        for (const auto fields : {"drops: [{item: oak_planks, count: 2}]", "loot_table: timber", "drops: []",
                 "drops: [{item: stick, weight: 3, empty_weight: 9, count: {min: 1, max: 2}}, {item: oak_planks, count: 2}]"}) {
            const auto custom = WorldWith(text, fields);
            const auto data = ContentDefinitions::Build(*custom, config, Docs{base});
            const auto& pools = data.products.at(6).base;
            CHECK(data.products.at(8).base == table.tables.at("timber"));
            CHECK(data.products.at(6).appended == table.tables.at("twigs"));
            if (std::string_view(fields) == "drops: []") CHECK(pools.empty());
            else if (std::string_view(fields).find("stick") != std::string_view::npos)
                CHECK(pools == LootTable{table.tables.at("twigs")[0], table.tables.at("timber")[0]});
            else CHECK(pools == table.tables.at("timber"));
            Rejects([&]{ ContentDefinitions::Build(*custom, config, Docs{base,
                Doc("bindings: [{target: oak_log, loot_table: timber}]")}); }, {"oak_log", "fixture.yaml"});
        }
        const auto conflict = Doc(R"(
block_tags: [{id: more, members: [oak_log]}]
bindings: [{target: "#more", loot_table: twigs}]
)", "other.yaml");
        const auto specific = Doc("bindings: [{target: oak_log, loot_table: twigs}]");
        for (auto pair : {Docs{base, conflict}, Docs{conflict, base}}) {
            Rejects([&]{ build(pair); }, {"oak_log", "base.yaml", "other.yaml"});
            pair.push_back(specific);
            const auto fixed = build(pair);
            CHECK(fixed.products.at(6).base == table.tables.at("twigs") && fixed.products.at(6).appended.empty());
        }
        Rejects([&]{ build({base, base}); }, {"duplicate", "timber"});
        Rejects([&]{ build({base, specific, Doc(R"(bindings: [{target: "#logs", loot_table: missing}])")}); },
                {"fixture.yaml", "missing"});
        Rejects([&]{ build({base, Doc(R"(
item_tags: [{id: just_items, members: [oak_log]}]
bindings: [{target: "#just_items", loot_table: timber}]
)")}); }, {"just_items", "unknown block tag"});
        Rejects([&]{ build({base, Doc("bindings: [{target: wood, loot_table: timber}]")}); }, {"wood", "unknown block"});
        for (const auto fields : {"drops: [{item: absent}]", "loot_table: missing",
                 "drops: [{item: oak_planks, empty_weight: 18446744073709551615}]"}) {
            const auto custom = WorldWith(text, fields);
            Rejects([&]{ ContentDefinitions::Build(*custom, config, Docs{base}); }, {"oak_log"});
        }
    }
}

int main(int argc, char** argv) {
    try {
        CHECK(argc == 2);
        const std::filesystem::path root = argv[1];
        const auto player = Data::LoadYamlFile(root / "inventory.yaml");
        Components(player);
        auto items = Data::LoadYamlFile(root / "items.yaml");
        const auto config = InventoryConfig::FromDocuments(player, items);
        items["items"][0]["category"] = "old";
        Rejects([&]{ InventoryConfig::FromDocuments(player, items); }, {"category", "seed"});
        auto legacy = player;
        legacy["items"] = items["items"];
        Rejects([&]{ InventoryConfig::FromDocuments(legacy, items); }, {"category", "seed"});
        const auto text = Read(root / "blockFormats.yaml");
        auto world = WorldWith(text);
        const auto simple = WorldWith(text, "drops: [oak_planks]");
        const auto implicit = ContentDefinitions::Build(*simple, config, {});
        CHECK(implicit.products.at(6).base.at(0).entries.at(0) == LootEntry{"oak_planks", 1, 1, 1});
        Rejects([&]{ WorldWith(text, "drops: [oak_planks]\n  drops: []"); }, {"oak_log", "duplicate", "drops"});
        Rejects([&]{ WorldWith(text, "drops: [{item: oak_planks, weight: 1, weight: 2}]"); }, {"duplicate", "weight"});
        const Docs docs{Doc(Read(root / "content/items.yaml")), Doc(Read(root / "content/blocks.yaml"))};
        const auto ordinary = ContentDefinitions::Build(*world, config, docs);
        CHECK(ordinary.item_tags.Contains("gear", "belt") && !config.Find("plank"));
        CHECK(ordinary.item_tags.TagsOf("plank").empty());
        DefaultItemTags(*world, config, docs, ordinary.item_tags);
        for (auto id : {"oak_planks", "birch_planks"}) CHECK(ordinary.block_tags.Contains("planks", id));
        CHECK(ordinary.block_tags.Contains("logs", "oak_log"));
        CHECK(ordinary.block_tags.Members("stone") == Ids{"cobblestone", "stone"});
        CHECK(ordinary.block_tags.Members("soil") == Ids{"dirt", "grass_block", "sand"});
        Ids selectors;
        for (const auto& doc : docs) {
            const auto& components = doc.data["block_components"];
            for (std::size_t i = 0; i < components.size(); ++i)
                selectors.push_back(components[i]["target"].as<std::string>());
        }
        std::sort(selectors.begin(), selectors.end());
        CHECK(selectors == Ids{"#leaves", "#logs", "#planks", "#soil", "#stone"});
        CHECK(!ordinary.tables.contains("symocraft:stone"));
        CHECK(ordinary.products.size() == 1 && ordinary.products.contains(7));
        const auto& leaves = ordinary.products.at(7);
        CHECK(!leaves.has_base && leaves.appended == ordinary.tables.at("symocraft:oak_leaf_extras"));
        CHECK(world->BlockNames().size() == 11 && !world->FindBlockId("harvest_log"));
        CHECK(!config.Find("wood") && config.items.size() == 17);
        const auto npc = ContentDefinitions::Build(*world, config, Docs{docs.back(), docs.front()});
        CHECK(ordinary.mineable.size() == 9 && !ordinary.mineable.contains(1) && !ordinary.mineable.contains(9));
        for (auto tag : {"axes", "pickaxes", "shovels"})
            CHECK(ordinary.item_tags.Exists(tag) && ordinary.item_tags.Members(tag).empty());
        for (auto id : {2,3,4}) CHECK(ordinary.mineable.at(static_cast<World::BlockId>(id)) == Mineable{0.5, ItemTag{"shovels"}});
        for (auto id : {5,11}) CHECK(ordinary.mineable.at(static_cast<World::BlockId>(id)) == Mineable{3, ItemTag{"pickaxes"}});
        for (auto id : {8,10}) CHECK(ordinary.mineable.at(static_cast<World::BlockId>(id)) == Mineable{1.5, ItemTag{"axes"}});
        CHECK(ordinary.mineable.at(6) == Mineable{2, ItemTag{"axes"}});
        CHECK(ordinary.mineable.at(7) == Mineable{0.2, std::nullopt});
        CHECK(npc.mineable == ordinary.mineable);
        Mining(*world, config);
        Tags(*world, config);
        Pools(*world, config);
        Bindings(text, *world, config);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
