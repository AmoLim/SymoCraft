#include <symocraft/pipeline/description.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
namespace Pipeline = SymoCraft::Pipeline;

const char* write_aux = "pass prepare scene_meshes a.vs a.ps texture_array aux_color_depth less_write front\n";
const char* read_aux = "pass draw scene_meshes b.vs b.ps texture_array_and_aux_color frame_color_depth less_write back\n";
const char* read_write = "pass both scene_meshes c.vs c.ps texture_array_and_aux_color aux_color_depth less_write none\n";
const char* lines = "pass outline selection_lines d.vs d.ps none frame_color_depth less_write none\n";

class ManifestFixture {
public:
    ManifestFixture() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        directory_ = fs::current_path() / ("pipeline-description-" + std::to_string(stamp));
        if (!fs::create_directory(directory_)) throw std::runtime_error("Test directory already exists");
    }

    ~ManifestFixture() {
        std::error_code error;
        fs::remove(directory_ / Pipeline::ManifestFilename, error);
        fs::remove(directory_, error);
    }

    Pipeline::Description Load(std::string_view passes) const {
        {
            std::ofstream file(directory_ / Pipeline::ManifestFilename);
            file.exceptions(std::ios::badbit | std::ios::failbit);
            file << "symocraft-pipeline 1\nclear 0 0 0 1 1\n" << passes;
            file.close();
        }
        return Pipeline::LoadDescription(directory_);
    }

    void Reject(std::string_view passes, std::string_view expected) const {
        try {
            Load(passes);
        } catch (const std::runtime_error& error) {
            if (std::string_view(error.what()).find(expected) != std::string_view::npos) return;
            throw;
        }
        throw std::runtime_error("Accepted invalid pass declarations");
    }

private:
    fs::path directory_;
};
} // namespace

int main() try {
    ManifestFixture fixture;
    const auto actors = fixture.Load("pass actors character_meshes a.vs a.ps none frame_color_depth less_write back\n");
    if (actors.passes.at(0).input != Pipeline::Input::CharacterMeshes)
        throw std::runtime_error("Character vertex input was not preserved");
    fixture.Reject("pass actors character_meshes a.vs a.ps texture_array frame_color_depth less_write back\n",
                   "Character meshes require");
    const auto basic = fixture.Load(lines);
    if (basic.passes.size() != 1 || basic.passes.front().target != Pipeline::Target::FrameColorDepth ||
        basic.passes.front().blend != Pipeline::Blend::Opaque)
        throw std::runtime_error("A pipeline without auxiliary attachments changed");
    const std::string values = " -1 0 1 2 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 3.5";
    const std::string named = "preset first" + values + "\n";
    const auto configured = fixture.Load("default_preset first\n" + named + lines);
    const auto constants = configured.SelectConstants();
    if (constants != configured.SelectConstants("first") || constants[0][0] != -1 || constants[5][3] != 3.5f ||
        basic.SelectConstants() != Pipeline::Constants{})
        throw std::runtime_error("Incorrect selection or layout of package constants");
    bool rejected = false;
    try { (void)configured.SelectConstants("missing"); }
    catch (const std::runtime_error&) { rejected = true; }
    if (!rejected) throw std::runtime_error("Accepted missing preset");
    fixture.Reject("default_preset missing\n" + named + lines, "Default preset is undefined");
    fixture.Reject(named + lines, "must declare default_preset");
    fixture.Reject("default_preset first\n" + named + named + lines, "Duplicate preset");
    fixture.Reject(std::string("preset first 1 2 3\n") + lines, "six finite four-component");
    fixture.Reject("preset first" + values + " 9\n" + lines, "Unexpected field");
    const std::string pass = "pass layer scene_meshes a.vs a.ps none frame_color_depth less_write back ";
    if (fixture.Load(pass + "alpha_over\n").passes.front().blend != Pipeline::Blend::AlphaOver ||
        fixture.Load(pass + "opaque\n").passes.front().blend != Pipeline::Blend::Opaque ||
        fixture.Load(pass + "alpha_over_clear_alpha\n").passes.front().blend != Pipeline::Blend::AlphaOverClearAlpha)
        throw std::runtime_error("Explicit blend declaration was not preserved");
    fixture.Reject(pass + "unknown\n", "Unsupported blend mode");
    fixture.Reject(pass + "alpha_over extra\n", "Unexpected field after blend mode");
    const auto backgrounds = fixture.Load(
        std::string("pass first fullscreen_triangle a.vs a.ps none aux_color_depth disabled none\n") + write_aux +
        "pass second fullscreen_triangle b.vs b.ps none frame_color_depth disabled none\n" + read_aux);
    if (backgrounds.passes.size() != 4 || backgrounds.passes[0].input != Pipeline::Input::FullscreenTriangle ||
        backgrounds.passes[0].depth != Pipeline::Depth::Disabled || backgrounds.passes[0].target != Pipeline::Target::AuxColorDepth ||
        backgrounds.passes[2].input != Pipeline::Input::FullscreenTriangle || backgrounds.passes[2].target != Pipeline::Target::FrameColorDepth)
        throw std::runtime_error("Procedural background declarations or order changed");
    fixture.Reject("pass invalid fullscreen_triangle a.vs a.ps texture_array frame_color_depth disabled none\n",
                   "does not supply a texture array");
    const auto sequence = fixture.Load(std::string(write_aux) + read_aux +
        "pass append scene_meshes c.vs c.ps none aux_color_depth less_write none\n" +
        "pass display scene_meshes d.vs d.ps texture_array_and_aux_color frame_color_depth less_write back\n" + lines);
    if (sequence.passes.size() != 5 ||
        sequence.passes[0].target != Pipeline::Target::AuxColorDepth ||
        sequence.passes[0].cull != Pipeline::Cull::Front ||
        sequence.passes[1].binding != Pipeline::Binding::TextureArrayAndAuxColor ||
        sequence.passes[2].target != Pipeline::Target::AuxColorDepth ||
        sequence.passes[3].binding != Pipeline::Binding::TextureArrayAndAuxColor)
        throw std::runtime_error("Auxiliary pass declarations or order changed");

    const std::string scalar_size = "aux2_extent 2048 1024\n";
    const std::string scalar_write = "pass scalar scene_meshes a.vs a.ps texture_array aux2_float_depth less_write none\n";
    const std::string scalar_read = "pass receive scene_meshes b.vs b.ps texture_array_and_aux2 aux_color_depth less_write back\n";
    const auto scalar = fixture.Load(scalar_size + scalar_write + scalar_read + read_aux);
    if (scalar.aux2_extent != std::array<std::uint32_t, 2>{2048, 1024} ||
        scalar.passes[0].target != Pipeline::Target::Aux2FloatDepth ||
        Pipeline::SampledTarget(scalar.passes[1].binding) != Pipeline::Target::Aux2FloatDepth)
        throw std::runtime_error("Scalar attachment extent or binding changed");
    const std::string fullscreen_scalar = "pass filter fullscreen_triangle f.vs f.ps aux2_only frame_color_depth disabled none\n";
    const auto filter = fixture.Load(scalar_size + scalar_write +
        "pass offscreen fullscreen_triangle f.vs f.ps aux2_only aux_color_depth disabled none\n" + fullscreen_scalar);
    if (filter.passes.back().binding != Pipeline::Binding::Aux2Only ||
        Pipeline::UsesTextureArray(filter.passes.back().binding) ||
        Pipeline::SampledTarget(filter.passes.back().binding) != Pipeline::Target::Aux2FloatDepth)
        throw std::runtime_error("Fullscreen scalar sampling unexpectedly acquired an atlas dependency");
    const std::string compose = "pass display fullscreen_triangle a.vs a.ps composite_inputs frame_color_depth disabled none\n";
    const std::string history = "pass save fullscreen_triangle a.vs a.ps frame_history_inputs history disabled none\n";
    const auto snapshots = fixture.Load(scalar_size + scalar_write + fullscreen_scalar + compose + lines + history);
    if (snapshots.passes.back().target != Pipeline::Target::History || !Pipeline::UsesFrameSnapshots(snapshots.passes.back().binding))
        throw std::runtime_error("History processing lost the prior-frame inputs");
    if (snapshots.passes.back().PixelShader(1) != "a.ps" || snapshots.passes.back().PixelShader(8) != "a.ms.ps.dxil" ||
        basic.passes.front().PixelShader(4) != basic.passes.front().pixel_shader)
        throw std::runtime_error("Frame depth sampling variant is incorrect");
    const std::string update_color =
        "pass accumulate fullscreen_triangle a.vs temporal.ps.dxil temporal_inputs color_history disabled none\n";
    const std::string display_color =
        "pass present fullscreen_triangle a.vs display.ps.dxil temporal_present frame_color_depth disabled none\n";
    const std::string background = "pass background fullscreen_triangle a.vs a.ps none frame_color_depth disabled none\n";
    const auto temporal = fixture.Load(background + update_color + display_color + lines);
    if (temporal.passes[1].target != Pipeline::Target::ColorHistory ||
        temporal.passes[1].binding != Pipeline::Binding::TemporalInputs ||
        temporal.passes[2].binding != Pipeline::Binding::TemporalPresent ||
        temporal.passes[1].PixelShader(4) != "temporal.ms.ps.dxil" ||
        temporal.passes[2].PixelShader(4) != "display.ps.dxil")
        throw std::runtime_error("Full-resolution history lost its sample format or declaration");
    const std::string scene = "pass light scene_meshes v p none linear_scene_depth less_write back\n";
    const std::string linear = "pass shade fullscreen_triangle v p none linear_color disabled none\n";
    const std::string reduce = "pass reduce fullscreen_triangle v p linear_color reduced_color_a disabled none\n";
    const std::string horizontal = "pass first fullscreen_triangle v p reduced_color_a reduced_color_b disabled none\n";
    const std::string vertical = "pass second fullscreen_triangle v p reduced_color_b reduced_color_a disabled none\n";
    const std::string display = "pass display fullscreen_triangle v mapped.ps.dxil display_inputs frame_color_depth disabled none\n";
    const std::string caster = "pass people_shadow world_characters v p none aux2_float_depth less_write none\n";
    const std::string receiver = "pass people world_characters v p aux2_only linear_scene_depth less_write back\n";
    const std::string overlay = "pass hud character_overlays v p none frame_color_depth less_write back\n";
    const auto split = fixture.Load(scalar_size + scalar_write + caster + scene + receiver + linear + reduce + display + overlay);
    if (split.passes[1].input != Pipeline::Input::WorldCharacters ||
        split.passes[3].input != Pipeline::Input::WorldCharacters ||
        split.passes[3].binding != Pipeline::Binding::Aux2Only ||
        split.passes.back().input != Pipeline::Input::CharacterOverlays ||
        !Pipeline::UsesCharacterVertices(actors.passes.front().input) ||
        !Pipeline::UsesCharacterVertices(split.passes[1].input) ||
        !Pipeline::UsesCharacterVertices(split.passes.back().input) ||
        Pipeline::UsesCharacterVertices(split.passes.front().input))
        throw std::runtime_error("Character caster, receiver and overlay inputs were not preserved");
    fixture.Reject(scalar_size + receiver, "requires an earlier pass");
    fixture.Reject(scalar_size + "pass bad world_characters v p aux2_only aux2_float_depth less_write none\n",
                   "World characters require");
    fixture.Reject("pass bad world_characters v p none linear_scene_depth less_write back\n", "World characters require");
    fixture.Reject("pass bad world_characters v p none frame_color_depth less_write back\n", "World characters require");
    fixture.Reject(scalar_size + "pass bad character_overlays v p none aux2_float_depth less_write none\n",
                   "Character overlays require");
    fixture.Reject(scalar_size + scalar_write + "pass bad character_overlays v p aux2_only frame_color_depth less_write back\n",
                   "Character overlays require");

    const auto hdr = fixture.Load(scene + linear + reduce + horizontal + vertical + display + update_color + display_color + lines);
    if (hdr.passes[0].target != Pipeline::Target::LinearSceneDepth ||
        hdr.passes[1].target != Pipeline::Target::LinearColor || hdr.passes[3].binding != Pipeline::Binding::ReducedColorA ||
        hdr.passes[4].target != Pipeline::Target::ReducedColorA || hdr.passes[5].PixelShader(4) != "mapped.ps.dxil")
        throw std::runtime_error("Linear filtering must preserve both ping-pong inputs and the display conversion");
    fixture.Reject(scene + linear + display, "earlier write");
    fixture.Reject(scene + linear + reduce + vertical + display, "earlier write");
    fixture.Reject(scene + linear + reduce + "pass alias fullscreen_triangle v p reduced_color_a reduced_color_a disabled none\n",
                   "different target");
    fixture.Reject(scene + linear + reduce + update_color + display, "must precede display-domain");
    fixture.Reject(scene + linear + reduce, "requires display processing");
    fixture.Reject(scene + "pass bad scene_meshes v p none linear_color less_write back\n", "opaque fullscreen");
    fixture.Reject(scene + linear + "pass stale scene_meshes v p none linear_scene_depth less_write back\n", "before postprocessing");
    fixture.Reject(update_color + display_color, "earlier frame pass");
    fixture.Reject(background + display_color, "earlier color history update");
    fixture.Reject(background + update_color, "requires temporal presentation");
    fixture.Reject(background + update_color +
        "pass again fullscreen_triangle b.vs b.ps temporal_inputs color_history disabled none\n", "Only one color history update");
    fixture.Reject(background + update_color +
        "pass again fullscreen_triangle b.vs b.ps temporal_present aux_color_depth disabled none\n", "frame target");
    fixture.Reject(background +
        "pass wrong fullscreen_triangle b.vs b.ps none color_history disabled none\n", "requires a temporal_inputs update");
    fixture.Reject(background +
        "pass wrong scene_meshes b.vs b.ps temporal_inputs color_history less_write back\n", "fullscreen pass");
    fixture.Reject(scalar_size + scalar_write + fullscreen_scalar + compose, "final history update");
    fixture.Reject(scalar_size + scalar_write + history, "earlier frame pass");
    fixture.Reject(scalar_size + scalar_write + fullscreen_scalar + history + lines, "last pass");
    fixture.Reject(scalar_size + scalar_write + fullscreen_scalar + "pass bad fullscreen_triangle a.vs a.ps none history disabled none\n",
                   "requires a frame_history_inputs update");
    fixture.Reject(scalar_size + scalar_write + fullscreen_scalar +
                   "pass bad fullscreen_triangle a.vs a.ps frame_history_inputs history less_write none\n",
                   "fullscreen pass with disabled depth");
    fixture.Reject(scalar_size + fullscreen_scalar, "requires an earlier pass");
    fixture.Reject(scalar_size + scalar_write +
        "pass conflict fullscreen_triangle f.vs f.ps aux2_only aux2_float_depth disabled none\n", "while writing to it");
    fixture.Reject(scalar_write, "requires a declared aux2_extent");
    fixture.Reject("aux2_extent 0 16\n" + scalar_write, "dimensions");
    fixture.Reject("aux2_extent -4294967295 16\n" + scalar_write, "dimensions");
    fixture.Reject(scalar_size + write_aux + scalar_read, "requires an earlier pass");
    fixture.Reject(scalar_size + scalar_write +
        "pass conflict scene_meshes b.vs b.ps texture_array_and_aux2 aux2_float_depth less_write back\n",
        "while writing to it");
    fixture.Reject(std::string(read_aux) + write_aux, "requires an earlier pass");
    fixture.Reject(std::string(write_aux) + read_write, "while writing to it");
    fixture.Reject(std::string(write_aux) +
        "pass invalid selection_lines q.vs q.ps texture_array_and_aux_color frame_color_depth less_write none\n",
        "Selection lines do not supply a texture array");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
