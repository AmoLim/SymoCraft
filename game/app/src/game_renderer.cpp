#include "game_renderer.h"
#include "cleanup_sequence.h"
#include "render_conversion.h"
#include "renderer_setup.h"
#include "startup_options.h"
#include "world_render_cache.h"
#include <symocraft/assets/image.h>
#include <symocraft/assets/character.h>
#include <symocraft/platform/window.h>
#include <symocraft/renderer/error.h>
#ifdef SYMOCRAFT_APP_OPENGL
#include <symocraft/renderer/legacy_renderer.h>
#endif
#include <symocraft/renderer/renderer.h>
#include <symocraft/simulation/session.h>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <symocraft/world/world.h>
#include <symocraft/profiling/profiling.h>
#include <array>
#include <cmath>
#include <algorithm>
#include <iostream>
#include <exception>
#include <cstdio>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace SymoCraft::Application::Detail {
using AppRendering::ToRendererAtlas;
using AppRendering::ToRendererCamera;
using AppRendering::WorldRenderCache;
namespace {
// The opaque vertex-color path already supports depth testing and retained
// meshes. Only the transforms and active draw list change between frames.
CharacterMeshData DropMesh(std::string_view id) {
    CharacterMeshData mesh;
    const auto box = [&](glm::vec3 center, glm::vec3 size, glm::vec3 tint) {
        for (int axis=0; axis<3; ++axis) for (float sign : {-1.f,1.f}) {
            glm::vec3 normal(0), u(0), v(0);
            normal[axis] = sign;
            u[(axis+1)%3] = sign;
            v[(axis+2)%3] = 1;
            const auto origin = center + normal*size*.5f;
            u *= size*.5f;
            v *= size*.5f;
            const glm::vec3 corners[]{origin-u-v,origin+u-v,origin+u+v,origin-u+v};
            for (int i : {0,1,2,0,2,3}) mesh.vertices.push_back({corners[i],normal,tint});
        }
    };
    if (id=="oak_seed") {
        box({0,-.04f,0},{.15f,.17f,.15f},{.92f,.48f,.09f});
        box({0,.055f,0},{.18f,.06f,.18f},{.47f,.2f,.055f});
        box({0,.14f,0},{.03f,.13f,.03f},{.46f,.78f,.06f});
        box({.06f,.21f,0},{.14f,.06f,.09f},{.58f,.95f,.12f});
        box({-.05f,.17f,0},{.11f,.055f,.08f},{.16f,.64f,.05f});
    } else if (id=="wood") {
        for (const auto offset : {glm::vec3(0,-.065f,-.062f),glm::vec3(0,-.065f,.062f),glm::vec3(0,.055f,0)}) {
            box(offset,{.28f,.116f,.116f},{.45f,.16f,.04f});
            box(offset,{.29f,.085f,.085f},{1.f,.64f,.23f});
        }
        box({0,-.004f,0},{.045f,.25f,.26f},{.93f,.69f,.34f});
    } else {
        static const std::map<std::string_view,glm::vec3> colors{
            {"stone",{.51f,.58f,.68f}},{"cobblestone",{.3f,.33f,.37f}},{"sand",{.99f,.8f,.4f}},
            {"dirt",{.43f,.2f,.08f}},{"grass_block",{.39f,.21f,.09f}},{"oak_leaves",{.08f,.41f,.11f}},
            {"oak_log",{.36f,.15f,.045f}},{"oak_planks",{.78f,.47f,.19f}},{"birch_planks",{.94f,.81f,.54f}}
        };
        const auto it = colors.find(id);
        const auto color = it==colors.end() ? glm::vec3(.88f,.35f,.16f) : it->second;
        const auto lid = id=="grass_block" ? glm::vec3(.25f,.75f,.09f) :
                         id=="oak_log" ? glm::vec3(.93f,.65f,.3f) : glm::min(color*1.22f,glm::vec3(1));
        box({0,-.026f,0},{.248f,.198f,.248f},color);
        box({0,.099f,0},{.248f,.052f,.248f},lid);
    }
    return mesh;
}
const char* PresentName(Rendering::PresentMode mode) {
    switch (mode) {
    case Rendering::PresentMode::Immediate: return "Immediate";
    case Rendering::PresentMode::Fifo: return "Fifo";
    case Rendering::PresentMode::Mailbox: return "Mailbox";
    default: return "Unknown";
    }
}
struct ModernMeshPort {
    using MeshHandle = Rendering::MeshHandle;
    Rendering::Renderer* renderer{};
    MeshHandle CreateMesh(const MeshData& data) { return renderer->CreateMesh(data); }
    void UpdateMesh(MeshHandle handle, const MeshData& data) { renderer->UpdateMesh(handle, data); }
    void DestroyMesh(MeshHandle handle) { renderer->DestroyMesh(handle); }
};
struct StopOnFailure {
    bool& allowed;
    int exceptions = std::uncaught_exceptions();
    ~StopOnFailure() { if (std::uncaught_exceptions() > exceptions) allowed = false; }
};
}

WindowMode SelectWindowMode(const StartupOptions& options) {
#ifdef SYMOCRAFT_APP_OPENGL
    if (options.renderer == "opengl") return WindowMode::OpenGL;
#endif
#ifdef SYMOCRAFT_APP_D3D12
    if (options.renderer == "d3d12") return WindowMode::Native;
#endif
#ifdef SYMOCRAFT_APP_VULKAN
    if (options.renderer == "vulkan") return WindowMode::Vulkan;
#endif
    throw Rendering::RenderError(Rendering::RenderErrorCategory::Unsupported,
        options.renderer == "opengl" ? "OpenGL" : options.renderer == "vulkan" ? "Vulkan" : "D3D12", "SelectBackend",
        "requested renderer is not implemented or compiled into this game; no fallback");
}

struct GameRenderer::Impl {
    Window& window;
    std::unique_ptr<Rendering::Renderer> modern;
    ModernMeshPort mesh_port;
    std::unique_ptr<WorldRenderCache<ModernMeshPort>> cache;
    Rendering::TextureArrayHandle atlas;
    std::vector<Rendering::MeshDraw> draws;
    struct CharacterPartResource {
        std::string name;
        int parent{-1};
        glm::mat4 local_transform{1};
        glm::vec3 pivot{}, rotation_axis{1,0,0};
        Rendering::CharacterMeshHandle mesh;
    };
    struct CharacterModel {
        std::vector<CharacterPartResource> parts;
        bool scene_lighting{};
    };
    std::map<std::string, CharacterModel> character_models;
    std::vector<Rendering::CharacterDraw> characters;
    std::map<std::string,Rendering::CharacterMeshHandle> drop_meshes;
    std::vector<Rendering::CharacterDraw> drops;
    CharacterPoses poses;
    std::optional<DemoOverlayData> overlay;
    Rendering::CharacterMeshHandle inventory;
    std::map<char, Rendering::CharacterMeshHandle> glyphs;
    std::array<Rendering::CharacterMeshHandle,3> rectangles;
    Rendering::Extent2D extent;
    bool extent_pending{};
#ifdef SYMOCRAFT_APP_OPENGL
    bool legacy_started{};
#endif
    bool stopped{};
    Rendering::Backend backend = Rendering::Backend::OpenGL;
    bool operations_allowed = true;
    ShutdownReport shutdown;

    explicit Impl(Window& value) : window(value) {}
};

void AttachRendererContext(Window& window, const StartupOptions& options) {
#ifdef SYMOCRAFT_APP_OPENGL
    if (options.renderer == "opengl") Renderer::AttachContext(window);
#else
    (void)window;
    (void)options;
#endif
}

GameRenderer::GameRenderer(Window& window, const StartupOptions& options)
    : impl_(std::make_unique<Impl>(window)) {
    SelectWindowMode(options);
    auto& state = *impl_;
    if (options.renderer == "d3d12" || options.renderer == "vulkan") {
        state.modern = std::make_unique<Rendering::Renderer>(window, MakeRendererConfig(options));
        state.mesh_port.renderer = state.modern.get();
        state.cache = std::make_unique<WorldRenderCache<ModernMeshPort>>(state.mesh_port, SelectSceneMeshAdapter(options));
        state.extent = state.modern->GetInfo().framebuffer_extent;
        const auto info = state.modern->GetInfo();
        state.backend = info.backend;
        std::cout << "[renderer] backend=" << (info.backend == Rendering::Backend::Vulkan ? "Vulkan" : "D3D12") << "; device=" << info.device_name
                  << "; identity=" << info.device_identity << "; driver=" << info.driver_version
                  << "; samples=" << info.actual_samples << "; present=" << PresentName(info.actual_present_mode)
                  << "; validation=" << info.validation_enabled << std::endl;
    }
#ifdef SYMOCRAFT_APP_OPENGL
    else {
        try {
            state.legacy_started = true;
            Renderer::Init();
            if (!options.profile_scenario.empty()) Renderer::SetVsync(options.vsync);
        } catch (...) {
            const auto failure = std::current_exception();

            if (std::exchange(state.legacy_started, false)) {
                try { Renderer::Free(); } catch (...) {}
            }
            std::rethrow_exception(failure);
        }
    }
#endif
}
GameRenderer::~GameRenderer() noexcept {
    if (impl_ && impl_->stopped) return;
    try { Shutdown(); }
    catch (const std::exception& error) { std::fprintf(stderr, "[renderer] adapter destructor: %s\n", error.what()); }
    catch (...) { std::fprintf(stderr, "[renderer] adapter destructor: unknown failure\n"); }
}
bool GameRenderer::Modern() const noexcept { return impl_->modern != nullptr; }
Rendering::Backend GameRenderer::Backend() const noexcept { return impl_->backend; }
std::string GameRenderer::ProfilingIdentity() const {
    std::string text = "Symocraft";
#ifdef NDEBUG
    text += "; build=Release";
#else
    text += "; build=Debug";
#endif
    if (!impl_->modern) return text + "; backend=OpenGL";
    const auto info = impl_->modern->GetInfo();
    return text + "; backend=" + (info.backend == Rendering::Backend::Vulkan ? "Vulkan" : "D3D12") +
        "; device=" + info.device_name + "; driver=" + info.driver_version + "; api=" + info.api_version +
        "; extent=" + std::to_string(info.framebuffer_extent.width) + "x" + std::to_string(info.framebuffer_extent.height) +
        "; samples=" + std::to_string(info.actual_samples) + "; present=" + PresentName(info.actual_present_mode) +
        "; validation=" + (info.validation_enabled ? "1" : "0");
}
std::uint16_t GameRenderer::LoadAtlas(const std::filesystem::path& path) {
    SYMOCRAFT_PROFILE_ZONE("renderer.atlas_upload");
    auto& state = *impl_;
    StopOnFailure guard{state.operations_allowed};
#ifdef SYMOCRAFT_APP_OPENGL
    if (!Modern()) return Renderer::LoadTextureAtlas(path);
#endif
    if (!state.atlas.IsNull()) throw std::logic_error("game atlas is already loaded");
    const auto data = ToRendererAtlas(Assets::DecodeImage(path, false), AtlasColorSpace(state.backend));
    state.atlas = state.modern->CreateTextureArray(data);
    return static_cast<std::uint16_t>(data.layers);
}
MeshUpload GameRenderer::Synchronize(const World::VoxelWorld& world) {
    SYMOCRAFT_PROFILE_ZONE("renderer.cache_upload_cpu");
    auto& state = *impl_;
    StopOnFailure guard{state.operations_allowed};
#ifdef SYMOCRAFT_APP_OPENGL
    if (!Modern()) {
        world.VisitMeshes([](const World::WorldMeshRecord& record) { Renderer::AppendMesh(record.vertices); });
        return {};
    }
#endif
    const auto upload = state.cache->Synchronize(world);
    state.draws.clear();
    state.cache->AppendDraws(state.atlas, state.draws);
    return {upload.upload_bytes, upload.created_meshes + upload.updated_meshes};
}
void GameRenderer::LoadCharacter(const std::string& model, const std::filesystem::path& path, bool scene_lighting) {
    auto& state = *impl_;
    if (!state.modern) throw std::invalid_argument("character display requires a modern renderer");
    if (model.empty()) throw std::invalid_argument("character model name is empty");
    if (state.character_models.contains(model)) throw std::invalid_argument("character model already loaded");
    const auto mesh = Assets::LoadCharacter(path);
    Impl::CharacterModel candidate;
    candidate.scene_lighting = scene_lighting;
    candidate.parts.reserve(std::max<std::size_t>(1, mesh.parts.size()));
    auto [slot,inserted] = state.character_models.try_emplace(model);
    if (!inserted) throw std::invalid_argument("character model already loaded");
    try {
        if (mesh.parts.empty()) {
            candidate.parts.push_back({"body",-1,glm::mat4(1),{0,0,0},{1,0,0},state.modern->CreateCharacterMesh(mesh)});
        } else for (const auto& part : mesh.parts) {
            CharacterMeshData geometry;
            geometry.vertices = part.vertices;
            // Bracken stores linear colors. Only Vulkan's fixed-light path expects display values.
            if (scene_lighting && state.backend == Rendering::Backend::Vulkan) {
                for (auto& vertex : geometry.vertices) {
                    for (int i = 0; i < 3; ++i) {
                        auto& c = vertex.color[i];
                        c = std::clamp(c <= .0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - .055f, 0.f, 1.f);
                    }
                }
            }
            Impl::CharacterPartResource resource{part.name,part.parent,part.local_transform,part.pivot,part.rotation_axis,{}};
            resource.mesh = state.modern->CreateCharacterMesh(geometry);
            candidate.parts.push_back(std::move(resource));
        }
        slot->second = std::move(candidate);
    } catch (...) {
        const auto failure = std::current_exception();
        state.character_models.erase(slot);
        for (const auto& part : candidate.parts) {
            try { state.modern->DestroyCharacterMesh(part.mesh); }
            catch (...) { state.operations_allowed = false; }
        }
        std::rethrow_exception(failure);
    }
}
void GameRenderer::SetCharacterInstances(std::span<const CharacterInstance> instances) {
    auto& state = *impl_;
    if (!state.modern && !instances.empty()) throw std::invalid_argument("character display requires a modern renderer");
    std::vector<Rendering::CharacterDraw> candidate;
    candidate.reserve(instances.size());
    auto poses = state.poses;
    std::vector<ECS::EntityId> active;
    active.reserve(instances.size());
    for (const auto& instance : instances) {
        const auto found = state.character_models.find(instance.model);
        if (found == state.character_models.end()) throw std::invalid_argument("unknown character model");
        auto transform = glm::translate(glm::mat4(1), instance.position);
        // GLB +Z forward maps to the simulation yaw's XZ forward vector.
        transform = glm::rotate(transform, glm::radians(90.0f - instance.yaw_degrees), glm::vec3(0, 1, 0));
        const auto pose = poses.Update({instance.session_id,instance.advance_id,instance.entity,
                                        instance.horizontal_distance,instance.action});
        active.push_back(instance.entity);
        const auto& parts = found->second.parts;
        std::vector<glm::mat4> transforms(parts.size());
        std::vector<bool> ready(parts.size());
        const auto compose = [&](auto&& self, std::size_t index) -> const glm::mat4& {
            if (ready[index]) return transforms[index];
            const auto& part = parts[index];
            auto local = glm::translate(part.local_transform,part.pivot);
            local = glm::rotate(local,pose.Angle(part.name),part.rotation_axis);
            local = glm::translate(local,-part.pivot);
            transforms[index] = part.parent<0 ? transform*local : self(self,static_cast<std::size_t>(part.parent))*local;
            ready[index] = true;
            return transforms[index];
        };
        for (std::size_t index=0;index<parts.size();++index)
            candidate.push_back({parts[index].mesh, compose(compose,index), false, found->second.scene_lighting});
    }
    poses.Retain(active);
    state.characters.swap(candidate);
    state.poses = std::move(poses);
}
void GameRenderer::SetDrops(std::span<const Simulation::ItemDrop> piles) {
    auto& state = *impl_;
    if (!state.modern) return;
    StopOnFailure guard{state.operations_allowed};
    state.drops.clear();
    state.drops.reserve(piles.size());
    for (const auto& pile : piles) {
        auto& handle = state.drop_meshes[pile.item.id];
        if (handle.IsNull()) handle = state.modern->CreateCharacterMesh(DropMesh(pile.item.id));
        const auto model = glm::translate(glm::mat4(1),pile.position);
        state.drops.push_back({handle,glm::rotate(model,.52f,glm::vec3(0,1,0))});
    }
}
void GameRenderer::SetDemoOverlay(const DemoOverlayData& overlay) {
    ValidateDemoOverlay(overlay);
    auto& state = *impl_;
    if (!state.modern) throw std::invalid_argument("demo overlay requires a modern renderer");
    if (std::any_of(state.rectangles.begin(),state.rectangles.end(),[](auto handle) { return handle.IsNull(); })) {
        constexpr glm::vec3 colors[]{{.035f,.055f,.08f},{.14f,.2f,.25f},{.2f,.8f,.65f}};
        for (std::size_t index=0;index<3;++index) {
            if (state.rectangles[index].IsNull())
                state.rectangles[index] = state.modern->CreateCharacterMesh(DemoRectangle(colors[index]));
        }
    }
    const auto ensure = [&](const std::string& text) {
        for (unsigned char value : text) {
            if (value==' ') continue;
            const char key = value>='a' && value<='z' ? static_cast<char>(value-'a'+'A') : static_cast<char>(value);
            if (!state.glyphs.contains(key)) {
                const auto handle = state.modern->CreateCharacterMesh(DemoGlyph(key));
                try { state.glyphs.emplace(key,handle); }
                catch (...) { state.modern->DestroyCharacterMesh(handle); throw; }
            }
        }
    };
    ensure(overlay.title); ensure(overlay.state);
    ensure("SPACE START/PAUSE   Q RESTART   E SCENE");
    for (const auto& row : overlay.rows) ensure(row.label);
    state.overlay = overlay;
}
void GameRenderer::SetInventoryMesh(const CharacterMeshData& mesh) {
    auto& state = *impl_;
    StopOnFailure guard{state.operations_allowed};
    const auto previous = state.inventory;
    state.inventory = state.modern->CreateCharacterMesh(mesh);
    if (!previous.IsNull()) state.modern->DestroyCharacterMesh(previous);
}
void GameRenderer::ClearDemoOverlay() { impl_->overlay.reset(); }
void GameRenderer::ReleaseWorld(std::uint64_t identity) {
    if (Modern()) {
        impl_->draws.clear();
        impl_->drops.clear();
        impl_->cache->ReleaseWorld(identity);
    }
}
void GameRenderer::Resize() {
    if (!Modern()) return;
    auto& state = *impl_;
    StopOnFailure guard{state.operations_allowed};
    const Rendering::Extent2D extent{
        state.window.Minimized() ? 0u : static_cast<std::uint32_t>(std::max(state.window.Width(), 0)),
        state.window.Minimized() ? 0u : static_cast<std::uint32_t>(std::max(state.window.Height(), 0))};
    if (state.extent_pending || extent.width != state.extent.width || extent.height != state.extent.height) {
        try { state.modern->Resize(extent); }
        catch (const Rendering::RenderError& error) {
            if (error.BackendName() != "Vulkan" || error.Operation() != "Resize" ||
                error.Category() != Rendering::RenderErrorCategory::InvalidState || error.Diagnostic() != "surface_extent_pending") throw;
            state.extent_pending = true;
            state.window.WaitEvents(.01);
            return;
        }
        state.extent = extent;
        state.extent_pending = false;
    }
}
GameFrame GameRenderer::Render(std::uint64_t frame_id, const Simulation::PlayerView& camera,
    std::optional<glm::vec3> selection, bool screenshot, float animation_time_seconds,
    float render_distance_blocks, float eye_sky_brightness) {
    SYMOCRAFT_PROFILE_ZONE("renderer.frame_cpu");
    auto& state = *impl_;
    StopOnFailure guard{state.operations_allowed};
    GameFrame output;
    if (Modern()) {
        Resize();
        if (state.extent_pending) {
            output.result.frame_id = frame_id;
            output.result.skip_reason = Rendering::FrameSkipReason::Occluded;

            return output;
        }
        Rendering::FrameInput frame;
        frame.frame_id = frame_id;
        frame.camera = ToRendererCamera(camera);
        frame.animation_time_seconds = animation_time_seconds;
        frame.render_distance_blocks = render_distance_blocks;
        frame.eye_sky_brightness = eye_sky_brightness;
        frame.draws = state.draws;
        auto characters = state.characters;
        characters.insert(characters.end(),state.drops.begin(),state.drops.end());
        if (state.overlay && !state.extent.IsSuspended()) {
            const float width = static_cast<float>(state.extent.width);
            const float height = static_cast<float>(state.extent.height);
            float panel_height=104;
            for (const auto& row : state.overlay->rows)
                panel_height+=static_cast<float>(std::max<std::size_t>(1,(row.label.size()+45)/46))*18+(row.progress ? 18 : 6);
            const float scale = std::min({1.f,width/614.f,height/(panel_height+24)});
            const auto draw = [&](Rendering::CharacterMeshHandle mesh, float x,float y,float w,float h,float depth) {
                glm::mat4 matrix(1);
                matrix[0][0]=2*w*scale/width; matrix[1][1]=-2*h*scale/height;
                matrix[3][0]=-1+2*x*scale/width; matrix[3][1]=1-2*y*scale/height;
                matrix[3][2]=depth;
                characters.push_back({mesh,matrix,true});
            };
            const auto text = [&](const std::string& value,float x,float y) {
                std::size_t count=0;
                for (unsigned char letter : value) {
                    if (count>=46) break;
                    if (letter!=' ') {
                        const char key=letter>='a' && letter<='z' ? static_cast<char>(letter-'a'+'A') : static_cast<char>(letter);
                        draw(state.glyphs.at(key),x+static_cast<float>(count)*12,y,2,2,.0001f);
                    }
                    ++count;
                }
            };
            draw(state.rectangles[0],12,12,590,panel_height,.0003f);
            text(state.overlay->title,24,24);
            text("SPACE START/PAUSE   Q RESTART   E SCENE",24,48);
            text(state.overlay->state,24,72);
            float y=104;
            for (const auto& row : state.overlay->rows) {
                const auto lines=std::max<std::size_t>(1,(row.label.size()+45)/46);
                for (std::size_t line=0;line<lines;++line) text(row.label.substr(line*46,46),24,y+static_cast<float>(line)*18);
                y+=static_cast<float>(lines)*18;
                if (row.progress) {
                    draw(state.rectangles[1],24,y+2,560,8,.0002f);
                    if (*row.progress>0) draw(state.rectangles[2],24,y+2,560*(*row.progress),8,.0001f);
                }
                y+=row.progress ? 18 : 6;
            }
        }
        if (!state.inventory.IsNull() && !state.extent.IsSuspended()) {
            glm::mat4 pixels(1);
            pixels[0][0] = 2.f / state.extent.width;
            pixels[1][1] = -2.f / state.extent.height;
            pixels[3][0] = -1;
            pixels[3][1] = 1;
            characters.push_back({state.inventory, pixels, true});
        }
        frame.characters = characters;
        if (selection) frame.selection = Rendering::SelectionBox{glm::floor(*selection), glm::floor(*selection) + glm::vec3(1.0f)};
        frame.request_screenshot = screenshot;
        output.result = state.modern->Render(frame);
        if (output.result.skip_reason == Rendering::FrameSkipReason::ZeroExtent) state.extent = {};

        return output;
    }
#ifdef SYMOCRAFT_APP_OPENGL
    Renderer::SetViewport(state.window.Width(), state.window.Height());
    Renderer::SetSelection(selection);
    Renderer::Render({glm::perspectiveRH_NO(glm::radians(camera.fov), state.window.GetAspectRatio(), camera.near_plane, camera.far_plane),
                      glm::lookAtRH(camera.position, camera.position + camera.forward, camera.up)});

    Renderer::Present(state.window);

    output.result.frame_id = frame_id;
    output.result.status = Rendering::FrameStatus::Presented;
    return output;
#else
    throw std::logic_error("GameRenderer has no accepted modern backend");
#endif
}
void GameRenderer::Capture(std::uint64_t frame_id, const Simulation::PlayerView& camera,
    std::optional<glm::vec3> selection, const std::filesystem::path& path, float animation_time_seconds,
    float render_distance_blocks, float eye_sky_brightness) {
#ifdef SYMOCRAFT_APP_OPENGL
    if (!Modern()) {
        Renderer::SetSelection(selection);
        Renderer::Render({glm::perspectiveRH_NO(glm::radians(camera.fov), impl_->window.GetAspectRatio(), camera.near_plane, camera.far_plane),
                          glm::lookAtRH(camera.position, camera.position + camera.forward, camera.up)});
        Renderer::CaptureFramebuffer(impl_->window.Width(), impl_->window.Height(), path);
        return;
    }
#endif
    const auto frame = Render(frame_id, camera, selection, true, animation_time_seconds, render_distance_blocks, eye_sky_brightness);
    if (!frame.result.screenshot) throw std::runtime_error("modern renderer diagnostic frame did not produce a screenshot");
    const auto& image = *frame.result.screenshot;
    constexpr auto encoder_limit = static_cast<std::uint32_t>(std::numeric_limits<int>::max());
    if (image.extent.width > encoder_limit || image.extent.height > encoder_limit)
        throw std::length_error("screenshot exceeds PNG encoder dimensions");
    Assets::WritePng(path, static_cast<int>(image.extent.width), static_cast<int>(image.extent.height), 4, image.pixels);
}
ShutdownReport GameRenderer::Shutdown() {
    if (!impl_) return {};
    auto& state = *impl_;
    if (state.stopped) {
        if (!state.shutdown.Succeeded()) throw ShutdownError(state.shutdown);
        return state.shutdown;
    }
    state.stopped = true;
    auto& report = state.shutdown;
    if (state.modern) {
        if (state.operations_allowed) {
            report.Attempt(ShutdownStep::MeshBindings, state.cache != nullptr, [&] {
                state.cache->ReleaseAll();
                for (const auto& [model, resource] : state.character_models)
                    for (const auto& part : resource.parts) state.modern->DestroyCharacterMesh(part.mesh);
                state.character_models.clear();
                state.drops.clear();
                for (const auto& [id,handle] : state.drop_meshes) state.modern->DestroyCharacterMesh(handle);
                state.drop_meshes.clear();
                if (!state.inventory.IsNull()) state.modern->DestroyCharacterMesh(state.inventory);
                for (const auto& [glyph,handle] : state.glyphs) state.modern->DestroyCharacterMesh(handle);
                state.glyphs.clear();
                for (auto& handle : state.rectangles) {
                    if (!handle.IsNull()) state.modern->DestroyCharacterMesh(handle);
                    handle={};
                }
            });
            report.Attempt(ShutdownStep::Texture, !state.atlas.IsNull(), [&] { state.modern->DestroyTextureArray(state.atlas); });
        } else {
            if (state.cache) report.Unavailable(ShutdownStep::MeshBindings);
            if (!state.atlas.IsNull()) report.Unavailable(ShutdownStep::Texture);
        }
        report.Attempt(ShutdownStep::Renderer, true, [&] { state.modern->Shutdown(); });
        if (report.items[static_cast<std::size_t>(ShutdownStep::Renderer)].fact == ReleaseFact::Released) {
            for (auto step : {ShutdownStep::MeshBindings, ShutdownStep::Texture}) {
                auto& item = report.items[static_cast<std::size_t>(step)];
                if (item.fact == ReleaseFact::Unavailable) item.fact = ReleaseFact::Released;
            }
        }
        state.draws.clear();
        state.characters.clear();
        state.character_models.clear();
        state.glyphs.clear();
        state.rectangles={};
        state.overlay.reset();
        state.poses.Clear();
        state.cache.reset();
        state.modern.reset();
    }
#ifdef SYMOCRAFT_APP_OPENGL
    else {

        report.Attempt(ShutdownStep::Renderer, std::exchange(state.legacy_started, false), [] { Renderer::Free(); });
    }
#endif
    if (!report.Succeeded()) throw ShutdownError(report);
    return report;
}
}
