#include "renderer_setup.h"
#include "game_renderer.h"
#include "startup_options.h"
#include <symocraft/assets/asset_paths.h>
#ifdef SYMOCRAFT_APP_D3D12
#include <symocraft/pipeline/description.h>
#endif
#include <exception>
#include <fstream>
#include <ostream>
#include <set>

namespace SymoCraft::Application::Detail {
namespace {

std::filesystem::path ShaderDirectory(const StartupOptions& options) {
    return options.renderer == "vulkan" ? "shaders/vulkan" : "shaders/d3d12";
}

bool CheckFile(const std::filesystem::path& path, const char* backend, std::ostream& errors) {
    std::error_code error;
    if (std::filesystem::is_regular_file(path, error) && !error) {
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (input && input.tellg() > std::streampos{0}) return true;
    }
    errors << backend << " missing, empty or inaccessible asset: " << path.string() << '\n';
    return false;
}

} // namespace

bool CheckRendererAssets(const StartupOptions& options, std::ostream& errors) {
    if (!options.world_summary) SelectWindowMode(options);
    const bool vulkan = options.renderer == "vulkan";
    const char* backend = options.world_summary ? "World summary" : vulkan ? "Vulkan" :
                          options.renderer == "opengl" ? "OpenGL" : "D3D12";
    bool valid = true;
    try {
        if (options.world_summary || options.renderer != "opengl") {
            for (const auto* file : {"configs/blockFormats.yaml", "textures/texture_atlas.png"})
                if (!CheckFile(Assets::Resolve(file), backend, errors)) valid = false;
        }
        if (options.world_summary) return valid;
        if (options.profile_scenario.empty()) {
            for (const auto* file : {"configs/inventory.yaml", "configs/items.yaml",
                                     "configs/content/items.yaml", "configs/content/blocks.yaml"})
                if (!CheckFile(Assets::Resolve(file), backend, errors)) valid = false;
        }
        if (!options.npc_scene.empty()) {
            for (const auto* file : {"configs/npc_blocks.yaml", "configs/npc_scene.yaml"})
                if (!CheckFile(Assets::Resolve(file), backend, errors)) valid = false;
        }
#ifdef SYMOCRAFT_APP_OPENGL
        if (options.renderer == "opengl") return Assets::CheckRequiredAssets(errors) && valid;
#endif

        const auto directory = ShaderDirectory(options);
        std::set<std::filesystem::path> shaders;
        if (vulkan) {
            shaders = {"blocks.vs.spv", "blocks.ps.spv", "selection.vs.spv", "selection.ps.spv",
                       "character.vs.spv", "character.ps.spv"};
        }
#ifdef SYMOCRAFT_APP_D3D12
        else {
            if (!CheckFile(Assets::Resolve(directory / Pipeline::ManifestFilename), backend, errors))
                return false;
            const auto pipeline = Pipeline::LoadDescription(Assets::Resolve(directory));
            (void)pipeline.SelectConstants(options.sky_preset);
            for (const auto& pass : pipeline.passes) {
                shaders.insert(pass.vertex_shader);
                shaders.insert(pass.PixelShader(1));
                shaders.insert(pass.PixelShader(4));
            }
        }
#endif
        for (const auto& shader : shaders)
            if (!CheckFile(Assets::Resolve(directory / shader), backend, errors)) valid = false;
    } catch (const std::exception& error) {
        errors << backend << " asset preflight: " << error.what() << '\n';
        return false;
    }
    return valid;
}

Rendering::ColorSpace AtlasColorSpace(Rendering::Backend backend) {
    // Hardware decodes RGB on the linear scene path. The legacy byte-space
    // path still presents atlas bytes unchanged. Neither path decodes alpha.
    return backend == Rendering::Backend::D3D12 ? Rendering::ColorSpace::SRGB : Rendering::ColorSpace::Linear;
}

Rendering::RendererConfig MakeRendererConfig(const StartupOptions& options) {
    Rendering::RendererConfig config;
    config.backend = options.renderer == "vulkan" ? Rendering::Backend::Vulkan : Rendering::Backend::D3D12;
    config.vsync = options.profile_scenario.empty() || options.vsync;
    config.requested_samples = options.requested_samples;
    config.enable_validation = options.enable_validation;
    config.pipeline_preset = options.sky_preset;
    config.shader_asset_root = Assets::Resolve(ShaderDirectory(options));
    return config;
}

AppRendering::SceneMeshAdapter SelectSceneMeshAdapter(const StartupOptions& options) {
    return options.renderer == "d3d12" ? AppRendering::CopyMeshWithSubmergedFaces : nullptr;
}

} // namespace SymoCraft::Application::Detail
