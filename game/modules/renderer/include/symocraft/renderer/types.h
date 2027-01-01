#pragma once

#include "symocraft/scene/mesh.h"
#include "symocraft/scene/character_mesh.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace SymoCraft::Rendering {

enum class Backend { OpenGL, D3D12, Vulkan };
enum class PixelFormat { RGBA8 };
enum class ColorSpace { Linear, SRGB };

using PipelineConstants = std::array<std::array<float, 4>, 6>;

struct RendererConfig {
    Backend backend = Backend::D3D12;
    bool vsync = true;
    std::uint32_t requested_samples = 1;
    bool enable_validation = true;
    std::filesystem::path shader_asset_root;
    std::chrono::milliseconds wait_timeout{2500};
    std::string pipeline_preset; // Empty selects the default declared by the package.
};

struct TextureArrayData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t layers = 0;
    PixelFormat format = PixelFormat::RGBA8;
    ColorSpace color_space = ColorSpace::Linear;
    // Top-left RGBA8 rows, tightly packed, followed by ascending layers.
    std::vector<std::uint8_t> pixels;
};

struct Extent2D {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    [[nodiscard]] bool IsSuspended() const noexcept { return width == 0 || height == 0; }
    [[nodiscard]] double AspectRatio() const {
        if (IsSuspended()) throw std::invalid_argument("zero extent has no aspect ratio");
        return static_cast<double>(width) / height;
    }
};

struct CameraParameters {
    glm::vec3 position{0.0f, 0.0f, 0.0f};
    glm::vec3 forward{0.0f, 0.0f, -1.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    float vertical_fov_radians = std::numbers::pi_v<float> / 3.0f;
    float near_plane = 0.1f;
    float far_plane = 1000.0f;
};

namespace Detail {
class ResourceRegistry;
struct MeshTag;
struct TextureArrayTag;
struct CharacterMeshTag;
}

template <class Tag>
class ResourceHandle final {
public:
    ResourceHandle() = default;
    [[nodiscard]] bool IsNull() const noexcept { return owner_ == 0; }
    friend bool operator==(const ResourceHandle&, const ResourceHandle&) = default;

private:
    friend class Detail::ResourceRegistry;
    ResourceHandle(std::uint64_t owner, std::size_t slot, std::uint64_t generation)
        : owner_(owner), slot_(slot), generation_(generation) {}

    std::uint64_t owner_ = 0;
    std::size_t slot_ = 0;
    std::uint64_t generation_ = 0;
};

using MeshHandle = ResourceHandle<Detail::MeshTag>;
using TextureArrayHandle = ResourceHandle<Detail::TextureArrayTag>;
using CharacterMeshHandle = ResourceHandle<Detail::CharacterMeshTag>;

struct CharacterDraw {
    CharacterMeshHandle mesh;
    glm::mat4 object_transform{1.0f};
    // Clip-space geometry for the application's small demo overlay.
    bool screen_space = false;
    // Opt in to the scene lighting and shadow passes for world-space geometry.
    bool scene_lighting = false;
};

struct MeshDraw {
    MeshHandle mesh;
    TextureArrayHandle texture_array;
    // Scene mesh positions already use world space.
    glm::mat4 object_transform{1.0f};
};

struct SelectionBox {
    glm::vec3 minimum{0.0f};
    glm::vec3 maximum{1.0f};
};

struct FrameInput {
    std::uint64_t frame_id = 0;
    CameraParameters camera;
    std::span<const MeshDraw> draws;
    std::optional<SelectionBox> selection;
    bool request_screenshot = false;
    // Elapsed active scene time in seconds. Keeping it fixed makes a frame reproducible.
    float animation_time_seconds = 0.0f;
    // Supplied values override the selected package constants for this frame.
    std::optional<PipelineConstants> pipeline_constants;
    // Scene visibility radius in blocks, distinct from the projection's far clip.
    float render_distance_blocks = 160.0f;
    // Normalized sky light reaching the camera's voxel.
    float eye_sky_brightness = 1.0f;
    std::span<const CharacterDraw> characters;
};

enum class FrameStatus { Presented, Skipped };
enum class FrameSkipReason { None, ZeroExtent, Occluded };

struct FrameStatistics {
    std::uint64_t upload_bytes = 0;
    std::uint64_t draw_calls = 0;
    std::uint64_t drawn_vertices = 0;
};

struct Screenshot {
    Extent2D extent;
    // Owned top-left, tightly packed RGBA8 rows.
    std::vector<std::uint8_t> pixels;
};

struct FrameResult {
    std::uint64_t frame_id = 0;
    FrameStatus status = FrameStatus::Skipped;
    FrameSkipReason skip_reason = FrameSkipReason::None;
    FrameStatistics statistics;
    std::optional<Screenshot> screenshot;
};

enum class PresentMode { Unknown, Immediate, Fifo, Mailbox };

struct RendererCapabilities {
    bool texture_arrays = false;
    bool selection_boxes = false;
    bool screenshots = false;
};

struct RendererInfo {
    Backend backend = Backend::D3D12;
    std::string device_name;
    std::string device_identity;
    std::string driver_version;
    std::string api_version;
    std::string framebuffer_format;
    Extent2D framebuffer_extent;
    std::uint32_t actual_samples = 0;
    PresentMode actual_present_mode = PresentMode::Unknown;
    bool validation_enabled = false;
    RendererCapabilities capabilities;
};

} // namespace SymoCraft::Rendering
