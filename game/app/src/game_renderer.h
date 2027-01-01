#pragma once

#include <symocraft/renderer/types.h>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include "shutdown_report.h"
#include "character_pose.h"
#include "demo_overlay.h"

namespace SymoCraft {
class Camera;
class Window;
enum class WindowMode : std::uint8_t;
struct StartupOptions;
namespace World { class VoxelWorld; }
namespace Simulation { struct PlayerView; struct ItemDrop; }

namespace Application::Detail {
struct MeshUpload {
    std::uint64_t bytes{}, calls{};
};

struct CharacterInstance {
    std::string model;
    glm::vec3 position{0.0f};
    float yaw_degrees{};
    std::uint64_t session_id{}, advance_id{};
    ECS::EntityId entity;
    double horizontal_distance{};
    Simulation::ActionSnapshot action;
};

struct GameFrame {
    Rendering::FrameResult result;
};

WindowMode SelectWindowMode(const StartupOptions& options);
void AttachRendererContext(Window& window, const StartupOptions& options);

// One gameplay loop; this adapter contains only the transitional rendering differences.
class GameRenderer final {
public:
    GameRenderer(Window& window, const StartupOptions& options);
    ~GameRenderer() noexcept;
    GameRenderer(const GameRenderer&) = delete;
    GameRenderer& operator=(const GameRenderer&) = delete;

    bool Modern() const noexcept;
    Rendering::Backend Backend() const noexcept;
    std::string ProfilingIdentity() const;
    std::uint16_t LoadAtlas(const std::filesystem::path& path);
    void LoadCharacter(const std::string& model, const std::filesystem::path& path, bool scene_lighting = false);
    void SetCharacterInstances(std::span<const CharacterInstance> instances);
    void SetDrops(std::span<const Simulation::ItemDrop> piles);
    void SetDemoOverlay(const DemoOverlayData& overlay);
    void ClearDemoOverlay();
    void SetInventoryMesh(const CharacterMeshData& mesh);
    MeshUpload Synchronize(const World::VoxelWorld& world);
    void ReleaseWorld(std::uint64_t identity);
    void Resize();
    GameFrame Render(std::uint64_t frame_id, const Simulation::PlayerView& camera,
                     std::optional<glm::vec3> selection, bool screenshot = false, float animation_time_seconds = 0.0f,
                     float render_distance_blocks = 160.0f, float eye_sky_brightness = 1.0f);
    void Capture(std::uint64_t frame_id, const Simulation::PlayerView& camera,
                 std::optional<glm::vec3> selection, const std::filesystem::path& path, float animation_time_seconds = 0.0f,
                     float render_distance_blocks = 160.0f, float eye_sky_brightness = 1.0f);
    ShutdownReport Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
}
