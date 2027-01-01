#include <symocraft/pipeline/description.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace SymoCraft::Pipeline {
namespace {

bool UnitValue(float value) {
    return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
}

bool ShaderFilename(const std::string& name) {
    // Only a single portable filename can be resolved against the selected package.
    return name != "." && name != ".." && !name.empty() &&
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") ==
            std::string::npos;
}

bool HasTrailingField(std::istringstream& fields) {
    std::string extra;
    return static_cast<bool>(fields >> extra);
}

} // namespace

std::filesystem::path Pass::PixelShader(std::uint32_t frame_samples) const {
    if (frame_samples <= 1 || !ReadsFrameDepth(binding)) return pixel_shader;
    auto filename = pixel_shader;
    if (filename.extension() == ".dxil") filename.replace_extension();
    if (filename.extension() == ".ps") filename.replace_extension();
    filename += ".ms.ps.dxil";
    return filename;
}

Constants Description::SelectConstants(std::string_view preset) const {
    if (preset.empty()) preset = default_preset;
    if (preset.empty() && presets.empty()) return {}; // Packages without constant presets.
    const auto found = presets.find(preset);
    if (found == presets.end()) throw std::runtime_error("Unknown pipeline preset: " + std::string(preset));
    return found->second;
}

Description LoadDescription(const std::filesystem::path& shader_root) {
    const auto path = shader_root / ManifestFilename;
    std::ifstream manifest(path);
    if (!manifest)
        throw std::runtime_error("Cannot open pipeline manifest: " + path.generic_string());
    Description description{};
    std::set<std::string> names;
    std::set<Target> written_targets;
    bool mapped_linear_color = false;
    bool displayed_color_history = false;
    std::size_t line_number = 0;
    auto fail = [&](std::string_view message) {
        throw std::runtime_error(path.generic_string() + ":" + std::to_string(line_number) +
                                 ": " + std::string(message));
    };
    std::string line;
    while (std::getline(manifest, line)) {
        ++line_number;
        std::istringstream fields(line);
        fields.imbue(std::locale::classic());
        std::string kind;
        fields >> kind;
        if (line_number == 1) {
            std::string version;
            if (kind != "symocraft-pipeline" || !(fields >> version) ||
                version != "1" || HasTrailingField(fields))
                fail("Expected symocraft-pipeline 1");
            continue;
        }
        if (line_number == 2) {
            auto& color = description.clear_color;
            if (kind != "clear" ||
                !(fields >> color[0] >> color[1] >> color[2] >> color[3] >> description.clear_depth) ||
                HasTrailingField(fields) || !std::all_of(color.begin(), color.end(), UnitValue) ||
                !UnitValue(description.clear_depth))
                fail("Expected clear with RGBA and depth in [0, 1]");
            continue;
        }
        if (kind.empty()) continue;
        if (kind == "aux2_extent") {
            int width = 0, height = 0;
            if (!description.passes.empty() || description.aux2_extent[0] || !(fields >> width >> height) ||
                width < 1 || height < 1 || width > 16384 || height > 16384 || HasTrailingField(fields))
                fail("Expected one aux2_extent with dimensions in [1, 16384] before the drawing passes");
            description.aux2_extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
            continue;
        }
        if (kind == "default_preset") {
            if (!description.passes.empty() || !description.default_preset.empty() ||
                !(fields >> description.default_preset) || HasTrailingField(fields))
                fail("Expected one default_preset name before the drawing passes");
            continue;
        }
        if (kind == "preset") {
            std::string name;
            Constants values{};
            if (!description.passes.empty() || !(fields >> name))
                fail("Expected a named preset before the drawing passes");
            for (auto& slot : values)
                for (auto& value : slot)
                    if (!(fields >> value) || !std::isfinite(value))
                        fail("Expected six finite four-component pipeline constants for preset " + name);
            if (HasTrailingField(fields)) fail("Unexpected field in preset " + name);
            if (!description.presets.emplace(name, values).second) fail("Duplicate preset: " + name);
            continue;
        }
        Pass pass{};
        std::string input, vertex, pixel, binding, target, depth, cull;
        if (kind != "pass" ||
            !(fields >> pass.name >> input >> vertex >> pixel >> binding >> target >> depth >> cull))
            fail("Expected pass name, input, shaders, binding, target, depth and culling");
        std::string blend;
        if (fields >> blend) {
            if (blend == "alpha_over") pass.blend = Blend::AlphaOver;
            else if (blend == "alpha_over_clear_alpha") pass.blend = Blend::AlphaOverClearAlpha;
            else if (blend != "opaque") fail("Unsupported blend mode: " + blend);
            if (HasTrailingField(fields)) fail("Unexpected field after blend mode");
        }
        if (!names.insert(pass.name).second) fail("Duplicate pass name: " + pass.name);
        if (!ShaderFilename(vertex) || !ShaderFilename(pixel))
            fail("Shader asset must be a filename in the pipeline directory");
        pass.vertex_shader = vertex;
        pass.pixel_shader = pixel;
        if (input == "scene_meshes") pass.input = Input::SceneMeshes;
        else if (input == "character_meshes") pass.input = Input::CharacterMeshes;
        else if (input == "world_characters") pass.input = Input::WorldCharacters;
        else if (input == "character_overlays") pass.input = Input::CharacterOverlays;
        else if (input == "selection_lines") pass.input = Input::SelectionLines;
        else if (input == "fullscreen_triangle") pass.input = Input::FullscreenTriangle;
        else fail("Unsupported geometry input: " + input);
        if (binding == "texture_array") pass.binding = Binding::TextureArray;
        else if (binding == "texture_array_and_aux_color") pass.binding = Binding::TextureArrayAndAuxColor;
        else if (binding == "texture_array_and_aux2") pass.binding = Binding::TextureArrayAndAux2;
        else if (binding == "aux2_only") pass.binding = Binding::Aux2Only;
        else if (binding == "frame_history_inputs") pass.binding = Binding::FrameHistoryInputs;
        else if (binding == "composite_inputs") pass.binding = Binding::CompositeInputs;
        else if (binding == "temporal_inputs") pass.binding = Binding::TemporalInputs;
        else if (binding == "temporal_present") pass.binding = Binding::TemporalPresent;
        else if (binding == "linear_color") pass.binding = Binding::LinearColor;
        else if (binding == "reduced_color_a") pass.binding = Binding::ReducedColorA;
        else if (binding == "reduced_color_b") pass.binding = Binding::ReducedColorB;
        else if (binding == "display_inputs") pass.binding = Binding::DisplayInputs;
        else if (binding == "none") pass.binding = Binding::None;
        else fail("Unsupported resource binding: " + binding);
        if (pass.input == Input::CharacterMeshes && pass.binding != Binding::None)
            fail("Character meshes require vertex colors and no sampled resources");
        if (pass.input == Input::SelectionLines && UsesTextureArray(pass.binding))
            fail("Selection lines do not supply a texture array");
        if (pass.input == Input::FullscreenTriangle && UsesTextureArray(pass.binding))
            fail("A fullscreen triangle does not supply a texture array");
        if (target == "frame_color_depth") pass.target = Target::FrameColorDepth;
        else if (target == "aux_color_depth") pass.target = Target::AuxColorDepth;
        else if (target == "aux2_float_depth") {
            if (description.aux2_extent[0] == 0) fail("aux2_float_depth requires a declared aux2_extent");
            pass.target = Target::Aux2FloatDepth;
        } else if (target == "history") pass.target = Target::History;
        else if (target == "color_history") pass.target = Target::ColorHistory;
        else if (target == "linear_scene_depth") pass.target = Target::LinearSceneDepth;
        else if (target == "linear_color") pass.target = Target::LinearColor;
        else if (target == "reduced_color_a") pass.target = Target::ReducedColorA;
        else if (target == "reduced_color_b") pass.target = Target::ReducedColorB;
        else fail("Unsupported frame target: " + target);
        if (pass.input == Input::WorldCharacters) {
            const bool caster = pass.binding == Binding::None && pass.target == Target::Aux2FloatDepth;
            const bool receiver = pass.binding == Binding::Aux2Only && pass.target == Target::LinearSceneDepth;
            if (!caster && !receiver)
                fail("World characters require none with aux2_float_depth or aux2_only with linear_scene_depth");
        }
        if (pass.input == Input::CharacterOverlays &&
            (pass.binding != Binding::None || pass.target != Target::FrameColorDepth))
            fail("Character overlays require none with frame_color_depth");
        if (const auto sampled = SampledTarget(pass.binding)) {
            if (pass.target == *sampled)
                fail("A pass cannot sample the auxiliary color while writing to it");
            if (!written_targets.contains(*sampled))
                fail("Sampling the auxiliary color requires an earlier pass writing to it");
        }
        if (written_targets.contains(Target::History))
            fail("The history update must be the last pass");
        if (ReadsFrameDepth(pass.binding) && !written_targets.contains(Target::FrameColorDepth) &&
            !written_targets.contains(Target::LinearSceneDepth))
            fail("Frame snapshots require an earlier frame pass");
        if (depth == "less_write") pass.depth = Depth::LessWrite;
        else if (depth == "disabled") pass.depth = Depth::Disabled;
        else fail("Unsupported depth mode: " + depth);
        if (cull == "back") pass.cull = Cull::Back;
        else if (cull == "front") pass.cull = Cull::Front;
        else if (cull == "none") pass.cull = Cull::None;
        else fail("Unsupported culling mode: " + cull);
        if ((pass.target == Target::History) != (pass.binding == Binding::FrameHistoryInputs))
            fail("The history target requires a frame_history_inputs update");
        if ((pass.target == Target::ColorHistory) != (pass.binding == Binding::TemporalInputs))
            fail("The color history target requires a temporal_inputs update");
        if (pass.target == Target::ColorHistory && written_targets.contains(Target::ColorHistory))
            fail("Only one color history update is permitted per frame");
        if (pass.binding == Binding::TemporalPresent) {
            if (!written_targets.contains(Target::ColorHistory) || pass.target != Target::FrameColorDepth || displayed_color_history)
                fail("Temporal presentation requires one earlier color history update and a frame target");
            displayed_color_history = true;
        }
        if (pass.target == Target::LinearSceneDepth &&
            (written_targets.contains(Target::LinearColor) || written_targets.contains(Target::FrameColorDepth)))
            fail("The linear scene must finish before postprocessing");
        if (IsLinearTarget(pass.target) && pass.target != Target::LinearSceneDepth &&
            !written_targets.contains(Target::LinearSceneDepth))
            fail("Linear processing requires an earlier linear scene");
        if (mapped_linear_color && IsLinearTarget(pass.target))
            fail("Linear processing must finish before display");
        const auto require_read = [&](Target source) {
            if (pass.target == source || !written_targets.contains(source))
                fail("Filtering requires an earlier write to a different target");
        };
        switch (pass.binding) {
        case Binding::DisplayInputs:
            require_read(Target::LinearColor);
            require_read(Target::ReducedColorA);
            if (pass.target != Target::FrameColorDepth || mapped_linear_color)
                fail("Display processing must write once to the frame");
            mapped_linear_color = true;
            break;
        case Binding::LinearColor: require_read(Target::LinearColor); break;
        case Binding::ReducedColorA: require_read(Target::ReducedColorA); break;
        case Binding::ReducedColorB: require_read(Target::ReducedColorB); break;
        default: break;
        }
        if (written_targets.contains(Target::LinearSceneDepth) && !mapped_linear_color &&
            (pass.binding == Binding::TemporalInputs || pass.target == Target::FrameColorDepth))
            fail("Display processing must precede display-domain passes");
        if ((UsesFrameSnapshots(pass.binding) || UsesColorHistory(pass.binding) || UsesFilterInputs(pass.binding) ||
             (IsLinearTarget(pass.target) && pass.target != Target::LinearSceneDepth)) &&
            (pass.input != Input::FullscreenTriangle || pass.depth != Depth::Disabled || pass.blend != Blend::Opaque ||
             (pass.binding == Binding::CompositeInputs && pass.target != Target::FrameColorDepth && pass.target != Target::LinearColor)))
            fail("Frame snapshot processing requires an opaque fullscreen pass with disabled depth");
        written_targets.insert(pass.target);
        description.passes.push_back(std::move(pass));
    }
    if (manifest.bad()) fail("Failed to read pipeline manifest");
    if (!description.presets.empty() && description.default_preset.empty())
        fail("Package with presets must declare default_preset");
    if (!description.default_preset.empty() && !description.presets.contains(description.default_preset))
        fail("Default preset is undefined: " + description.default_preset);
    if (!written_targets.contains(Target::History) &&
        std::any_of(description.passes.begin(), description.passes.end(), [](const Pass& pass) {
            return pass.binding == Binding::CompositeInputs;
        }))
        fail("Sampling history requires a final history update");
    if (written_targets.contains(Target::ColorHistory) && !displayed_color_history)
        fail("A color history update requires temporal presentation");
    if (written_targets.contains(Target::LinearSceneDepth) && !mapped_linear_color)
        fail("A linear scene requires display processing");
    if (description.passes.empty()) fail("Expected at least one drawing pass");
    return description;
}

} // namespace SymoCraft::Pipeline
