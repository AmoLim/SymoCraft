#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace SymoCraft::Pipeline {

inline constexpr char ManifestFilename[] = "pipeline.txt";

enum class Input { SceneMeshes, CharacterMeshes, SelectionLines, FullscreenTriangle, WorldCharacters, CharacterOverlays };

// Legacy character_meshes draws both groups. Split passes share the vertex layout.
constexpr bool UsesCharacterVertices(Input input) {
    return input == Input::CharacterMeshes || input == Input::WorldCharacters || input == Input::CharacterOverlays;
}

// Texture arrays use t0; the earlier auxiliary colors use t1 and t2, respectively.
enum class Binding { None, TextureArray, TextureArrayAndAuxColor, TextureArrayAndAux2, Aux2Only, CompositeInputs, FrameHistoryInputs, TemporalInputs, TemporalPresent,
                     LinearColor, ReducedColorA, ReducedColorB, DisplayInputs };

constexpr bool UsesTextureArray(Binding binding) {
    return binding == Binding::TextureArray || binding == Binding::TextureArrayAndAuxColor ||
           binding == Binding::TextureArrayAndAux2;
}

constexpr bool UsesFrameSnapshots(Binding binding) {
    return binding == Binding::CompositeInputs || binding == Binding::FrameHistoryInputs;
}
constexpr bool UsesColorHistory(Binding binding) {
    return binding == Binding::TemporalInputs || binding == Binding::TemporalPresent;
}

constexpr bool UsesFilterInputs(Binding binding) {
    return binding == Binding::LinearColor || binding == Binding::ReducedColorA ||
           binding == Binding::ReducedColorB || binding == Binding::DisplayInputs;
}

constexpr bool ReadsFrameDepth(Binding binding) {
    return UsesFrameSnapshots(binding) || binding == Binding::TemporalInputs;
}
// AuxColorDepth has the current frame extent and a single sample for both attachments.
// Aux2FloatDepth stores one float per pixel, has its declared extent and clears color/depth to one.
enum class Target { FrameColorDepth, AuxColorDepth, Aux2FloatDepth, History, ColorHistory,
                    LinearSceneDepth, LinearColor, ReducedColorA, ReducedColorB };

constexpr bool IsLinearTarget(Target target) {
    return target >= Target::LinearSceneDepth && target <= Target::ReducedColorB;
}

constexpr std::optional<Target> SampledTarget(Binding binding) {
    if (binding == Binding::TextureArrayAndAuxColor) return Target::AuxColorDepth;
    if (binding == Binding::TextureArrayAndAux2 || binding == Binding::Aux2Only || UsesFrameSnapshots(binding)) return Target::Aux2FloatDepth;
    return std::nullopt;
}
enum class Depth { LessWrite, Disabled };
enum class Cull { None, Back, Front };
enum class Blend { Opaque, AlphaOver, AlphaOverClearAlpha };

struct Pass {
    std::string name;
    Input input;
    std::filesystem::path vertex_shader;
    std::filesystem::path pixel_shader;
    Binding binding;
    Target target;
    Depth depth;
    Cull cull;
    Blend blend = Blend::Opaque;
    [[nodiscard]] std::filesystem::path PixelShader(std::uint32_t frame_samples) const;
};

using Constants = std::array<std::array<float, 4>, 6>;

struct Description {
    std::array<float, 4> clear_color;
    float clear_depth;
    std::array<std::uint32_t, 2> aux2_extent{};
    std::vector<Pass> passes;
    std::map<std::string, Constants, std::less<>> presets;
    std::string default_preset;
    [[nodiscard]] Constants SelectConstants(std::string_view preset = {}) const;
};

// The manifest and its shader files share one asset directory.
Description LoadDescription(const std::filesystem::path& shader_root);

} // namespace SymoCraft::Pipeline
