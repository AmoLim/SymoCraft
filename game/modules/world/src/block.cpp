#include <symocraft/world/block_definition.h>
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <array>
#include <limits>
#include <cmath>
#include <map>
#include <set>
#include <charconv>
#include <stdexcept>
#include <string>
#include <vector>

namespace SymoCraft::World {
    namespace {
        std::uint64_t Positive(const YAML::Node& value, const std::string& field) {
            if (!value.IsScalar() || value.Tag() == "!" || value.Tag() == "tag:yaml.org,2002:str")
                throw std::runtime_error(field + " must be a positive integer");
            const auto& text = value.Scalar();
            std::uint64_t number{};
            const auto end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, number);
            if (result.ec != std::errc{} || result.ptr != end || !number)
                throw std::runtime_error(field + " must be a positive integer");
            return number;
        }

        std::optional<BlockLoot> ReadLoot(const YAML::Node& node, const std::string& name) {
            const auto drops = node["drops"], table = node["loot_table"];
            if (!drops && !table) return std::nullopt;
            BlockLoot result;
            if (table) {
                if (drops || !table.IsScalar() || table.Scalar().empty())
                    throw std::runtime_error(name + ": expected loot_table or drops, not both");
                result.table = table.Scalar();
                return result;
            }
            if (!drops.IsSequence()) throw std::runtime_error(name + ": drops must be a sequence");
            for (const YAML::Node& entry : drops) {
                const auto where = name + ".drops[" + std::to_string(result.drops.size()) + "]";
                if (entry.IsScalar() && !entry.Scalar().empty()) {
                    result.drops.push_back({entry.Scalar()});
                    continue;
                }
                if (!entry.IsMap() || !entry["item"].IsScalar() || entry["item"].Scalar().empty())
                    throw std::runtime_error(where + ": expected item");
                std::set<std::string> fields;
                for (const auto& pair : entry) {
                    const auto key = pair.first.Scalar();
                    if (!fields.insert(key).second) throw std::runtime_error(where + ": duplicate field " + key);
                    if (key != "item" && key != "count" && key != "weight" && key != "empty_weight")
                        throw std::runtime_error(where + ": unknown field " + key);
                }
                InlineDrop drop{entry["item"].Scalar()};
                if (const auto count = entry["count"]) {
                    if (count.IsMap()) {
                        if (count.size() != 2 || !count["min"] || !count["max"])
                            throw std::runtime_error(where + ": count requires min and max");
                        drop.minimum = Positive(count["min"], where + ".count.min");
                        drop.maximum = Positive(count["max"], where + ".count.max");
                        if (drop.minimum > drop.maximum) throw std::runtime_error(where + ": inverted count range");
                    } else drop.minimum = drop.maximum = Positive(count, where + ".count");
                }
                if (entry["weight"]) drop.weight = Positive(entry["weight"], where + ".weight");
                if (entry["empty_weight"]) drop.empty_weight = Positive(entry["empty_weight"], where + ".empty_weight");
                result.drops.push_back(std::move(drop));
            }
            return result;
        }
    }

    struct BlockDefinition::Storage {
        std::map<BlockId, BlockLoot> loot;
        std::vector<std::pair<BlockId, BlockDefinitionEntry>> rules;
        std::vector<std::pair<std::string, BlockId>> names;
    };
    BlockDefinition::BlockDefinition(std::unique_ptr<Storage> storage) : storage_(std::move(storage)) {}
    BlockDefinition::~BlockDefinition() = default;
    BlockDefinition::BlockDefinition(BlockDefinition&&) noexcept = default;
    BlockDefinition& BlockDefinition::operator=(BlockDefinition&&) noexcept = default;
    BlockDefinition::BlockDefinition(const BlockDefinition& other)
        : storage_(other.storage_ ? std::make_unique<Storage>(*other.storage_) : nullptr) {}
    BlockDefinition& BlockDefinition::operator=(const BlockDefinition& other)
    {
        if (this != &other) {
            BlockDefinition copy(other);
            storage_.swap(copy.storage_);
        }
        return *this;
    }
    std::optional<BlockLoot> BlockDefinition::LootDeclaration(BlockId id) const {
        if (!storage_) return std::nullopt;
        const auto it = storage_->loot.find(id);
        if (it == storage_->loot.end()) return std::nullopt;
        return it->second;
    }
    std::optional<BlockDefinitionEntry> BlockDefinition::Find(BlockId id) const
    {
        if (!storage_) return std::nullopt;
        const auto found = std::lower_bound(storage_->rules.begin(), storage_->rules.end(), id,
            [](const auto& pair, BlockId value) { return pair.first < value; });
        if (found == storage_->rules.end() || found->first != id) return std::nullopt;
        return found->second;
    }
    std::vector<std::pair<std::string, BlockId>> BlockDefinition::Names() const { return storage_->names; }
    std::optional<BlockId> BlockDefinition::FindId(std::string_view name) const
    {
        if (!storage_) return std::nullopt;
        const auto found = std::lower_bound(storage_->names.begin(), storage_->names.end(), name,
            [](const auto& pair, std::string_view value) { return pair.first < value; });
        if (found == storage_->names.end() || found->first != name) return std::nullopt;
        return found->second;
    }
    BlockDefinition BlockDefinition::FromConfig(std::string_view text)
    {
        try {
            const auto root = YAML::Load(std::string(text));
            if (!root.IsMap() || root.size() == 0)
                throw std::runtime_error("Block configuration must be a nonempty mapping");
            auto storage = std::make_unique<Storage>();
            for (const auto& block : root) {
                const auto name = block.first.as<std::string>();
                const auto node = block.second;
                if (name.empty() || !node.IsMap()) throw std::runtime_error("Invalid block entry: " + name);
                std::set<std::string> fields;
                for (const auto& pair : node)
                    if (!fields.insert(pair.first.Scalar()).second)
                        throw std::runtime_error(name + ": duplicate field " + pair.first.Scalar());
                const auto id = node["id"].as<int>();
                if (id <= 0 || id > std::numeric_limits<BlockId>::max())
                    throw std::runtime_error("Invalid block id for " + name);
                for (const auto& pair : storage->rules)
                    if (pair.first == id) throw std::runtime_error("Duplicate block id: " + name);
                for (const auto& pair : storage->names)
                    if (pair.first == name) throw std::runtime_error("Duplicate block name: " + name);
                const auto texture = [&](const char* field) {
                    const int value = node[field].as<int>();
                    if (value < 0 || value > std::numeric_limits<uint16>::max())
                        throw std::runtime_error("Invalid texture layer: " + name + "/" + field);
                    return static_cast<uint16>(value);
                };
                BlockDefinitionEntry entry{texture("top"), texture("side"), texture("bottom"),
                    node["isTransparent"].as<bool>(), node["isSolid"].as<bool>(),
                    node["isBlendable"].IsDefined() && node["isBlendable"].as<bool>(),
                    node["isLightSource"].IsDefined() && node["isLightSource"].as<bool>(),
                    node["light_level"].IsDefined() ? node["light_level"].as<int16>() : int16{0}};
                if (node["harvest"])
                    throw std::runtime_error(name + ": harvest retired, use break_time and drops or loot_table");
                if (const auto time = node["break_time"]) {
                    const double seconds = time.as<double>(0.0);
                    if (id == 1 || !std::isfinite(seconds) || seconds <= 0)
                        throw std::runtime_error(name + ": invalid break_time");
                    entry.break_time = seconds;
                }
                if (auto loot = ReadLoot(node, name))
                    storage->loot.emplace(static_cast<BlockId>(id), std::move(*loot));
                storage->rules.emplace_back(static_cast<BlockId>(id), entry);
                storage->names.emplace_back(name, static_cast<BlockId>(id));
            }
            std::sort(storage->rules.begin(), storage->rules.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            std::sort(storage->names.begin(), storage->names.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            BlockDefinition definition(std::move(storage));
            constexpr std::array<std::string_view, 11> required{
                "air_block", "grass_block", "sand", "dirt", "stone", "oak_log", "oak_leaves", "oak_planks", "water_still",
                "birch_planks", "cobblestone"};
            for (std::size_t i = 0; i < required.size(); ++i)
                if (definition.FindId(required[i]) != i + 1)
                    throw std::runtime_error("Missing or incompatible required block: " + std::string(required[i]));
            return definition;
        } catch (const YAML::Exception& error) {
            throw std::runtime_error("Block configuration parse failed: " + std::string(error.what()));
        }
    }
    void BlockDefinition::ValidateTextureLayers(std::size_t count) const
    {
        if (!storage_) throw std::logic_error("Block definition was moved from");
        if (!count) throw std::runtime_error("Texture array has no layers");
        for (const auto& [id, rule] : storage_->rules)
            if (rule.m_top_texture >= count || rule.m_side_texture >= count || rule.m_bottom_texture >= count)
                throw std::runtime_error("Block " + std::to_string(id) + " references a texture layer outside the atlas");
    }
}
