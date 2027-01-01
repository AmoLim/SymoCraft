#include <symocraft/profiling/profiling.h>
#include "debug_markers.h"
#include "d3d12_backend.h"
#include "diagnostic_access.h"
#include "srv_binding_cache.h"

#include "pipeline.h"
#include "native_bridge.h"
#include "symocraft/renderer/error.h"

#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/matrix.hpp>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>
#include <tuple>
#include <utility>

namespace SymoCraft::Rendering::Detail {
namespace {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
constexpr UINT FrameCount = 3;
constexpr DXGI_FORMAT StorageFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT ColorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT SrgbTextureFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr DXGI_FORMAT DepthFormat = DXGI_FORMAT_D32_FLOAT;
constexpr DXGI_FORMAT LinearFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr UINT LinearImageCount = 4; // Full scene, full processed color, two reduced filter surfaces.

constexpr UINT LinearIndex(Pipeline::Target target) {
    return static_cast<UINT>(target) - static_cast<UINT>(Pipeline::Target::LinearSceneDepth);
}

Extent2D FilterExtent(Extent2D extent) {
    return {(extent.width + 3) / 4, (extent.height + 1) / 2};
}

struct EventHandle {
    HANDLE value = nullptr;
    ~EventHandle() noexcept { Reset(); }
    void Reset() noexcept { if (value) CloseHandle(std::exchange(value, nullptr)); }
};

std::string Hex(HRESULT value) {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::uppercase << static_cast<std::uint32_t>(value);
    return stream.str();
}

std::string Utf8(const wchar_t* value) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return "<unavailable>";
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}

D3D12_HEAP_PROPERTIES Heap(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES value{};
    value.Type = type;
    value.CreationNodeMask = value.VisibleNodeMask = 1;
    return value;
}

D3D12_RESOURCE_DESC Buffer(UINT64 bytes) {
    D3D12_RESOURCE_DESC value{};
    value.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    value.Width = bytes;
    value.Height = 1;
    value.DepthOrArraySize = value.MipLevels = 1;
    value.SampleDesc.Count = 1;
    value.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return value;
}

D3D12_RESOURCE_DESC Texture(Extent2D extent, UINT16 layers, DXGI_FORMAT format,
                           UINT samples = 1, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_RESOURCE_DESC value{};
    value.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    value.Width = extent.width;
    value.Height = extent.height;
    value.DepthOrArraySize = layers;
    value.MipLevels = 1;
    value.Format = format;
    value.SampleDesc.Count = samples;
    value.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    value.Flags = flags;
    return value;
}

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                                  D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

struct IdLess {
    bool operator()(BackendResourceId a, BackendResourceId b) const noexcept {
        return std::tie(a.owner, a.slot, a.generation) < std::tie(b.owner, b.slot, b.generation);
    }
};

struct MeshResource {
    ComPtr<ID3D12Resource> buffer;
    std::shared_ptr<D3D12DiagnosticAccess> diagnostic;
    UINT64 allocated_bytes = 0;
    UINT vertices = 0;
    UINT bytes = 0;
    std::array<double, 3> max_coordinate{};
    ~MeshResource() {
        buffer.Reset();
        if (allocated_bytes && diagnostic) {
            ++diagnostic->mesh_buffers_released;
            diagnostic->live_resource_bytes -= allocated_bytes;
        }
    }
};

struct TextureResource {
    ComPtr<ID3D12Resource> texture;
    std::shared_ptr<D3D12DiagnosticAccess> diagnostic;
    UINT64 allocated_bytes = 0;
    DXGI_FORMAT format = StorageFormat;
    UINT layers = 0;
    ~TextureResource() {
        texture.Reset();
        if (allocated_bytes && diagnostic) {
            ++diagnostic->textures_released;
            diagnostic->live_resource_bytes -= allocated_bytes;
        }
    }
};

struct FrameContext {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12DescriptorHeap> descriptors;
    SrvBindingCache srv_bindings;
    ComPtr<ID3D12Resource> selection;
    ComPtr<ID3D12Resource> screenshot;
    ComPtr<ID3D12Resource> temporal_uniforms;
    std::vector<std::shared_ptr<MeshResource>> mesh_refs;
    std::vector<std::shared_ptr<TextureResource>> texture_refs;
    std::vector<std::shared_ptr<MeshResource>> character_refs;
    UINT64 fence = 0;
};

struct AuxiliaryTarget {
    ComPtr<ID3D12Resource> color, depth;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{}, dsv{};
    Extent2D extent{};
    std::array<float, 4> clear_color{};
    float clear_depth = 1.0f;
};

std::size_t AuxiliaryIndex(Pipeline::Target target) {
    return target == Pipeline::Target::Aux2FloatDepth ? 1 : 0;
}

// Single-queue history is shared by successive frames. The SRV heaps are per
// frame slot so a queued command list always retains its original descriptors.
struct HistoryResources {
    std::array<ComPtr<ID3D12Resource>,2> values;
    ComPtr<ID3D12Resource> front_depth, opaque_depth, scene_color;
    ComPtr<ID3D12Resource> post_color;
    std::array<ComPtr<ID3D12Resource>, LinearImageCount> linear;
    std::array<ComPtr<ID3D12Resource>,2> temporal_color;
};

struct NativeQuarantine {
    ComPtr<IDXGIFactory6> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12InfoQueue> diagnostics;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain3> swapchain;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> rtv_heap, dsv_heap;
    D3D12::PipelineSet pipelines;
    std::array<ComPtr<ID3D12Resource>, FrameCount> backbuffers, depth, color;
    std::array<AuxiliaryTarget, 2> auxiliary;
    HistoryResources history;
    std::array<FrameContext, FrameCount> frames;
    std::map<BackendResourceId, std::shared_ptr<MeshResource>, IdLess> meshes;
    std::map<BackendResourceId, std::shared_ptr<TextureResource>, IdLess> textures;
    std::map<BackendResourceId, std::shared_ptr<MeshResource>, IdLess> characters;
    ComPtr<ID3D12CommandAllocator> upload_allocator;
    ComPtr<ID3D12GraphicsCommandList> upload_commands;
    ComPtr<ID3D12Resource> pending_texture, pending_upload;
    EventHandle completion, latency;
};

float GpuFloat(double value, const char* input) {
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
        throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Render",
                          "finite CPU input produces an unrepresentable GPU float", {}, input);
    const auto narrowed = static_cast<float>(value);
    if (!std::isfinite(narrowed))
        throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Render",
                          "GPU float conversion is not finite", {}, input);
    return narrowed;
}

glm::mat4 GpuMatrix(const glm::dmat4& matrix, const char* input) {
    glm::mat4 result{1.0f};
    for (glm::length_t column = 0; column < 4; ++column)
        for (glm::length_t row = 0; row < 4; ++row)
            result[column][row] = GpuFloat(matrix[column][row], input);
    return result;
}

void ValidateGpuPosition(const glm::mat4& matrix, const std::array<double, 3>& max_coordinate,
                         const char* input) {
    // An otherwise finite matrix can overflow float shader products/sums.
    // The absolute bound also excludes cancellation through infinite products.
    for (glm::length_t row = 0; row < 4; ++row) {
        double bound = std::abs(static_cast<double>(matrix[3][row]));
        for (glm::length_t axis = 0; axis < 3; ++axis)
            bound += std::abs(static_cast<double>(matrix[axis][row])) * max_coordinate[axis];
        if (!std::isfinite(bound) || bound > static_cast<double>(std::numeric_limits<float>::max()) * 0.999999)
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Render",
                              "finite CPU input may overflow float shader position arithmetic", {}, input);
    }
}

struct CameraMatrices {
    glm::dmat4 projection{1.0};
    glm::dmat4 view{1.0};
    std::array<glm::vec4, 3> view_rays;
};

CameraMatrices CameraMatrix(const CameraParameters& camera, Extent2D extent) {
    const glm::dvec3 forward = glm::normalize(glm::dvec3(camera.forward));
    const glm::dvec3 side = glm::normalize(glm::cross(forward, glm::normalize(glm::dvec3(camera.up))));
    const glm::dvec3 up = glm::cross(side, forward);
    const glm::dvec3 eye{camera.position};
    glm::dmat4 view{1.0};
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        view[axis][0] = side[axis];
        view[axis][1] = up[axis];
        view[axis][2] = -forward[axis];
    }
    // Do not form eye + forward: a finite, distant eye can erase that direction.
    view[3][0] = -glm::dot(side, eye);
    view[3][1] = -glm::dot(up, eye);
    view[3][2] = glm::dot(forward, eye);
    const auto projection = glm::perspectiveRH_ZO(static_cast<double>(camera.vertical_fov_radians),
                                                  extent.AspectRatio(), static_cast<double>(camera.near_plane),
                                                  static_cast<double>(camera.far_plane));
    // Convert clip-space x/y to world directions without introducing eye translation.
    return {projection, view, {glm::vec4(glm::vec3(side / projection[0][0]), 0.0f),
                               glm::vec4(glm::vec3(up / projection[1][1]), 0.0f),
                               glm::vec4(glm::vec3(forward), 0.0f)}};
}

class D3D12Backend final : public RenderBackend {
public:
    D3D12Backend(Window& window, const RendererConfig& config,
                 std::shared_ptr<D3D12DiagnosticAccess> diagnostic = {})
        : config_(config), diagnostic_(std::move(diagnostic)) {
        try {
            Initialize(window);
            if (diagnostic_) {
                diagnostic_->device = device_;
                diagnostic_->queue = queue_;
                diagnostic_->completion = fence_;
                if (diagnostic_->on_initialized) diagnostic_->on_initialized(*diagnostic_);
            }
        }
        catch (...) { ShutdownNoexcept(); throw; }
    }
    ~D3D12Backend() noexcept override { ShutdownNoexcept(); }

    RendererInfo GetInfo() const override { return info_; }
    void CreateMesh(BackendResourceId id, std::shared_ptr<const MeshData> data) override;
    void UpdateMesh(BackendResourceId id, std::shared_ptr<const MeshData> data) override;
    void DestroyMesh(BackendResourceId id) override;
    void CreateCharacterMesh(BackendResourceId id, std::shared_ptr<const CharacterMeshData> data) override;
    void DestroyCharacterMesh(BackendResourceId id) override;
    void CreateTextureArray(BackendResourceId id, std::shared_ptr<const TextureArrayData> data) override;
    void DestroyTextureArray(BackendResourceId id) override;
    FrameResult Render(const PreparedFrame& input) override;
    void Resize(Extent2D extent) override;
    void SetVSync(bool enabled) override;
    void Shutdown() override;
    void ShutdownNoexcept() noexcept override;

private:
    template<class F> decltype(auto) Operation(const char* name, F&& action) {
        RequireRunning(name);
        irreversible_ = false;
        try { return std::forward<F>(action)(); }
        catch (const RenderError& error) {
            if (error.Category() == RenderErrorCategory::DeviceLost ||
                error.Category() == RenderErrorCategory::Timeout ||
                error.Category() == RenderErrorCategory::SubmissionFailure ||
                error.Category() == RenderErrorCategory::InitializationFailure)
                failed_ = true;
            if (irreversible_ && error.Category() != RenderErrorCategory::DeviceLost &&
                error.Category() != RenderErrorCategory::Timeout &&
                error.Category() != RenderErrorCategory::SubmissionFailure) {
                failed_ = true;
                throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", name,
                                  error.what(), error.NativeCode(), error.Diagnostic());
            }
            throw;
        } catch (const std::bad_alloc&) {
            if (irreversible_) failed_ = true;
            throw RenderError(irreversible_ ? RenderErrorCategory::SubmissionFailure
                                           : RenderErrorCategory::AllocationFailure,
                              "D3D12", name, "CPU allocation failed");
        } catch (const std::exception& error) {
            if (irreversible_) failed_ = true;
            throw RenderError(irreversible_ ? RenderErrorCategory::SubmissionFailure
                                           : RenderErrorCategory::InvalidInput,
                              "D3D12", name, error.what());
        } catch (...) {
            failed_ = true;
            throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", name,
                              "unknown backend failure");
        }
    }

    void Initialize(Window& window);
    void SelectDevice();
    void CreateSwapchain(Extent2D extent);
    void CreateSizeResources(Extent2D extent);
    std::array<ComPtr<ID3D12Resource>, FrameCount> MakeDepth(Extent2D extent);
    std::array<ComPtr<ID3D12Resource>, FrameCount> MakeColor(Extent2D extent);
    ComPtr<ID3D12Resource> MakeDepthTexture(Extent2D extent, UINT samples, float clear_depth);
    ComPtr<ID3D12Resource> MakeColorTexture(Extent2D extent, UINT samples, D3D12_RESOURCE_STATES initial_state,
                                          DXGI_FORMAT format, const std::array<float, 4>& clear_color);
    std::array<AuxiliaryTarget, 2> MakeAuxiliaryTargets(Extent2D extent);
    HistoryResources MakeHistoryResources(Extent2D extent);
    void WriteHistoryViews(ID3D12DescriptorHeap* heap, UINT first);
    void UpdateTemporalUniforms(FrameContext& frame, const CameraParameters& camera, Extent2D extent);
    D3D12_CPU_DESCRIPTOR_HANDLE HistoryRtv(UINT index) const;
    D3D12_CPU_DESCRIPTOR_HANDLE LinearRtv(Pipeline::Target target) const {
        return HistoryRtv(pipelines_.HistoryRtvs() + LinearIndex(target));
    }
    void ReleaseSizeResources() noexcept;
    void Check(HRESULT result, const char* operation, bool initializing = false);
    void CheckDebug(const char* operation);
    void RequireRunning(const char* operation) const;
    void WaitFor(UINT64 value, const char* operation);
    void WaitEvent(HANDLE event, const char* operation);
    UINT64 Completed(const char* operation);
    UINT64 Signal(const char* operation);
    Extent2D NativeExtent() const;
    std::shared_ptr<MeshResource> PrepareMesh(const MeshData& data);
    ComPtr<ID3D12Resource> UploadBuffer(const void* bytes, UINT64 size, const char* operation);
    void ClearNative() noexcept;
    bool MayReleaseNative() const noexcept;
    void QuarantineNative() noexcept;

    RendererConfig config_;
    std::shared_ptr<D3D12DiagnosticAccess> diagnostic_;
    RendererInfo info_;
    HWND window_ = nullptr;
    bool failed_ = false;
    bool stopped_ = false;
    bool quarantined_ = false;
    bool irreversible_ = false;
    bool initialized_ = false;
    bool has_native_work_ = false;
    bool unfenced_work_ = false;
    bool tearing_ = false;
    UINT swap_flags_ = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    UINT rtv_stride_ = 0;
    UINT dsv_stride_ = 0;
    UINT srv_stride_ = 0;
    UINT64 next_fence_ = 1;
    UINT64 last_submitted_ = 0;
    ComPtr<IDXGIFactory6> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12InfoQueue> diagnostics_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGISwapChain3> swapchain_;
    ComPtr<ID3D12Fence> fence_;
    ComPtr<ID3D12DescriptorHeap> rtv_heap_;
    ComPtr<ID3D12DescriptorHeap> dsv_heap_;
    D3D12::PipelineSet pipelines_;
    std::array<ComPtr<ID3D12Resource>, FrameCount> backbuffers_;
    std::array<ComPtr<ID3D12Resource>, FrameCount> depth_;
    std::array<ComPtr<ID3D12Resource>, FrameCount> color_;
    // A single direct queue serializes all uses. Resize retires it at the same fence as frame targets.
    std::array<AuxiliaryTarget, 2> auxiliary_;
    HistoryResources history_;
    UINT read_history_ = 0;
    bool clear_history_ = true;
    std::optional<CameraParameters> previous_camera_;
    std::optional<float> last_scene_time_;
    float smooth_frame_time_ = 0;
    UINT frame_counter_ = 0;
    std::array<FrameContext, FrameCount> frames_;
    std::map<BackendResourceId, std::shared_ptr<MeshResource>, IdLess> meshes_;
    std::map<BackendResourceId, std::shared_ptr<TextureResource>, IdLess> textures_;
    std::map<BackendResourceId, std::shared_ptr<MeshResource>, IdLess> characters_;
    EventHandle completion_;
    EventHandle latency_;
    // A submitted texture upload remains owned even when its bounded wait fails.
    ComPtr<ID3D12CommandAllocator> upload_allocator_;
    ComPtr<ID3D12GraphicsCommandList> upload_commands_;
    ComPtr<ID3D12Resource> pending_texture_;
    ComPtr<ID3D12Resource> pending_upload_;
    // Preallocated before Initialize; the catastrophic path must not allocate.
    std::unique_ptr<NativeQuarantine> quarantine_ = std::make_unique<NativeQuarantine>();
};

void D3D12Backend::RequireRunning(const char* operation) const {
    if (failed_ || stopped_)
        throw RenderError(RenderErrorCategory::InvalidState, "D3D12", operation,
                          "backend is failed or stopped; new native operations are forbidden");
}

void D3D12Backend::Check(HRESULT result, const char* operation, bool initializing) {
    if (SUCCEEDED(result)) return;
    const HRESULT removed = device_ ? device_->GetDeviceRemovedReason() : S_OK;
    const bool lost = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
                      result == DXGI_ERROR_DEVICE_HUNG || FAILED(removed);
    const auto category = lost ? RenderErrorCategory::DeviceLost
        : result == E_OUTOFMEMORY && !irreversible_ ? RenderErrorCategory::AllocationFailure
        : initializing || !initialized_ ? RenderErrorCategory::InitializationFailure
        : RenderErrorCategory::SubmissionFailure;
    if (category != RenderErrorCategory::AllocationFailure) failed_ = true;
    throw RenderError(category, "D3D12", operation, "native call failed", Hex(result),
                      "device_removed_reason=" + Hex(removed));
}

void D3D12Backend::CheckDebug(const char* operation) {
    if (!diagnostics_) return;
    if (diagnostic_) ++diagnostic_->info_queue_checks;
    bool violation = false;
    std::ostringstream detail;
    const UINT64 count = diagnostics_->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 index = 0; index < count; ++index) {
        SIZE_T bytes = 0;
        Check(diagnostics_->GetMessage(index, nullptr, &bytes), "InfoQueue.GetMessage(size)");
        std::vector<std::byte> storage(bytes);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        Check(diagnostics_->GetMessage(index, message, &bytes), "InfoQueue.GetMessage");
        const bool bad = message->Severity == D3D12_MESSAGE_SEVERITY_WARNING ||
                         message->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                         message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (bad) {
            if (diagnostic_) {
                if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING) ++diagnostic_->validation_warnings;
                if (message->Severity == D3D12_MESSAGE_SEVERITY_ERROR) ++diagnostic_->validation_errors;
                if (message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION) ++diagnostic_->validation_corruptions;
            }
            violation = true;
            detail << "severity=" << message->Severity << " id=" << message->ID << " text="
                   << std::string_view(message->pDescription, message->DescriptionByteLength) << '\n';
        }
    }
    diagnostics_->ClearStoredMessages();
    if (violation) {
        failed_ = true;
        throw RenderError(initialized_ ? RenderErrorCategory::SubmissionFailure
                                      : RenderErrorCategory::InitializationFailure,
                          "D3D12", operation, "Debug Layer warning/error", "InfoQueue", detail.str());
    }
}

Extent2D D3D12Backend::NativeExtent() const {
    RECT rect{};
    if (!window_ || !IsWindow(window_) || !GetClientRect(window_, &rect))
        throw RenderError(RenderErrorCategory::InvalidState, "D3D12", "NativeExtent",
                          "borrowed native window is unavailable", Hex(HRESULT_FROM_WIN32(GetLastError())));
    if (IsIconic(window_)) return {};
    return {static_cast<std::uint32_t>(std::max<LONG>(0, rect.right - rect.left)),
            static_cast<std::uint32_t>(std::max<LONG>(0, rect.bottom - rect.top))};
}

void D3D12Backend::Initialize(Window& window) {
    if (config_.requested_samples == 0 || config_.requested_samples > 32 ||
        (config_.requested_samples & (config_.requested_samples - 1)) != 0)
        throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Initialize",
                          "D3D12 requires a supported power-of-two MSAA count from 1 to 32");
    if (config_.shader_asset_root.empty())
        throw RenderError(RenderErrorCategory::AssetUnavailable, "D3D12", "Initialize",
                          "shader_asset_root must identify the production DXIL directory");
    window_ = Platform::NativeBridge::GetHandle(window);
    if (!window_ || !IsWindow(window_))
        throw RenderError(RenderErrorCategory::InvalidInput, "D3D12", "Initialize",
                          "a live Native-mode Window is required");
    if (config_.enable_validation) {
        ComPtr<ID3D12Debug> debug;
        Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)), "D3D12GetDebugInterface", true);
        debug->EnableDebugLayer();
    }
    Check(CreateDXGIFactory2(config_.enable_validation ? DXGI_CREATE_FACTORY_DEBUG : 0,
                            IID_PPV_ARGS(&factory_)), "CreateDXGIFactory2", true);
    SelectDevice();
    if (config_.enable_validation)
        Check(device_.As(&diagnostics_), "QueryInterface(ID3D12InfoQueue)", true);
    BOOL supported = FALSE;
    const HRESULT tearing = factory_->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                                          &supported, sizeof(supported));
    tearing_ = SUCCEEDED(tearing) && supported;
    if (!config_.vsync && !tearing_)
        throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Initialize",
                          "VSync-off Immediate mode requires actual DXGI tearing support; no mode fallback");
    if (tearing_) swap_flags_ |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    Check(device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue_)), "CreateCommandQueue", true);
    SYMOCRAFT_D3D12_NAME(queue_.Get(), L"Graphics.Queue");
    Check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "CreateFence", true);
    SYMOCRAFT_D3D12_NAME(fence_.Get(), L"Graphics.RetirementFence");
    completion_.value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!completion_.value) Check(HRESULT_FROM_WIN32(GetLastError()), "CreateEventW", true);

    info_.actual_samples = config_.requested_samples;
    if (info_.actual_samples != 1) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS color{ColorFormat, info_.actual_samples, D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS depth{DepthFormat, info_.actual_samples, D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
        Check(device_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &color, sizeof(color)),
              "CheckFeatureSupport(MSAA color)", true);
        Check(device_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &depth, sizeof(depth)),
              "CheckFeatureSupport(MSAA depth)", true);
        if (!color.NumQualityLevels || !depth.NumQualityLevels)
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Initialize",
                              "requested MSAA count is unsupported by color/depth formats; no silent downgrade",
                              {}, "requested_samples=" + std::to_string(config_.requested_samples));
    }
    pipelines_ = D3D12::CreatePipelines(device_.Get(), config_.shader_asset_root, ColorFormat,
                                      DepthFormat, info_.actual_samples, config_.pipeline_preset);
    D3D12_DESCRIPTOR_HEAP_DESC rtv{};
    rtv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv.NumDescriptors = FrameCount * 2 + pipelines_.AuxiliarySlots() + pipelines_.HistoryRtvs() +
                         (pipelines_.has_linear_scene ? LinearImageCount : 0u);
    Check(device_->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&rtv_heap_)), "CreateDescriptorHeap(RTV)", true);
    D3D12_DESCRIPTOR_HEAP_DESC dsv{};
    dsv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsv.NumDescriptors = FrameCount + pipelines_.AuxiliarySlots();
    Check(device_->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&dsv_heap_)), "CreateDescriptorHeap(DSV)", true);
    rtv_stride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    dsv_stride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    srv_stride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (auto& frame : frames_) {
        Check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator)),
              "CreateCommandAllocator(frame)", true);
        Check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frame.allocator.Get(), nullptr,
                                        IID_PPV_ARGS(&frame.commands)), "CreateCommandList(frame)", true);
        Check(frame.commands->Close(), "Close(initial frame)", true);
        SYMOCRAFT_D3D12_NAME(frame.allocator.Get(), L"Frame.Allocator[" + std::to_wstring(&frame - frames_.data()) + L"]");
        SYMOCRAFT_D3D12_NAME(frame.commands.Get(), L"Frame.Commands[" + std::to_wstring(&frame - frames_.data()) + L"]");
    }
    info_.backend = Backend::D3D12;
    info_.validation_enabled = config_.enable_validation;
    info_.actual_present_mode = config_.vsync ? PresentMode::Fifo : PresentMode::Immediate;
    info_.framebuffer_format = "R8G8B8A8_UNORM RTV / swapchain storage (no output sRGB encode)";
    info_.capabilities.texture_arrays = true;
    info_.capabilities.selection_boxes = true;
    info_.capabilities.screenshots = true;
    info_.framebuffer_extent = NativeExtent();
    if (!info_.framebuffer_extent.IsSuspended()) CreateSwapchain(info_.framebuffer_extent);
    CheckDebug("Initialize");
    initialized_ = true;
}

void D3D12Backend::SelectDevice() {
    std::ostringstream rejected;
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> candidate;
        const HRESULT enumerated = factory_->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                                        IID_PPV_ARGS(&candidate));
        if (enumerated == DXGI_ERROR_NOT_FOUND) break;
        Check(enumerated, "EnumAdapterByGpuPreference", true);
        DXGI_ADAPTER_DESC1 desc{};
        Check(candidate->GetDesc1(&desc), "Adapter.GetDesc1", true);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        ComPtr<ID3D12Device> selected;
        const HRESULT created = D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&selected));
        if (FAILED(created)) {
            rejected << Utf8(desc.Description) << " FL12_0=" << Hex(created) << '\n';
            continue;
        }
        D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_0};
        const HRESULT shader_model = selected->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model));
        if (FAILED(shader_model) || model.HighestShaderModel < D3D_SHADER_MODEL_6_0) {
            rejected << Utf8(desc.Description) << " SM6_0=" << Hex(shader_model) << '\n';
            continue;
        }
        adapter_ = std::move(candidate);
        device_ = std::move(selected);
        const auto actual = device_->GetAdapterLuid();
        if (actual.HighPart != desc.AdapterLuid.HighPart || actual.LowPart != desc.AdapterLuid.LowPart)
            throw RenderError(RenderErrorCategory::InitializationFailure, "D3D12", "SelectDevice",
                              "native device and enumerated adapter LUID differ");
        info_.device_name = Utf8(desc.Description);
        std::ostringstream identity;
        identity << "LUID=" << std::hex << std::setfill('0') << std::setw(8) << static_cast<UINT>(actual.HighPart)
                 << ':' << std::setw(8) << actual.LowPart << " vendor=0x" << desc.VendorId << " device=0x" << desc.DeviceId;
        info_.device_identity = identity.str();
        LARGE_INTEGER driver{};
        Check(adapter_->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver), "CheckInterfaceSupport(driver)", true);
        std::ostringstream version;
        version << HIWORD(driver.HighPart) << '.' << LOWORD(driver.HighPart) << '.'
                << HIWORD(driver.LowPart) << '.' << LOWORD(driver.LowPart);
        info_.driver_version = version.str();
        info_.api_version = "D3D12 FL12_0 / SM6_0 (explicit hardware checks)";
        return;
    }
    throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "SelectDevice",
                      "no hardware adapter supports FL12_0 and SM6_0; software/backend fallback is forbidden",
                      {}, rejected.str());
}

ComPtr<ID3D12Resource> D3D12Backend::MakeDepthTexture(Extent2D extent, UINT samples, float clear_depth) {
    ComPtr<ID3D12Resource> result;
    const auto heap = Heap(D3D12_HEAP_TYPE_DEFAULT);
    const auto desc = Texture(extent, 1, DepthFormat, samples, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    D3D12_CLEAR_VALUE clear{};
    clear.Format = DepthFormat;
    clear.DepthStencil.Depth = clear_depth;
    Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                          &clear, IID_PPV_ARGS(&result)), "CreateResource(depth)");
    return result;
}

ComPtr<ID3D12Resource> D3D12Backend::MakeColorTexture(Extent2D extent, UINT samples, D3D12_RESOURCE_STATES initial_state,
                                                       DXGI_FORMAT format, const std::array<float, 4>& clear_color) {
    ComPtr<ID3D12Resource> result;
    const auto heap = Heap(D3D12_HEAP_TYPE_DEFAULT);
    const auto desc = Texture(extent, 1, format, samples, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    D3D12_CLEAR_VALUE clear{};
    clear.Format = format;
    std::copy(clear_color.begin(), clear_color.end(), clear.Color);
    Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, initial_state,
                                          &clear, IID_PPV_ARGS(&result)), "CreateResource(frame color)");
    return result;
}

std::array<ComPtr<ID3D12Resource>, FrameCount> D3D12Backend::MakeDepth(Extent2D extent) {
    std::array<ComPtr<ID3D12Resource>, FrameCount> result;
    for (auto& depth : result) depth = MakeDepthTexture(extent, info_.actual_samples, pipelines_.clear_depth);
    return result;
}

std::array<ComPtr<ID3D12Resource>, FrameCount> D3D12Backend::MakeColor(Extent2D extent) {
    std::array<ComPtr<ID3D12Resource>, FrameCount> result;
    if (info_.actual_samples > 1) {
        for (auto& color : result)
            color = MakeColorTexture(extent, info_.actual_samples, D3D12_RESOURCE_STATE_RENDER_TARGET, StorageFormat, pipelines_.clear_color);
    }
    return result;
}

std::array<AuxiliaryTarget, 2> D3D12Backend::MakeAuxiliaryTargets(Extent2D extent) {
    std::array<AuxiliaryTarget, 2> targets{};
    auto create = [&](AuxiliaryTarget& target, Extent2D size, DXGI_FORMAT format,
                      const std::array<float, 4>& clear_color, float clear_depth) {
        target.extent = size;
        target.clear_color = clear_color;
        target.clear_depth = clear_depth;
        target.color = MakeColorTexture(size, 1, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, format, clear_color);
        target.depth = MakeDepthTexture(size, 1, clear_depth);
    };
    if (pipelines_.has_aux_target)
        create(targets[0], extent, pipelines_.has_linear_scene ? LinearFormat : ColorFormat, pipelines_.clear_color, pipelines_.clear_depth);
    if (auxiliary_[1].color) {
        // Fixed-size attachments survive swapchain resizes.
        targets[1] = auxiliary_[1];
    } else if (pipelines_.aux2_extent[0]) {
        create(targets[1], {pipelines_.aux2_extent[0], pipelines_.aux2_extent[1]}, DXGI_FORMAT_R32_FLOAT,
               {1.0f, 1.0f, 1.0f, 1.0f}, 1.0f);
    }
    return targets;
}

HistoryResources D3D12Backend::MakeHistoryResources(Extent2D extent) {
    HistoryResources resources;
    constexpr auto read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (pipelines_.has_linear_scene) {
        for (UINT i = 0; i < resources.linear.size(); ++i)
            resources.linear[i] = MakeColorTexture(i < 2 ? extent : FilterExtent(extent),
                i == 0 ? info_.actual_samples : 1u, read, LinearFormat, pipelines_.clear_color);
    }
    if (!pipelines_.has_history && !pipelines_.has_color_history) return resources;
    if (pipelines_.has_history) {
        for (auto& value : resources.values)
            value = MakeColorTexture({1,1}, 1, read, DXGI_FORMAT_R32_FLOAT, {});
    }
    const auto heap = Heap(D3D12_HEAP_TYPE_DEFAULT);
    const auto make_snapshot = [&](DXGI_FORMAT format, ComPtr<ID3D12Resource>& out) {
        const bool depth = format == DXGI_FORMAT_R32_TYPELESS;
        const auto desc = Texture(extent, 1, format, depth ? info_.actual_samples : 1,
                                  depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_NONE);
        Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, read, nullptr,
              IID_PPV_ARGS(&out)), "CreateResource(frame snapshot)");
    };
    make_snapshot(DXGI_FORMAT_R32_TYPELESS, resources.front_depth);
    make_snapshot(DXGI_FORMAT_R32_TYPELESS, resources.opaque_depth);
    make_snapshot(pipelines_.has_linear_scene ? LinearFormat : StorageFormat, resources.scene_color);
    if (pipelines_.has_color_history) {
        make_snapshot(StorageFormat, resources.post_color);
        for (auto& image : resources.temporal_color)
            image = MakeColorTexture(extent, 1, read, DXGI_FORMAT_R16G16B16A16_FLOAT, {});
    }
    return resources;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Backend::HistoryRtv(UINT index) const {
    auto handle = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += (FrameCount * 2 + pipelines_.AuxiliarySlots() + index) * rtv_stride_;
    return handle;
}

void D3D12Backend::WriteHistoryViews(ID3D12DescriptorHeap* heap, UINT first) {
    auto handle = heap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(first) * srv_stride_;
    auto write = [&](ID3D12Resource* resource) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        const auto desc = resource->GetDesc();
        view.Format = desc.Format == DXGI_FORMAT_R32_TYPELESS ? DXGI_FORMAT_R32_FLOAT : desc.Format;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (desc.SampleDesc.Count > 1)
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
        else {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels = 1;
        }
        device_->CreateShaderResourceView(resource, &view, handle);
        handle.ptr += srv_stride_;
    };
    for (const auto& value : history_.values) {
        if (!value) continue;
        write(value.Get());
        write(history_.front_depth.Get());
        write(history_.opaque_depth.Get());
        write(history_.scene_color.Get());
    }
    if (pipelines_.has_color_history) {
        for (const auto& image : history_.temporal_color) {
            write(history_.front_depth.Get());
            write(history_.opaque_depth.Get());
            write(history_.scene_color.Get());
            write(history_.post_color.Get());
            write(image.Get());
        }
    }
    if (pipelines_.has_linear_scene)
        for (UINT i = 1; i < history_.linear.size(); ++i) write(history_.linear[i].Get());
}

// Each swap-chain slot is fenced before the CPU updates its upload buffer.
void D3D12Backend::UpdateTemporalUniforms(FrameContext& frame, const CameraParameters& current, Extent2D extent) {
    struct Uniforms {
        glm::mat4 previous_clip_from_eye;
        glm::vec4 state;
    };
    static_assert(sizeof(Uniforms) == 80);
    auto previous = previous_camera_.value_or(current);
    const auto delta = glm::dvec3(current.position) - glm::dvec3(previous.position);
    const double distance = glm::length(delta);
    // A cut between disjoint view volumes has no sample in common.
    const double largest_ray = std::hypot(1.0, std::hypot(extent.AspectRatio(), 1.0) *
        std::max(std::tan(0.5 * current.vertical_fov_radians), std::tan(0.5 * previous.vertical_fov_radians)));
    const bool valid = previous_camera_.has_value() &&
        distance <= (static_cast<double>(current.far_plane) + previous.far_plane) * largest_ray;
    if (!valid) previous = current;
    auto matrix = CameraMatrix(previous, extent);
    // Apply the displacement before narrowing to float, even in distant worlds.
    matrix.view[3] = glm::dmat4(glm::dmat3(matrix.view)) * glm::dvec4(valid ? delta : glm::dvec3(0.0), 1.0);
    const Uniforms uniform{GpuMatrix(matrix.projection * matrix.view, "previous camera transform"),
                           {valid ? static_cast<float>(std::min(distance, static_cast<double>(std::numeric_limits<float>::max()))) : 0.f,
                            valid ? 1.f : 0.f, 0.f, 0.f}};
    if (!frame.temporal_uniforms) {
        const auto heap = Heap(D3D12_HEAP_TYPE_UPLOAD);
        const auto desc = Buffer(D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
        Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&frame.temporal_uniforms)),
              "CreateResource(temporal uniforms)");
    }
    void* mapped{};
    const D3D12_RANGE no_read{};
    Check(frame.temporal_uniforms->Map(0, &no_read, &mapped), "Map(temporal uniforms)");
    std::memcpy(mapped, &uniform, sizeof(uniform));
    const D3D12_RANGE written{0,sizeof(uniform)};
    frame.temporal_uniforms->Unmap(0, &written);
}

void D3D12Backend::CreateSizeResources(Extent2D extent) {
    if (pipelines_.has_linear_scene) {
        for (UINT i = 0; i < history_.linear.size(); ++i) {
            device_->CreateRenderTargetView(history_.linear[i].Get(), nullptr, HistoryRtv(pipelines_.HistoryRtvs() + i));
            SYMOCRAFT_D3D12_NAME(history_.linear[i].Get(), L"Frame.LinearColor[" + std::to_wstring(i) + L"]");
        }
    }
    for (UINT i = 0; i < history_.values.size(); ++i) {
        if (pipelines_.has_history)
            device_->CreateRenderTargetView(history_.values[i].Get(), nullptr, HistoryRtv(i));
        if (pipelines_.has_color_history)
            device_->CreateRenderTargetView(history_.temporal_color[i].Get(), nullptr,
                                            HistoryRtv((pipelines_.has_history ? 2u : 0u) + i));
    }
    for (std::size_t i = 0; i < auxiliary_.size(); ++i) {
        auto& target = auxiliary_[i];
        if (!target.color) continue;
        target.rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        target.rtv.ptr += (FrameCount * 2 + i) * rtv_stride_;
        target.dsv = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
        target.dsv.ptr += (FrameCount + i) * dsv_stride_;
        device_->CreateRenderTargetView(target.color.Get(), nullptr, target.rtv);
        device_->CreateDepthStencilView(target.depth.Get(), nullptr, target.dsv);
        SYMOCRAFT_D3D12_NAME(target.color.Get(), L"Frame.AuxiliaryColor[" + std::to_wstring(i) + L"]");
        SYMOCRAFT_D3D12_NAME(target.depth.Get(), L"Frame.AuxiliaryDepth[" + std::to_wstring(i) + L"]");
    }
    for (UINT index = 0; index < FrameCount; ++index) {
        Check(swapchain_->GetBuffer(index, IID_PPV_ARGS(&backbuffers_[index])), "Swapchain.GetBuffer");
        SYMOCRAFT_D3D12_NAME(backbuffers_[index].Get(), L"Present.Color[" + std::to_wstring(index) + L"]");
        SYMOCRAFT_D3D12_NAME(depth_[index].Get(), L"Frame.Depth[" + std::to_wstring(index) + L"]");
        SYMOCRAFT_D3D12_NAME(color_[index].Get(), L"Frame.MSAA[" + std::to_wstring(index) + L"]");
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format = ColorFormat;
        view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        auto handle = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += index * rtv_stride_;
        device_->CreateRenderTargetView(backbuffers_[index].Get(), &view, handle);
        if (color_[index]) {
            view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
            handle.ptr += FrameCount * rtv_stride_;
            device_->CreateRenderTargetView(color_[index].Get(), &view, handle);
        }
        D3D12_DEPTH_STENCIL_VIEW_DESC depth_view{};
        depth_view.Format = DepthFormat;
        depth_view.ViewDimension = info_.actual_samples == 1 ? D3D12_DSV_DIMENSION_TEXTURE2D : D3D12_DSV_DIMENSION_TEXTURE2DMS;
        auto depth_handle = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
        depth_handle.ptr += index * dsv_stride_;
        device_->CreateDepthStencilView(depth_[index].Get(), &depth_view, depth_handle);
    }
    DXGI_SWAP_CHAIN_DESC1 actual{};
    Check(swapchain_->GetDesc1(&actual), "Swapchain.GetDesc1");
    if (actual.Width != extent.width || actual.Height != extent.height || actual.Format != StorageFormat ||
        actual.SampleDesc.Count != 1 || actual.BufferCount != FrameCount ||
        actual.SwapEffect != DXGI_SWAP_EFFECT_FLIP_DISCARD || actual.Flags != swap_flags_) {
        failed_ = true;
        throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", "CreateSizeResources",
                          "actual swapchain identity differs from accepted configuration");
    }
}

void D3D12Backend::CreateSwapchain(Extent2D extent) {
    depth_ = MakeDepth(extent);
    color_ = MakeColor(extent);
    auxiliary_ = MakeAuxiliaryTargets(extent);
    history_ = MakeHistoryResources(extent);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = extent.width;
    desc.Height = extent.height;
    desc.Format = StorageFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = FrameCount;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Flags = swap_flags_;
    ComPtr<IDXGISwapChain1> created;
    Check(factory_->CreateSwapChainForHwnd(queue_.Get(), window_, &desc, nullptr, nullptr, &created),
          "CreateSwapChainForHwnd");
    irreversible_ = true;
    Check(created.As(&swapchain_), "QueryInterface(SwapChain3)");
    Check(factory_->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER), "MakeWindowAssociation");
    Check(swapchain_->SetMaximumFrameLatency(FrameCount - 1), "SetMaximumFrameLatency");
    latency_.value = swapchain_->GetFrameLatencyWaitableObject();
    if (!latency_.value) Check(HRESULT_FROM_WIN32(GetLastError()), "GetFrameLatencyWaitableObject");
    CreateSizeResources(extent);
}

UINT64 D3D12Backend::Completed(const char* operation) {
    const UINT64 value = fence_->GetCompletedValue();
    if (value == std::numeric_limits<UINT64>::max()) {
        failed_ = true;
        throw RenderError(RenderErrorCategory::DeviceLost, "D3D12", operation,
                          "fence reports device removal", Hex(device_->GetDeviceRemovedReason()));
    }
    return value;
}

void D3D12Backend::WaitEvent(HANDLE event, const char* operation) {
    if (diagnostic_) ++diagnostic_->wait_calls;
    const auto timeout = static_cast<DWORD>(std::min<std::int64_t>(config_.wait_timeout.count(), MAXDWORD - 1));
    const DWORD result = WaitForSingleObject(event, timeout);
    if (result == WAIT_OBJECT_0) return;
    failed_ = true;
    const auto removed = device_ ? device_->GetDeviceRemovedReason() : S_OK;
    throw RenderError(FAILED(removed) ? RenderErrorCategory::DeviceLost
                                    : result == WAIT_TIMEOUT ? RenderErrorCategory::Timeout
                                                             : RenderErrorCategory::SubmissionFailure,
                      "D3D12", operation, "bounded native wait did not complete",
                      result == WAIT_FAILED ? Hex(HRESULT_FROM_WIN32(GetLastError())) : Hex(static_cast<HRESULT>(result)),
                      "wait_timeout_ms=" + std::to_string(timeout) + " device_removed_reason=" + Hex(removed));
}

void D3D12Backend::WaitFor(UINT64 value, const char* operation) {
    if (!value || Completed(operation) >= value) return;
    Check(fence_->SetEventOnCompletion(value, completion_.value), "Fence.SetEventOnCompletion");
    WaitEvent(completion_.value, operation);
    if (Completed(operation) < value) {
        failed_ = true;
        throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", operation,
                          "completed event did not cover the submitted fence");
    }
}

UINT64 D3D12Backend::Signal(const char* operation) {
    if (next_fence_ == std::numeric_limits<UINT64>::max()) {
        failed_ = true;
        throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", operation, "fence identity exhausted");
    }
    const auto value = next_fence_++;
    if (diagnostic_ && std::string_view(operation) == "Signal(frame draws)") {
        if (auto callback = std::exchange(diagnostic_->before_frame_signal, {})) callback(*diagnostic_);
        Check(std::exchange(diagnostic_->next_frame_signal_result, S_OK), operation);
    }
    Check(queue_->Signal(fence_.Get(), value), operation);
    last_submitted_ = value;
    if (diagnostic_) diagnostic_->last_signal = value;
    unfenced_work_ = false;
    return value;
}

ComPtr<ID3D12Resource> D3D12Backend::UploadBuffer(const void* bytes, UINT64 size, const char* operation) {
    ComPtr<ID3D12Resource> result;
    if (!size) return result;
    if (diagnostic_ && std::string_view(operation) == "CreateResource(mesh upload)")
        Check(std::exchange(diagnostic_->next_mesh_allocation_result, S_OK), operation);
    const auto heap = Heap(D3D12_HEAP_TYPE_UPLOAD);
    const auto desc = Buffer(size);
    {
        Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                              nullptr, IID_PPV_ARGS(&result)), operation);
    }
    SYMOCRAFT_D3D12_NAME(result.Get(), std::wstring(operation, operation + std::strlen(operation)));
    void* mapped = nullptr;
    const D3D12_RANGE no_read{0, 0};
    Check(result->Map(0, &no_read, &mapped), "UploadBuffer.Map");
    std::memcpy(mapped, bytes, static_cast<std::size_t>(size));
    const D3D12_RANGE written{0, static_cast<SIZE_T>(size)};
    result->Unmap(0, &written);
    return result;
}

std::shared_ptr<MeshResource> D3D12Backend::PrepareMesh(const MeshData& data) {
    if (data.vertices.size() > std::numeric_limits<UINT>::max() / sizeof(BlockVertex3D))
        throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "PrepareMesh", "vertex-buffer view exceeds UINT range");
    auto resource = std::make_shared<MeshResource>();
    resource->vertices = static_cast<UINT>(data.vertices.size());
    resource->bytes = resource->vertices * sizeof(BlockVertex3D);
    {
        for (const auto& vertex : data.vertices)
            for (glm::length_t axis = 0; axis < 3; ++axis)
                resource->max_coordinate[axis] = std::max(resource->max_coordinate[axis],
                    std::abs(static_cast<double>(static_cast<float>(vertex.pos_coord[axis]))));
    }
    resource->buffer = UploadBuffer(data.vertices.data(), resource->bytes, "CreateResource(mesh upload)");
    if (diagnostic_) {
        resource->diagnostic = diagnostic_;
        if (resource->buffer) {
            const auto desc = resource->buffer->GetDesc();
            resource->allocated_bytes = device_->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
            ++diagnostic_->mesh_buffers_created;
            diagnostic_->live_resource_bytes += resource->allocated_bytes;
            diagnostic_->peak_resource_bytes = std::max(diagnostic_->peak_resource_bytes, diagnostic_->live_resource_bytes);
        }
        diagnostic_->last_mesh = resource;
    }
    { CheckDebug("PrepareMesh"); }
    return resource;
}

void D3D12Backend::CreateMesh(BackendResourceId id, std::shared_ptr<const MeshData> data) {
    Operation("CreateMesh", [&] {
        if (meshes_.contains(id)) throw RenderError(RenderErrorCategory::InvalidHandle, "D3D12", "CreateMesh", "duplicate native mesh identity");
        auto resource = PrepareMesh(*data);
        SYMOCRAFT_D3D12_NAME(resource->buffer.Get(), L"World.Mesh[" + std::to_wstring(id.slot) + L":" + std::to_wstring(id.generation) + L"]");
        meshes_.emplace(id, std::move(resource));
    });
}

void D3D12Backend::UpdateMesh(BackendResourceId id, std::shared_ptr<const MeshData> data) {
    Operation("UpdateMesh", [&] {
        const auto found = meshes_.find(id);
        if (found == meshes_.end()) throw RenderError(RenderErrorCategory::InvalidHandle, "D3D12", "UpdateMesh", "unknown native mesh identity");
        auto resource = PrepareMesh(*data);
        SYMOCRAFT_D3D12_NAME(resource->buffer.Get(), L"World.Mesh[" + std::to_wstring(id.slot) + L":" + std::to_wstring(id.generation) + L"]");
        found->second = std::move(resource);
    });
}

void D3D12Backend::DestroyMesh(BackendResourceId id) {
    Operation("DestroyMesh", [&] {
        if (!meshes_.erase(id)) throw RenderError(RenderErrorCategory::InvalidHandle, "D3D12", "DestroyMesh", "unknown native mesh identity");
    });
}


void D3D12Backend::CreateCharacterMesh(BackendResourceId id, std::shared_ptr<const CharacterMeshData> data) {
    Operation("CreateCharacterMesh", [&] {
        if (characters_.contains(id)) throw std::invalid_argument("duplicate character identity");
        auto resource = std::make_shared<MeshResource>();
        resource->vertices = static_cast<UINT>(data->vertices.size());
        resource->bytes = resource->vertices * sizeof(CharacterVertex);
        for (const auto& vertex : data->vertices)
            for (glm::length_t axis = 0; axis < 3; ++axis)
                resource->max_coordinate[axis] = std::max(resource->max_coordinate[axis],
                    std::abs(static_cast<double>(vertex.position[axis])));
        resource->buffer = UploadBuffer(data->vertices.data(), resource->bytes, "CreateResource(character upload)");
        SYMOCRAFT_D3D12_NAME(resource->buffer.Get(), L"Character.Mesh[" + std::to_wstring(id.slot) + L"]");
        if (diagnostic_) {
            resource->diagnostic = diagnostic_;
            const auto description = resource->buffer->GetDesc();
            resource->allocated_bytes = device_->GetResourceAllocationInfo(0, 1, &description).SizeInBytes;
            ++diagnostic_->mesh_buffers_created;
            diagnostic_->live_resource_bytes += resource->allocated_bytes;
            diagnostic_->peak_resource_bytes = std::max(diagnostic_->peak_resource_bytes, diagnostic_->live_resource_bytes);
            diagnostic_->last_character = resource;
        }
        characters_.emplace(id, std::move(resource));
    });
}

void D3D12Backend::DestroyCharacterMesh(BackendResourceId id) {
    Operation("DestroyCharacterMesh", [&] {
        if (!characters_.erase(id)) throw std::invalid_argument("unknown character identity");
    });
}

void D3D12Backend::CreateTextureArray(BackendResourceId id, std::shared_ptr<const TextureArrayData> data) {
    Operation("CreateTextureArray", [&] {
        if (textures_.contains(id)) throw RenderError(RenderErrorCategory::InvalidHandle, "D3D12", "CreateTextureArray", "duplicate native texture identity");
        if (data->width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || data->height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            data->layers > D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION)
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "CreateTextureArray", "texture dimensions exceed device limits");
        auto resource = std::make_shared<TextureResource>();
        resource->format = data->color_space == ColorSpace::SRGB ? SrgbTextureFormat : StorageFormat;
        resource->layers = data->layers;
        // Reserve the map node before upload submits so acceptance is no-throw.
        std::map<BackendResourceId, std::shared_ptr<TextureResource>, IdLess> staging;
        staging.emplace(id, resource);
        const auto desc = Texture({data->width, data->height}, static_cast<UINT16>(data->layers), resource->format);
        const auto default_heap = Heap(D3D12_HEAP_TYPE_DEFAULT);
        Check(device_->CreateCommittedResource(&default_heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                              nullptr, IID_PPV_ARGS(&resource->texture)), "CreateResource(texture)");
        SYMOCRAFT_D3D12_NAME(resource->texture.Get(), L"World.Atlas[" + std::to_wstring(id.slot) + L":" + std::to_wstring(id.generation) + L"]");
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(data->layers);
        std::vector<UINT> rows(data->layers);
        std::vector<UINT64> row_sizes(data->layers);
        UINT64 upload_bytes = 0;
        device_->GetCopyableFootprints(&desc, 0, data->layers, 0, footprints.data(), rows.data(), row_sizes.data(), &upload_bytes);
        if (upload_bytes > std::numeric_limits<SIZE_T>::max())
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "CreateTextureArray", "upload footprint exceeds host address range");
        const auto upload_heap = Heap(D3D12_HEAP_TYPE_UPLOAD);
        const auto upload_desc = Buffer(upload_bytes);
        ComPtr<ID3D12Resource> upload;
        Check(device_->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &upload_desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                              nullptr, IID_PPV_ARGS(&upload)), "CreateResource(texture upload)");
        SYMOCRAFT_D3D12_NAME(upload.Get(), L"Upload.Atlas.Staging");
        void* mapped = nullptr;
        const D3D12_RANGE no_read{0, 0};
        Check(upload->Map(0, &no_read, &mapped), "TextureUpload.Map");
        for (UINT layer = 0; layer < data->layers; ++layer)
            for (UINT row = 0; row < data->height; ++row)
                std::memcpy(static_cast<std::byte*>(mapped) + footprints[layer].Offset + row * footprints[layer].Footprint.RowPitch,
                            data->pixels.data() + (static_cast<std::size_t>(layer) * data->height + row) * data->width * 4,
                            static_cast<std::size_t>(data->width) * 4);
        const D3D12_RANGE written{0, static_cast<SIZE_T>(upload_bytes)};
        upload->Unmap(0, &written);
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> commands;
        Check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator(texture upload)");
        Check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                        IID_PPV_ARGS(&commands)), "CreateCommandList(texture upload)");
        SYMOCRAFT_D3D12_NAME(allocator.Get(), L"Upload.Atlas.Allocator");
        SYMOCRAFT_D3D12_NAME(commands.Get(), L"Upload.Atlas.Commands");
        {
            SYMOCRAFT_D3D12_REGION(commands.Get(), "upload.atlas");
            for (UINT layer = 0; layer < data->layers; ++layer) {
                D3D12_TEXTURE_COPY_LOCATION destination{};
                destination.pResource = resource->texture.Get();
                destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                destination.SubresourceIndex = layer;
                D3D12_TEXTURE_COPY_LOCATION source{};
                source.pResource = upload.Get();
                source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                source.PlacedFootprint = footprints[layer];
                commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
            }
            const auto barrier = Transition(resource->texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            commands->ResourceBarrier(1, &barrier);
        }
        Check(commands->Close(), "Close(texture upload)");
        CheckDebug("TextureUpload.Record");
        pending_texture_ = resource->texture;
        pending_upload_ = upload;
        upload_allocator_ = allocator;
        upload_commands_ = commands;
        irreversible_ = true;
        ID3D12CommandList* lists[]{commands.Get()};
        has_native_work_ = unfenced_work_ = true;
        queue_->ExecuteCommandLists(1, lists);
        const auto submitted = Signal("Signal(texture upload)");
        WaitFor(submitted, "TextureUpload.Wait");
        CheckDebug("TextureUpload.Complete");
        textures_.insert(staging.extract(id));
        if (diagnostic_) {
            resource->diagnostic = diagnostic_;
            const auto accepted_desc = resource->texture->GetDesc();
            resource->allocated_bytes = device_->GetResourceAllocationInfo(0, 1, &accepted_desc).SizeInBytes;
            ++diagnostic_->textures_created;
            diagnostic_->live_resource_bytes += resource->allocated_bytes;
            diagnostic_->peak_resource_bytes = std::max(diagnostic_->peak_resource_bytes, diagnostic_->live_resource_bytes);
            diagnostic_->last_texture = resource;
        }
        pending_texture_.Reset(); pending_upload_.Reset();
        upload_commands_.Reset(); upload_allocator_.Reset();
    });
}

void D3D12Backend::DestroyTextureArray(BackendResourceId id) {
    Operation("DestroyTextureArray", [&] {
        if (!textures_.erase(id)) throw RenderError(RenderErrorCategory::InvalidHandle, "D3D12", "DestroyTextureArray", "unknown native texture identity");
    });
}



FrameResult D3D12Backend::Render(const PreparedFrame& input) {
    return Operation("Render", [&] {
        FrameResult result;
        UINT index{};
        float smooth_time{};
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT capture_footprint{};
        UINT64 capture_bytes = 0;

        {
            SYMOCRAFT_PROFILE_ZONE("d3d12.prepare_cpu");
            result.frame_id = input.frame_id;
            const auto native = NativeExtent();
            if (native.IsSuspended()) {
                info_.framebuffer_extent = native;
                result.skip_reason = FrameSkipReason::ZeroExtent;
                return result;
            }
            if (!swapchain_ || input.extent.width != info_.framebuffer_extent.width || input.extent.height != info_.framebuffer_extent.height)
                throw RenderError(RenderErrorCategory::InvalidState, "D3D12", "Render", "native extent changed; Resize must accept it before Render");
            // A native resize can arrive after the app polls SDL but before submission.
            if (native.width != input.extent.width || native.height != input.extent.height) {
                result.skip_reason = FrameSkipReason::Occluded;
                return result;
            }
            const UINT aux_slots = pipelines_.AuxiliarySlots();
            const UINT extra_slots = aux_slots + pipelines_.HistorySrvs() + (pipelines_.has_linear_scene ? 3u : 0u);
            const UINT atlas_limit = D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1 - extra_slots;
            if (input.draws.size() > atlas_limit)
                throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Render", "frame exceeds shader-visible descriptor capacity");
            index = swapchain_->GetCurrentBackBufferIndex();
            if (index >= FrameCount) throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", "Render", "invalid backbuffer index");
            auto& frame = frames_[index];
            WaitFor(frame.fence, "FrameContext.Wait");
            if (diagnostic_) {
                diagnostic_->last_srv_slot = index;
                diagnostic_->last_srv_frame_id = input.frame_id;
            }
            Check(frame.allocator->Reset(), "DiscardFrame.Allocator.Reset");
            Check(frame.commands->Reset(frame.allocator.Get(), nullptr), "DiscardFrame.Commands.Reset");
            Check(frame.commands->Close(), "DiscardFrame.Commands.Close");
            frame.mesh_refs.clear(); frame.texture_refs.clear(); frame.character_refs.clear();
            // A completed frame slot retains its SRV heap; growth or teardown releases it.
            frame.selection.Reset(); frame.screenshot.Reset();
            frame.mesh_refs.reserve(input.draws.size()); frame.texture_refs.reserve(input.draws.size());
            std::vector<glm::mat4> transforms;
            transforms.reserve(input.draws.size());
            auto camera = CameraMatrix(input.camera, input.extent);
            if (pipelines_.has_color_history) UpdateTemporalUniforms(frame, input.camera, input.extent);
            const glm::vec2 inverse_temporal_extent = pipelines_.has_color_history
                ? glm::vec2(1.0f / input.extent.width, 1.0f / input.extent.height) : glm::vec2(0.0f);
            const float delta = last_scene_time_ ? std::max(0.0f, input.animation_time_seconds - *last_scene_time_) : 0.0f;
            // Iris smooth(id, frameTime, 5, 5) has a half-life of five 20 Hz ticks.
            smooth_time = smooth_frame_time_ > 0.0f && delta > 0.0f
                ? smooth_frame_time_ + (delta - smooth_frame_time_) * (1.0f - std::exp2(-delta / 0.25f))
                : std::max(smooth_frame_time_, delta);
            camera.view_rays[0].w = input.camera.near_plane;
            camera.view_rays[1].w = input.camera.far_plane;
            camera.view_rays[2].w = smooth_time;
            const std::array<glm::vec4, 2> frame_constants{
                glm::vec4(input.camera.position, 1.0f), glm::vec4(input.animation_time_seconds, input.render_distance_blocks, input.eye_sky_brightness, static_cast<float>(frame_counter_))};
            static_assert(sizeof(frame_constants) == 8 * sizeof(float));
            static_assert(sizeof(camera.view_rays) == 12 * sizeof(float));
            const auto& pipeline_constants = input.pipeline_constants ? *input.pipeline_constants : pipelines_.frame_constants;
            static_assert(sizeof(pipeline_constants) == 24 * sizeof(float));
            for (const auto& draw : input.draws) {
                const auto mesh = meshes_.find(draw.mesh);
                const auto texture = textures_.find(draw.texture);
                if (mesh == meshes_.end() || texture == textures_.end())
                    throw RenderError(RenderErrorCategory::InvalidHandle, "D3D12", "Render", "prepared resource has no accepted native version");
                frame.mesh_refs.push_back(mesh->second);
                frame.texture_refs.push_back(texture->second);
                // Cancel matching distant eye/model translations before projection
                // adds its near-plane term; VP * model can lose that term entirely.
                const auto matrix = GpuMatrix(camera.projection * (camera.view * glm::dmat4(draw.object_transform)),
                                              "projection * (view * object_transform)");
                if (mesh->second->vertices) ValidateGpuPosition(matrix, mesh->second->max_coordinate, "mesh clip position");
                transforms.push_back(matrix);
            }
            std::vector<glm::mat4> character_transforms;
            character_transforms.reserve(input.characters.size());
            frame.character_refs.reserve(input.characters.size());
            for (const auto& draw : input.characters) {
                const auto found = characters_.find(draw.mesh);
                if (found == characters_.end()) throw std::invalid_argument("unknown character native version");
                const auto matrix = GpuMatrix(draw.screen_space ? glm::dmat4(draw.object_transform) :
                    camera.projection * (camera.view * glm::dmat4(draw.object_transform)), "character transform");
                ValidateGpuPosition(matrix, found->second->max_coordinate, "character clip position");
                character_transforms.push_back(matrix);
                frame.character_refs.push_back(found->second);
            }
            if (diagnostic_ && !frame.character_refs.empty())
                diagnostic_->frame_character = frame.character_refs.front();
            if (diagnostic_ && !frame.mesh_refs.empty()) {
                diagnostic_->frame_mesh = frame.mesh_refs.front();
                diagnostic_->frame_texture = frame.texture_refs.front();
            }
            if (!input.draws.empty() || pipelines_.reads_aux_without_atlas || pipelines_.has_color_history || pipelines_.has_linear_scene) {
                if (!frame.descriptors || input.draws.size() > frame.srv_bindings.Capacity()) {
                    SrvBindingCache bindings(SrvBindingCache::CapacityFor(frame.srv_bindings.Capacity(),
                        input.draws.size(), atlas_limit));
                    D3D12_DESCRIPTOR_HEAP_DESC heap{};
                    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
                    heap.NumDescriptors = static_cast<UINT>(bindings.Capacity()) + extra_slots;
                    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
                    ComPtr<ID3D12DescriptorHeap> replacement;
                    Check(device_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&replacement)), "CreateDescriptorHeap(frame SRV)");
                    SYMOCRAFT_D3D12_NAME(replacement.Get(), L"Frame.TextureBindings[" + std::to_wstring(index) + L"]");
                    for (UINT i = 0; i < aux_slots; ++i) {
                        if (!auxiliary_[i].color) continue;
                        auto view = replacement->GetCPUDescriptorHandleForHeapStart();
                        view.ptr += (bindings.Capacity() + i) * srv_stride_;
                        device_->CreateShaderResourceView(auxiliary_[i].color.Get(), nullptr, view);
                    }
                    if (pipelines_.has_history || pipelines_.has_color_history || pipelines_.has_linear_scene)
                        WriteHistoryViews(replacement.Get(), static_cast<UINT>(bindings.Capacity()) + aux_slots);
                    if (diagnostic_) {
                        ++diagnostic_->srv_slots[index].heaps_created;
                        diagnostic_->srv_slots[index].capacity = static_cast<UINT>(bindings.Capacity());
                    }
                    frame.descriptors.Swap(replacement);
                    frame.srv_bindings.Swap(bindings);
                }
                const auto start = frame.descriptors->GetCPUDescriptorHandleForHeapStart();
                frame.srv_bindings.WriteChanged(input.draws.size(),
                    [&](std::size_t draw_index) { return input.draws[draw_index].texture; },
                    [&](std::size_t draw_index) {
                        const auto& texture = frame.texture_refs[draw_index];
                        D3D12_SHADER_RESOURCE_VIEW_DESC view_desc{};
                        view_desc.Format = texture->format;
                        view_desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                        view_desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                        view_desc.Texture2DArray.MipLevels = 1;
                        view_desc.Texture2DArray.ArraySize = texture->layers;
                        auto handle = start;
                        handle.ptr += draw_index * srv_stride_;
                        device_->CreateShaderResourceView(texture->texture.Get(), &view_desc, handle);
                        if (diagnostic_) ++diagnostic_->srv_slots[index].views_written;
                    });
            }
            glm::mat4 selection_camera{1.0f};
            if (input.selection) {
                selection_camera = GpuMatrix(camera.projection * camera.view, "selection camera");
                constexpr std::array<glm::vec3, 8> corners{{{0,0,0}, {0,0,1}, {1,0,1}, {1,0,0},
                                                           {0,1,0}, {0,1,1}, {1,1,1}, {1,1,0}}};
                constexpr std::array<UINT, 24> edges{7,6,6,2,2,3,3,7,7,4,6,5,2,1,3,0,5,4,4,0,0,1,1,5};
                std::array<LineVertex3D, 24> vertices;
                const glm::dvec3 minimum{input.selection->minimum};
                const glm::dvec3 maximum{input.selection->maximum};
                const auto center = (minimum + maximum) * 0.5;
                const auto size = maximum - minimum;
                std::array<double, 3> max_coordinate{};
                for (std::size_t vertex = 0; vertex < edges.size(); ++vertex) {
                    const auto position = center + (glm::dvec3(corners[edges[vertex]]) - glm::dvec3(0.5)) * size * 1.004;
                    for (glm::length_t axis = 0; axis < 3; ++axis) {
                        vertices[vertex].pos_coord[axis] = GpuFloat(position[axis], "selection expanded position");
                        max_coordinate[axis] = std::max(max_coordinate[axis],
                                                      std::abs(static_cast<double>(vertices[vertex].pos_coord[axis])));
                    }
                }
                ValidateGpuPosition(selection_camera, max_coordinate, "selection clip position");
                frame.selection = UploadBuffer(vertices.data(), sizeof(vertices), "CreateResource(selection upload)");
                result.statistics.upload_bytes += sizeof(vertices);
            }
            if (input.request_screenshot) {
                Screenshot screenshot;
                screenshot.extent = input.extent;
                screenshot.pixels.resize(static_cast<std::size_t>(input.extent.width) * input.extent.height * 4);
                result.screenshot = std::move(screenshot);
                const auto desc = backbuffers_[index]->GetDesc();
                device_->GetCopyableFootprints(&desc, 0, 1, 0, &capture_footprint, nullptr, nullptr, &capture_bytes);
                const auto heap = Heap(D3D12_HEAP_TYPE_READBACK);
                const auto buffer = Buffer(capture_bytes);
                Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST,
                                                      nullptr, IID_PPV_ARGS(&frame.screenshot)), "CreateResource(screenshot readback)");
                SYMOCRAFT_D3D12_NAME(frame.screenshot.Get(), L"Readback.Screenshot[" + std::to_wstring(index) + L"]");
            }
            Check(frame.allocator->Reset(), "FrameAllocator.Reset");
            Check(frame.commands->Reset(frame.allocator.Get(), nullptr), "FrameCommands.Reset");
            auto* commands = frame.commands.Get();
            auto* buffer = backbuffers_[index].Get();
            const bool msaa = info_.actual_samples > 1;
            const auto backbuffer_state = msaa ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_RENDER_TARGET;
            const auto before = Transition(buffer, D3D12_RESOURCE_STATE_PRESENT, backbuffer_state);
            commands->ResourceBarrier(1, &before);
            auto rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
            rtv.ptr += (index + (msaa ? FrameCount : 0)) * rtv_stride_;
            auto dsv = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
            dsv.ptr += index * dsv_stride_;
            commands->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
            commands->ClearRenderTargetView(rtv, pipelines_.clear_color.data(), 0, nullptr);
            commands->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, pipelines_.clear_depth, 0, 0, nullptr);
            const auto set_extent = [&](Extent2D size) {
                const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
                const D3D12_RECT scissor{0, 0, static_cast<LONG>(size.width), static_cast<LONG>(size.height)};
                commands->RSSetViewports(1, &viewport);
                commands->RSSetScissorRects(1, &scissor);
            };
            set_extent(input.extent);
            if (frame.descriptors) {
                ID3D12DescriptorHeap* heaps[]{frame.descriptors.Get()};
                commands->SetDescriptorHeaps(1, heaps);
            }
            auto active_target = Pipeline::Target::FrameColorDepth;
            std::array<bool, 2> auxiliary_cleared{};
            if (pipelines_.has_history && clear_history_) {
                auto* first = history_.values[read_history_].Get();
                auto to_write = Transition(first, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                commands->ResourceBarrier(1, &to_write);
                constexpr float zero[4]{};
                commands->ClearRenderTargetView(HistoryRtv(read_history_), zero, 0, nullptr);
                auto to_read = Transition(first, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                commands->ResourceBarrier(1, &to_read);
            }
            const auto scene_target = pipelines_.has_linear_scene ? Pipeline::Target::LinearSceneDepth : Pipeline::Target::FrameColorDepth;
            const auto scene_rtv = pipelines_.has_linear_scene ? LinearRtv(scene_target) : rtv;
            auto* scene_color = pipelines_.has_linear_scene ? history_.linear[0].Get() : (msaa ? color_[index].Get() : buffer);
            bool linear_scene_cleared = false;
            bool opaque_saved = false;
            bool scene_saved = false;
            const auto snapshot = [&](ID3D12Resource* source, ID3D12Resource* destination, bool is_depth) {
                const auto state = is_depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
                // Depth snapshots retain every native sample. The consuming shader
                // takes their minimum; the scene color is resolved only once.
                const bool resolve_color = msaa && !is_depth;
                const auto from = resolve_color ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE;
                const auto to = resolve_color ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_COPY_DEST;
                constexpr auto readable = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                D3D12_RESOURCE_BARRIER barriers[]{Transition(source, state, from), Transition(destination, readable, to)};
                commands->ResourceBarrier(2, barriers);
                if (resolve_color) commands->ResolveSubresource(destination, 0, source, 0, destination->GetDesc().Format);
                else commands->CopyResource(destination, source);
                for (auto& barrier : barriers) std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                commands->ResourceBarrier(2, barriers);
            };
            const auto bind_target = [&](Pipeline::Target target) {
                if (target == active_target) return;
                constexpr auto write = D3D12_RESOURCE_STATE_RENDER_TARGET;
                constexpr auto read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                if (active_target != Pipeline::Target::FrameColorDepth) {
                    commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                    ID3D12Resource* previous;
                    if (active_target == Pipeline::Target::ColorHistory)
                        previous = history_.temporal_color[1 - read_history_].Get();
                    else if (active_target == Pipeline::Target::History)
                        previous = history_.values[1 - read_history_].Get();
                    else if (Pipeline::IsLinearTarget(active_target))
                        previous = history_.linear[LinearIndex(active_target)].Get();
                    else previous = auxiliary_[AuxiliaryIndex(active_target)].color.Get();
                    const auto barrier = Transition(previous, write, read);
                    commands->ResourceBarrier(1, &barrier);
                }
                if (target == Pipeline::Target::FrameColorDepth) {
                    commands->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
                    set_extent(input.extent);
                } else if (Pipeline::IsLinearTarget(target)) {
                    const bool scene = target == Pipeline::Target::LinearSceneDepth;
                    const auto barrier = Transition(history_.linear[LinearIndex(target)].Get(), read, write);
                    commands->ResourceBarrier(1, &barrier);
                    const auto output = LinearRtv(target);
                    commands->OMSetRenderTargets(1, &output, FALSE, scene ? &dsv : nullptr);
                    set_extent(LinearIndex(target) < 2 ? input.extent : FilterExtent(input.extent));
                    if (scene && !linear_scene_cleared) {
                        commands->ClearRenderTargetView(output, pipelines_.clear_color.data(), 0, nullptr);
                        linear_scene_cleared = true;
                    }
                } else if (target == Pipeline::Target::History || target == Pipeline::Target::ColorHistory) {
                    const bool full_size = target == Pipeline::Target::ColorHistory;
                    const auto next = 1u - read_history_;
                    auto* image = full_size ? history_.temporal_color[next].Get() : history_.values[next].Get();
                    const auto barrier = Transition(image, read, write);
                    commands->ResourceBarrier(1, &barrier);
                    const auto output = HistoryRtv((full_size && pipelines_.has_history ? 2u : 0u) + next);
                    commands->OMSetRenderTargets(1, &output, FALSE, nullptr);
                    set_extent(full_size ? input.extent : Extent2D{1, 1});
                } else {
                    const auto target_index = AuxiliaryIndex(target);
                    const auto& next = auxiliary_[target_index];
                    const auto barrier = Transition(next.color.Get(), read, write);
                    commands->ResourceBarrier(1, &barrier);
                    commands->OMSetRenderTargets(1, &next.rtv, FALSE, &next.dsv);
                    set_extent(next.extent);
                    if (!auxiliary_cleared[target_index]) {
                        commands->ClearRenderTargetView(next.rtv, next.clear_color.data(), 0, nullptr);
                        commands->ClearDepthStencilView(next.dsv, D3D12_CLEAR_FLAG_DEPTH, next.clear_depth, 0, 0, nullptr);
                        auxiliary_cleared[target_index] = true;
                    }
                }
                active_target = target;
            };
            for (const auto& pass : pipelines_.passes) {
                const bool accumulate = pass.binding == Pipeline::Binding::TemporalInputs;
                const bool show_accumulated = pass.binding == Pipeline::Binding::TemporalPresent;
                if ((pipelines_.has_history || pipelines_.has_color_history) && !scene_saved &&
                    (pass.history_table || accumulate || (!opaque_saved && pass.target == scene_target && pass.alpha_over))) {
                    bind_target(scene_target);
                    commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                    if (!opaque_saved) {
                        snapshot(depth_[index].Get(), history_.opaque_depth.Get(), true);
                        opaque_saved = true;
                    }
                    if (pass.history_table || accumulate) {
                        snapshot(depth_[index].Get(), history_.front_depth.Get(), true);
                        snapshot(scene_color, history_.scene_color.Get(), false);
                        scene_saved = true;
                    }
                    commands->OMSetRenderTargets(1, &scene_rtv, FALSE, &dsv);
                }
                if (accumulate) {
                    bind_target(Pipeline::Target::FrameColorDepth);
                    commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                    snapshot(msaa ? color_[index].Get() : buffer, history_.post_color.Get(), false);
                }
                bind_target(pass.target);
                commands->SetPipelineState(pass.state.Get());
                commands->SetGraphicsRootSignature(pass.root_signature.Get());
                commands->SetGraphicsRoot32BitConstants(0, 8, frame_constants.data(), 16);
                commands->SetGraphicsRoot32BitConstants(0, 12, camera.view_rays.data(), 24);
                commands->SetGraphicsRoot32BitConstants(0, 24, pipeline_constants.data(), 36);
                if (accumulate || show_accumulated) {
                    const auto image = accumulate ? read_history_ : 1u - read_history_;
                    auto table = frame.descriptors->GetGPUDescriptorHandleForHeapStart();
                    table.ptr += (frame.srv_bindings.Capacity() + aux_slots + (pipelines_.has_history ? 8u : 0u) + 5 * image) * srv_stride_;
                    commands->SetGraphicsRootDescriptorTable(1, table);
                    if (accumulate)
                        commands->SetGraphicsRootConstantBufferView(2, frame.temporal_uniforms->GetGPUVirtualAddress());
                } else {
                    commands->SetGraphicsRoot32BitConstants(0, 2, glm::value_ptr(inverse_temporal_extent), 60);
                }
                if (const auto sampled = Pipeline::SampledTarget(pass.binding); sampled && frame.descriptors) {
                    auto source = frame.descriptors->GetGPUDescriptorHandleForHeapStart();
                    source.ptr += (frame.srv_bindings.Capacity() + AuxiliaryIndex(*sampled)) * srv_stride_;
                    commands->SetGraphicsRootDescriptorTable(Pipeline::UsesTextureArray(pass.binding) ? 2 : 1, source);
                }
                if (Pipeline::UsesFilterInputs(pass.binding)) {
                    const UINT offset = pass.binding == Pipeline::Binding::ReducedColorA ? 1u :
                                        pass.binding == Pipeline::Binding::ReducedColorB ? 2u : 0u;
                    auto table = frame.descriptors->GetGPUDescriptorHandleForHeapStart();
                    table.ptr += (frame.srv_bindings.Capacity() + aux_slots + pipelines_.HistorySrvs() + offset) * srv_stride_;
                    commands->SetGraphicsRootDescriptorTable(1, table);
                }
                if (pass.history_table) {
                    auto table = frame.descriptors->GetGPUDescriptorHandleForHeapStart();
                    table.ptr += (frame.srv_bindings.Capacity() + aux_slots + 4 * read_history_) * srv_stride_;
                    commands->SetGraphicsRootDescriptorTable(pass.history_table, table);
                }
                if (pass.input == Pipeline::Input::FullscreenTriangle) {
                    SYMOCRAFT_D3D12_REGION(commands, pass.name.c_str());
                    const glm::mat4 identity{1.0f};
                    commands->SetGraphicsRoot32BitConstants(0, 16, glm::value_ptr(identity), 0);
                    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    commands->DrawInstanced(3, 1, 0, 0);
                    ++result.statistics.draw_calls;
                    result.statistics.drawn_vertices += 3;
                    continue;
                }
                if (Pipeline::UsesCharacterVertices(pass.input)) {
                    if (frame.character_refs.empty()) continue;
                    const auto matches = [&](const auto& character) {
                        const bool lit = character.scene_lighting && !character.screen_space;
                        return pass.input == Pipeline::Input::CharacterMeshes ||
                               (pass.input == Pipeline::Input::WorldCharacters) == lit;
                    };
                    SYMOCRAFT_D3D12_REGION_IF(commands, pass.name.c_str(),
                        std::any_of(input.characters.begin(), input.characters.end(), matches));
                    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    for (std::size_t draw = 0; draw < frame.character_refs.size(); ++draw) {
                        const auto& character = input.characters[draw];
                        if (!matches(character)) continue;
                        const auto& mesh = *frame.character_refs[draw];
                        if (!mesh.vertices) continue;
                        if (pass.input == Pipeline::Input::WorldCharacters) {
                            // Both light and camera passes use the same posed part. Pack its affine
                            // rows into c6-c8 in place of the camera rays used by other passes.
                            const auto rows = glm::transpose(character.object_transform);
                            commands->SetGraphicsRoot32BitConstants(0, 12, glm::value_ptr(rows), 24);
                        }
                        const D3D12_VERTEX_BUFFER_VIEW vertices{mesh.buffer->GetGPUVirtualAddress(), mesh.bytes, sizeof(CharacterVertex)};
                        commands->SetGraphicsRoot32BitConstants(0, 16, glm::value_ptr(character_transforms[draw]), 0);
                        commands->IASetVertexBuffers(0, 1, &vertices);
                        commands->DrawInstanced(mesh.vertices, 1, 0, 0);
                        ++result.statistics.draw_calls;
                        result.statistics.drawn_vertices += mesh.vertices;
                    }
                    continue;
                }
                if (pass.input == Pipeline::Input::SelectionLines) {
                    if (!frame.selection) continue;
                    SYMOCRAFT_D3D12_REGION(commands, pass.name.c_str());
                    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
                    const D3D12_VERTEX_BUFFER_VIEW vertices{frame.selection->GetGPUVirtualAddress(), sizeof(LineVertex3D) * 24, sizeof(LineVertex3D)};
                    commands->SetGraphicsRoot32BitConstants(0, 16, glm::value_ptr(selection_camera), 0);
                    commands->IASetVertexBuffers(0, 1, &vertices);
                    commands->DrawInstanced(24, 1, 0, 0);
                    ++result.statistics.draw_calls;
                    result.statistics.drawn_vertices += 24;
                    continue;
                }
                commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                SYMOCRAFT_D3D12_REGION_IF(commands, pass.name.c_str(), std::any_of(frame.mesh_refs.begin(), frame.mesh_refs.end(), [](const auto& mesh) { return mesh->vertices != 0; }));
                for (std::size_t draw = 0; draw < frame.mesh_refs.size(); ++draw) {
                    const auto& mesh = *frame.mesh_refs[draw];
                    if (!mesh.vertices) continue;
                    const D3D12_VERTEX_BUFFER_VIEW vertices{mesh.buffer->GetGPUVirtualAddress(), mesh.bytes, sizeof(BlockVertex3D)};
                    commands->SetGraphicsRoot32BitConstants(0, 16, glm::value_ptr(transforms[draw]), 0);
                    if (Pipeline::UsesTextureArray(pass.binding)) {
                        auto descriptor = frame.descriptors->GetGPUDescriptorHandleForHeapStart();
                        descriptor.ptr += draw * srv_stride_;
                        commands->SetGraphicsRootDescriptorTable(1, descriptor);
                    }
                    commands->IASetVertexBuffers(0, 1, &vertices);
                    commands->DrawInstanced(mesh.vertices, 1, 0, 0);
                    ++result.statistics.draw_calls;
                    result.statistics.drawn_vertices += mesh.vertices;
                }
            }
            // The next command list can always start with the auxiliary color in its readable state.
            bind_target(Pipeline::Target::FrameColorDepth);
            if (msaa) {
                SYMOCRAFT_D3D12_REGION(commands, "resolve.msaa");
                const auto resolve = Transition(color_[index].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
                commands->ResourceBarrier(1, &resolve);
                commands->ResolveSubresource(buffer, 0, color_[index].Get(), 0, StorageFormat);
                const auto restore = Transition(color_[index].Get(), D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                commands->ResourceBarrier(1, &restore);
            }
            auto final_state = backbuffer_state;
            if (input.request_screenshot) {
                SYMOCRAFT_D3D12_REGION(commands, "readback.screenshot");
                const auto copy = Transition(buffer, final_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
                commands->ResourceBarrier(1, &copy);
                D3D12_TEXTURE_COPY_LOCATION source{};
                source.pResource = buffer;
                source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                D3D12_TEXTURE_COPY_LOCATION destination{};
                destination.pResource = frame.screenshot.Get();
                destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                destination.PlacedFootprint = capture_footprint;
                commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
                final_state = D3D12_RESOURCE_STATE_COPY_SOURCE;
            }
            const auto present = Transition(buffer, final_state, D3D12_RESOURCE_STATE_PRESENT);
            commands->ResourceBarrier(1, &present);
            Check(commands->Close(), "Close(frame)");
            CheckDebug("Render.Record");
        }
        auto& frame = frames_[index];
        auto* commands = frame.commands.Get();


        { SYMOCRAFT_PROFILE_ZONE("d3d12.present_latency_wait_cpu");
          WaitEvent(latency_.value, "PresentationLatency.Wait"); }


        {
            SYMOCRAFT_PROFILE_ZONE("d3d12.submit_cpu");
            irreversible_ = true;
            ID3D12CommandList* lists[]{commands};
            has_native_work_ = unfenced_work_ = true;
            queue_->ExecuteCommandLists(1, lists);
            // Establish draw retirement even if Present or the subsequent Signal fails.
            frame.fence = Signal("Signal(frame draws)");
            if (pipelines_.has_history || pipelines_.has_color_history) {
                clear_history_ = false;
                read_history_ ^= 1u;
            }
            if (pipelines_.has_color_history) previous_camera_ = input.camera;
            last_scene_time_ = input.animation_time_seconds;
            smooth_frame_time_ = smooth_time;
            frame_counter_ = (frame_counter_ + 1u) % 720720u;
        }


        DXGI_PRESENT_PARAMETERS parameters{};
        const UINT flags = DXGI_PRESENT_DO_NOT_WAIT | (!config_.vsync && tearing_ ? DXGI_PRESENT_ALLOW_TEARING : 0);
        unfenced_work_ = true;
        const HRESULT presented = [&] {
            SYMOCRAFT_PROFILE_ZONE("d3d12.present_call_cpu");
            return swapchain_->Present1(config_.vsync ? 1 : 0, flags, &parameters);
        }();
        // Signal even a failed Present so queued draw ownership has a known fence.
        frame.fence = Signal("Signal(frame including Present)");

        Check(presented, "Present1(nonblocking)");
        if (presented == DXGI_STATUS_OCCLUDED) {
            result.skip_reason = FrameSkipReason::Occluded;
            result.screenshot.reset();
        } else {
            result.status = FrameStatus::Presented;
            result.skip_reason = FrameSkipReason::None;
        }
        if (result.screenshot) {
            WaitFor(frame.fence, "Screenshot.Wait");
            const D3D12_RANGE read{static_cast<SIZE_T>(capture_footprint.Offset), static_cast<SIZE_T>(capture_bytes)};
            void* mapped = nullptr;
            Check(frame.screenshot->Map(0, &read, &mapped), "Screenshot.Readback.Map");
            for (UINT row = 0; row < input.extent.height; ++row)
                std::memcpy(result.screenshot->pixels.data() + static_cast<std::size_t>(row) * input.extent.width * 4,
                            static_cast<std::byte*>(mapped) + capture_footprint.Offset + row * capture_footprint.Footprint.RowPitch,
                            static_cast<std::size_t>(input.extent.width) * 4);
            const D3D12_RANGE no_write{0, 0};
            frame.screenshot->Unmap(0, &no_write);
        }
        CheckDebug("Render.Submitted");
        return result;
    });
}

void D3D12Backend::ReleaseSizeResources() noexcept {
    for (auto& frame : frames_) {
        frame.mesh_refs.clear(); frame.texture_refs.clear(); frame.character_refs.clear();
        frame.descriptors.Reset(); frame.selection.Reset(); frame.screenshot.Reset();
        frame.srv_bindings.Clear();
    }
    for (auto& resource : backbuffers_) resource.Reset();
    for (auto& resource : depth_) resource.Reset();
    for (auto& resource : color_) resource.Reset();
    auxiliary_ = {};
    history_ = {};
    read_history_ = 0;
    clear_history_ = true;
    previous_camera_.reset();
}

void D3D12Backend::Resize(Extent2D extent) {
    Operation("Resize", [&] {
        if (extent.IsSuspended()) { info_.framebuffer_extent = extent; return; }
        if (extent.width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || extent.height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "Resize", "framebuffer dimensions exceed device limits");
        if (!swapchain_) {
            CreateSwapchain(extent);
        } else {
            // Allocate replacements before touching the last accepted swapchain.
            auto depth = MakeDepth(extent);
            auto color = MakeColor(extent);
            auto auxiliary = MakeAuxiliaryTargets(extent);
            auto history = MakeHistoryResources(extent);
            WaitFor(last_submitted_, "Resize.Wait");
            for (auto& frame : frames_) {
                Check(frame.allocator->Reset(), "Resize.Allocator.Reset");
                Check(frame.commands->Reset(frame.allocator.Get(), nullptr), "Resize.Commands.Reset");
                Check(frame.commands->Close(), "Resize.Commands.Close");
            }
            irreversible_ = true;
            ReleaseSizeResources();
            depth_ = std::move(depth); color_ = std::move(color);
            auxiliary_ = std::move(auxiliary);
            history_ = std::move(history);
            Check(swapchain_->ResizeBuffers(FrameCount, extent.width, extent.height, StorageFormat, swap_flags_), "ResizeBuffers");
            CreateSizeResources(extent);
        }
        CheckDebug("Resize");
        info_.framebuffer_extent = extent;
    });
}

void D3D12Backend::SetVSync(bool enabled) {
    Operation("SetVSync", [&] {
        if (!enabled && !tearing_)
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "SetVSync",
                              "VSync-off Immediate mode requires actual DXGI tearing support; no mode fallback");
        CheckDebug("SetVSync");
        config_.vsync = enabled;
        info_.actual_present_mode = enabled ? PresentMode::Fifo : PresentMode::Immediate;
    });
}


void D3D12Backend::ClearNative() noexcept {
    meshes_.clear(); textures_.clear(); characters_.clear();
    ReleaseSizeResources();
    for (auto& frame : frames_) {
        frame.commands.Reset(); frame.allocator.Reset();
    }
    pending_texture_.Reset(); pending_upload_.Reset();
    upload_commands_.Reset(); upload_allocator_.Reset();
    pipelines_ = {};
    rtv_heap_.Reset(); dsv_heap_.Reset();
    latency_.Reset(); swapchain_.Reset();
    queue_.Reset(); fence_.Reset(); completion_.Reset();
    diagnostics_.Reset(); device_.Reset(); adapter_.Reset(); factory_.Reset();
    stopped_ = true;
    if (diagnostic_) diagnostic_->native_cleared = true;
}

bool D3D12Backend::MayReleaseNative() const noexcept {
    if (!has_native_work_ || !device_) return true;
    if (FAILED(device_->GetDeviceRemovedReason())) return true;
    if (unfenced_work_ || !fence_) return false;
    const auto completed = fence_->GetCompletedValue();
    return completed == std::numeric_limits<UINT64>::max() || completed >= last_submitted_;
}

void D3D12Backend::QuarantineNative() noexcept {
    auto& holder = *quarantine_;
    holder.factory.Swap(factory_); holder.adapter.Swap(adapter_); holder.device.Swap(device_);
    holder.diagnostics.Swap(diagnostics_); holder.queue.Swap(queue_); holder.swapchain.Swap(swapchain_);
    holder.fence.Swap(fence_); holder.rtv_heap.Swap(rtv_heap_); holder.dsv_heap.Swap(dsv_heap_);
    holder.pipelines.passes.swap(pipelines_.passes);
    holder.backbuffers.swap(backbuffers_); holder.depth.swap(depth_); holder.color.swap(color_);
    std::swap(holder.auxiliary, auxiliary_);
    std::swap(holder.history, history_);
    holder.frames.swap(frames_); holder.meshes.swap(meshes_); holder.textures.swap(textures_);
    holder.characters.swap(characters_);
    holder.upload_allocator.Swap(upload_allocator_); holder.upload_commands.Swap(upload_commands_);
    holder.pending_texture.Swap(pending_texture_); holder.pending_upload.Swap(pending_upload_);
    std::swap(holder.completion.value, completion_.value);
    std::swap(holder.latency.value, latency_.value);
    // Without completion/removal proof it is unsafe to run native destructors.
    // This terminal emergency owner is intentionally retained until process exit.
    // It is not successful cleanup, and no subsequent native work is permitted.
    static_cast<void>(quarantine_.release());
    quarantined_ = true;
    if (diagnostic_) diagnostic_->quarantined = true;
    stopped_ = true;
    constexpr const char* diagnostic =
        "Symocraft D3D12 terminal cleanup: live GPU work lacks completion proof; "
        "all native ownership quarantined until process exit (not normal reclamation).\n";
    OutputDebugStringA(diagnostic);
    std::fputs(diagnostic, stderr);
}

void D3D12Backend::Shutdown() {
    if (quarantined_)
        throw RenderError(RenderErrorCategory::SubmissionFailure, "D3D12", "Shutdown",
                          "prior cleanup failed; terminal native ownership remains quarantined until process exit");
    if (stopped_) return;
    try {
        // A prior Execute or Present may have succeeded before its Signal failed.
        // Signal only already-queued work here; never submit another command list.
        if (queue_ && fence_ && initialized_) Signal("Signal(shutdown queued work)");
        if (fence_ && last_submitted_) WaitFor(last_submitted_, "Shutdown.Wait");
        if (diagnostics_) CheckDebug("Shutdown");
    } catch (...) {
        failed_ = true;
        if (MayReleaseNative()) ClearNative();
        else QuarantineNative();
        throw;
    }
    ClearNative();
}

void D3D12Backend::ShutdownNoexcept() noexcept {
    if (stopped_) return;
    try { Shutdown(); }
    catch (const RenderError& error) {
        OutputDebugStringA("Symocraft D3D12 bounded cleanup failure: ");
        OutputDebugStringA(error.what()); OutputDebugStringA(" ");
        OutputDebugStringA(error.NativeCode().c_str()); OutputDebugStringA(" ");
        OutputDebugStringA(error.Diagnostic().c_str()); OutputDebugStringA("\n");
    } catch (...) {
        OutputDebugStringA("Symocraft D3D12: unknown bounded cleanup failure.\n");
        if (!stopped_) {
            if (MayReleaseNative()) ClearNative();
            else QuarantineNative();
        }
    }
}

} // namespace

namespace {
thread_local bool diagnostic_binding_active = false;
thread_local std::shared_ptr<D3D12DiagnosticAccess> diagnostic_binding;
}

ScopedD3D12Diagnostics::ScopedD3D12Diagnostics(std::shared_ptr<D3D12DiagnosticAccess> control) {
    if (diagnostic_binding_active || !control || control->device || control->queue || control->completion)
        throw RenderError(RenderErrorCategory::InvalidInput, "D3D12", "DiagnosticBinding",
                          "diagnostic binding must be fresh, exclusive and scoped to the creating thread");
    diagnostic_binding = std::move(control);
    diagnostic_binding_active = true;
}

ScopedD3D12Diagnostics::~ScopedD3D12Diagnostics() {
    diagnostic_binding.reset();
    diagnostic_binding_active = false;
}

std::unique_ptr<RenderBackend> CreateD3D12Backend(Window& window, const RendererConfig& config) {
    if (diagnostic_binding_active) {
        auto control = std::exchange(diagnostic_binding, {});
        if (!control)
            throw RenderError(RenderErrorCategory::InvalidState, "D3D12", "DiagnosticBinding",
                              "the scoped diagnostic backend has already been created");
        auto diagnostic_config = config;
        diagnostic_config.wait_timeout = control->wait_timeout;
        return CreateD3D12DiagnosticBackend(window, diagnostic_config, std::move(control));
    }
    return std::make_unique<D3D12Backend>(window, config);
}

std::unique_ptr<RenderBackend> CreateD3D12DiagnosticBackend(Window& window, const RendererConfig& config,
    std::shared_ptr<D3D12DiagnosticAccess> diagnostics) {
    if (!diagnostics || diagnostics->device || diagnostics->queue || diagnostics->completion)
        throw RenderError(RenderErrorCategory::InvalidInput, "D3D12", "DiagnosticFactory",
                          "diagnostic control must be new and exclusively owned by this probe");
    return std::make_unique<D3D12Backend>(window, config, std::move(diagnostics));
}

} // namespace SymoCraft::Rendering::Detail
