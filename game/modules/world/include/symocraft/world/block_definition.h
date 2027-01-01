#pragma once

#include <symocraft/world/block.h>
#include <memory>
#include <optional>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>

namespace SymoCraft::World {
    using BlockId = uint16;
    // Unresolved declarations only. Item and table identities belong to content assembly.
    struct InlineDrop {
        std::string item;
        std::uint64_t minimum = 1, maximum = 1, weight = 1;
        std::optional<std::uint64_t> empty_weight;
    };
    struct BlockLoot {
        std::optional<std::string> table;
        std::vector<InlineDrop> drops;
    };
    struct BlockDefinitionEntry {
        uint16 m_top_texture;
        uint16 m_side_texture;
        uint16 m_bottom_texture;
        bool m_is_transparent;
        bool m_is_solid;
        bool m_is_blendable;
        bool m_is_lightSource;
        int16 m_light_level;
        std::optional<double> break_time;
    };
    class BlockDefinition {
    public:
        static BlockDefinition FromConfig(std::string_view text);
        ~BlockDefinition();
        BlockDefinition(const BlockDefinition&);
        BlockDefinition& operator=(const BlockDefinition&);
        BlockDefinition(BlockDefinition&&) noexcept;
        BlockDefinition& operator=(BlockDefinition&&) noexcept;
        std::optional<BlockDefinitionEntry> Find(BlockId id) const;
        std::optional<BlockLoot> LootDeclaration(BlockId id) const;
        std::optional<BlockId> FindId(std::string_view name) const;
        std::vector<std::pair<std::string, BlockId>> Names() const;
        void ValidateTextureLayers(std::size_t layer_count) const;
    private:
        struct Storage;
        explicit BlockDefinition(std::unique_ptr<Storage> storage);
        std::unique_ptr<Storage> storage_;
    };
}
