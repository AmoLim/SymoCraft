#include "pipeline.h"

#include <symocraft/renderer/error.h>
#include <symocraft/scene/mesh.h>

#include <dxgi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace SymoCraft::Rendering::Detail::D3D12 {
namespace {

using Microsoft::WRL::ComPtr;

std::string PathText(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

std::string NativeCode(HRESULT result) {
    std::array<char, 11> text{};
    std::snprintf(text.data(), text.size(), "0x%08lX",
                  static_cast<unsigned long>(result));
    return text.data();
}

std::string BlobText(ID3DBlob* blob) {
    if (!blob || blob->GetBufferSize() == 0) return {};
    std::string text(static_cast<const char*>(blob->GetBufferPointer()),
                     blob->GetBufferSize());
    while (!text.empty() && text.back() == '\0') text.pop_back();
    return text;
}

void CheckNative(HRESULT result, ID3D12Device* device, const char* operation,
                 std::string diagnostic) {
    if (SUCCEEDED(result)) return;
    auto category = RenderErrorCategory::InitializationFailure;
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
        result == DXGI_ERROR_DEVICE_HUNG) {
        category = RenderErrorCategory::DeviceLost;
    }
    if (device) {
        const auto removal = device->GetDeviceRemovedReason();
        if (FAILED(removal)) {
            category = RenderErrorCategory::DeviceLost;
            diagnostic += "\nDevice removal reason: " + NativeCode(removal);
        }
    }
    throw RenderError(category, "D3D12", "CreatePipelines",
                      std::string(operation) + " failed", NativeCode(result),
                      std::move(diagnostic));
}

std::vector<std::uint8_t> ReadShader(const std::filesystem::path& path) {
    const auto location = PathText(path);
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        throw RenderError(RenderErrorCategory::AssetUnavailable, "D3D12",
                          "CreatePipelines", "Cannot open compiled shader: " + location,
                          {}, "Expected build-produced DXIL; no runtime shader compiler is used.");
    }
    const auto end = stream.tellg();
    if (end <= std::streampos{0}) {
        throw RenderError(RenderErrorCategory::AssetUnavailable, "D3D12",
                          "CreatePipelines", "Compiled shader is empty or unreadable: " + location);
    }
    const auto length = static_cast<std::uintmax_t>(static_cast<std::streamoff>(end));
    if (length > std::numeric_limits<std::size_t>::max() ||
        length > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
        throw RenderError(RenderErrorCategory::AssetUnavailable, "D3D12",
                          "CreatePipelines", "Compiled shader size cannot be represented: " + location);
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    stream.seekg(0, std::ios::beg);
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length));
    if (!stream) {
        throw RenderError(RenderErrorCategory::AssetUnavailable, "D3D12",
                          "CreatePipelines", "Cannot read complete compiled shader: " + location);
    }
    return bytes;
}

ComPtr<ID3D12RootSignature> CreateRootSignature(ID3D12Device* device, Pipeline::Binding binding) {
    const bool textured = Pipeline::UsesTextureArray(binding);
    const auto auxiliary = Pipeline::SampledTarget(binding);
    D3D12_DESCRIPTOR_RANGE texture{};
    texture.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    texture.NumDescriptors = 1;
    texture.BaseShaderRegister = 0;
    texture.RegisterSpace = 0;
    texture.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    std::array<D3D12_ROOT_PARAMETER, 3> parameters{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    const bool temporal = Pipeline::UsesColorHistory(binding);
    parameters[0].Constants = {0, 0, temporal ? 60u : 62u};
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable = {1, &texture};
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    auto aux_texture = texture;
    aux_texture.BaseShaderRegister = auxiliary == Pipeline::Target::Aux2FloatDepth ? 2 : 1;
    parameters[2] = parameters[1];
    if (auxiliary) parameters[textured ? 2 : 1].DescriptorTable.pDescriptorRanges = &aux_texture;

    auto snapshots = texture;
    snapshots.BaseShaderRegister = 3;
    snapshots.NumDescriptors = 4; // Previous scalar, two normalized depths, and pre-composite color.
    const bool reads_snapshots = Pipeline::UsesFrameSnapshots(binding);
    if (reads_snapshots) parameters[2].DescriptorTable.pDescriptorRanges = &snapshots;

    if (temporal) {
        snapshots.BaseShaderRegister = 4;
        snapshots.NumDescriptors = 5; // Current depths, frame snapshot, postprocess color, color history.
        parameters[1].DescriptorTable.pDescriptorRanges = &snapshots;
        parameters[2] = {};
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[2].Descriptor.ShaderRegister = 1;
        parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }

    auto filter_range = texture;
    if (Pipeline::UsesFilterInputs(binding)) {
        // The three filter images are adjacent in the heap at t9, t10 and t11.
        filter_range.BaseShaderRegister =
            binding == Pipeline::Binding::ReducedColorA ? 10 : binding == Pipeline::Binding::ReducedColorB ? 11 : 9;
        const bool display = binding == Pipeline::Binding::DisplayInputs;
        filter_range.NumDescriptors = display ? 2 : 1;
        parameters[1].DescriptorTable = {1, &filter_range};
    }

    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    sampler.MinLOD = 0.0f;
    sampler.MaxLOD = 0.0f;
    sampler.ShaderRegister = 0;
    sampler.RegisterSpace = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC descriptor{};
    descriptor.NumParameters = 1u + static_cast<UINT>(textured) + static_cast<UINT>(auxiliary.has_value()) + static_cast<UINT>(reads_snapshots);
    if (temporal) descriptor.NumParameters = binding == Pipeline::Binding::TemporalInputs ? 3u : 2u;
    if (Pipeline::UsesFilterInputs(binding)) descriptor.NumParameters = 2;
    descriptor.pParameters = parameters.data();
    descriptor.NumStaticSamplers = textured ? 1 : 0;
    descriptor.pStaticSamplers = textured ? &sampler : nullptr;
    descriptor.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                       D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                       D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                       D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> serialized;
    ComPtr<ID3DBlob> errors;
    const auto result = D3D12SerializeRootSignature(
        &descriptor, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &errors);
    CheckNative(result, device, "D3D12SerializeRootSignature", BlobText(errors.Get()));

    ComPtr<ID3D12RootSignature> signature;
    CheckNative(device->CreateRootSignature(0, serialized->GetBufferPointer(),
                                           serialized->GetBufferSize(),
                                           IID_PPV_ARGS(&signature)),
                device, "CreateRootSignature", "Vertex/pixel b0 and declared pixel resources.");
    return signature;
}

D3D12_GRAPHICS_PIPELINE_STATE_DESC PipelineDescriptor(
    ID3D12RootSignature* signature, DXGI_FORMAT color_format,
    DXGI_FORMAT depth_format, std::uint32_t sample_count) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC descriptor{};
    descriptor.pRootSignature = signature;
    descriptor.SampleMask = std::numeric_limits<UINT>::max();
    for (auto& target : descriptor.BlendState.RenderTarget) {
        target.SrcBlend = D3D12_BLEND_ONE;
        target.DestBlend = D3D12_BLEND_ZERO;
        target.BlendOp = D3D12_BLEND_OP_ADD;
        target.SrcBlendAlpha = D3D12_BLEND_ONE;
        target.DestBlendAlpha = D3D12_BLEND_ZERO;
        target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        target.LogicOp = D3D12_LOGIC_OP_NOOP;
        target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    descriptor.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    descriptor.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    // Scene meshes retain their RH, counter-clockwise winding. No shader Y flip.
    descriptor.RasterizerState.FrontCounterClockwise = TRUE;
    descriptor.RasterizerState.DepthClipEnable = TRUE;
    descriptor.RasterizerState.MultisampleEnable = sample_count > 1;
    descriptor.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
    descriptor.DepthStencilState.DepthEnable = TRUE;
    descriptor.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    descriptor.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    descriptor.DepthStencilState.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
    descriptor.DepthStencilState.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
    descriptor.DepthStencilState.FrontFace = {
        D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
        D3D12_COMPARISON_FUNC_ALWAYS};
    descriptor.DepthStencilState.BackFace = descriptor.DepthStencilState.FrontFace;
    descriptor.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    descriptor.NumRenderTargets = 1;
    descriptor.RTVFormats[0] = color_format;
    descriptor.DSVFormat = depth_format;
    descriptor.SampleDesc = {sample_count, 0};
    return descriptor;
}

} // namespace

PipelineSet CreatePipelines(ID3D12Device* device,
                            const std::filesystem::path& shader_root,
                            DXGI_FORMAT color_format, DXGI_FORMAT depth_format,
                            std::uint32_t sample_count, std::string_view preset) {
    if (!device || sample_count == 0 || color_format == DXGI_FORMAT_UNKNOWN ||
        depth_format == DXGI_FORMAT_UNKNOWN) {
        throw RenderError(RenderErrorCategory::InvalidInput, "D3D12", "CreatePipelines",
                          "Device, formats, and a nonzero sample count are required");
    }
    static_assert(sizeof(BlockVertex3D) == 28);
    static_assert(offsetof(BlockVertex3D, pos_coord) == 0);
    static_assert(offsetof(BlockVertex3D, tex_coord) == 12);
    static_assert(offsetof(BlockVertex3D, normal) == 24);
    static_assert(sizeof(LineVertex3D) == 12);
    static_assert(offsetof(LineVertex3D, pos_coord) == 0);
    constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 3> mesh_input{{
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_SINT, 0, 0,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"DIRECTION", 0, DXGI_FORMAT_R32_FLOAT, 0, 24,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    }};
    constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 1> selection_input{{
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    }};

    PipelineSet pipelines;
    constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 3> character_input{{
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    }};
    Pipeline::Description description;
    try {
        description = Pipeline::LoadDescription(shader_root);
        pipelines.frame_constants = description.SelectConstants(preset);
    } catch (const std::runtime_error& error) {
        throw RenderError(RenderErrorCategory::AssetUnavailable, "D3D12", "LoadPipeline",
                          error.what(), {}, PathText(shader_root));
    }
    pipelines.has_linear_scene = std::any_of(description.passes.begin(), description.passes.end(),
        [](const auto& pass) { return pass.target == Pipeline::Target::LinearSceneDepth; });
    if (pipelines.has_linear_scene && sample_count > 1) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS quality{DXGI_FORMAT_R16G16B16A16_FLOAT, sample_count,
            D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
        CheckNative(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &quality, sizeof(quality)),
                    device, "CheckFeatureSupport", "Floating point color sample count");
        if (!quality.NumQualityLevels)
            throw RenderError(RenderErrorCategory::Unsupported, "D3D12", "CreatePipelines", "Requested sample count unavailable for floating point scene color");
    }
    pipelines.clear_color = description.clear_color;
    pipelines.clear_depth = description.clear_depth;
    pipelines.passes.reserve(description.passes.size());
    std::array<ComPtr<ID3D12RootSignature>, static_cast<std::size_t>(Pipeline::Binding::DisplayInputs) + 1> signatures;
    for (const auto& pass : description.passes) {
        auto& signature = signatures.at(static_cast<std::size_t>(pass.binding));
        if (!signature) signature = CreateRootSignature(device, pass.binding);
        pipelines.has_aux_target |= pass.target == Pipeline::Target::AuxColorDepth;
        pipelines.reads_aux_without_atlas |= !Pipeline::UsesTextureArray(pass.binding) && Pipeline::SampledTarget(pass.binding).has_value();
        const bool history = pass.target == Pipeline::Target::History;
        pipelines.has_history |= history;
        const bool color_history = pass.target == Pipeline::Target::ColorHistory;
        pipelines.has_color_history |= color_history;
        const bool scalar = pass.target == Pipeline::Target::Aux2FloatDepth;
        if (scalar) pipelines.aux2_extent = description.aux2_extent;
        const bool linear = Pipeline::IsLinearTarget(pass.target) ||
                            (pipelines.has_linear_scene && pass.target == Pipeline::Target::AuxColorDepth);
        const bool filter_target = Pipeline::IsLinearTarget(pass.target) && pass.target != Pipeline::Target::LinearSceneDepth;
        const auto pass_color = (scalar || history) ? DXGI_FORMAT_R32_FLOAT :
                                (linear || color_history) ? DXGI_FORMAT_R16G16B16A16_FLOAT : color_format;
        auto descriptor = PipelineDescriptor(signature.Get(), pass_color,
            (history || color_history || filter_target) ? DXGI_FORMAT_UNKNOWN : depth_format,
            (pass.target == Pipeline::Target::FrameColorDepth || pass.target == Pipeline::Target::LinearSceneDepth) ? sample_count : 1);
        if (pass.depth == Pipeline::Depth::Disabled) {
            descriptor.DepthStencilState.DepthEnable = FALSE;
            descriptor.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        }
        if (pass.blend != Pipeline::Blend::Opaque) {
            auto& output = descriptor.BlendState.RenderTarget[0];
            output.BlendEnable = TRUE;
            output.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            output.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            const bool clear_alpha = pass.blend == Pipeline::Blend::AlphaOverClearAlpha;
            output.SrcBlendAlpha = clear_alpha ? D3D12_BLEND_ZERO : D3D12_BLEND_ONE;
            output.DestBlendAlpha = clear_alpha ? D3D12_BLEND_ZERO : D3D12_BLEND_INV_SRC_ALPHA;
        }
        switch (pass.cull) {
        case Pipeline::Cull::Back:  descriptor.RasterizerState.CullMode = D3D12_CULL_MODE_BACK; break;
        case Pipeline::Cull::Front: descriptor.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT; break;
        case Pipeline::Cull::None:  descriptor.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; break;
        }
        const bool lines = pass.input == Pipeline::Input::SelectionLines;
        if (lines) {
            descriptor.InputLayout = {selection_input.data(), static_cast<UINT>(selection_input.size())};
            descriptor.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        } else if (pass.input == Pipeline::Input::CharacterMeshes) {
            descriptor.InputLayout = {character_input.data(), static_cast<UINT>(character_input.size())};
        } else if (pass.input == Pipeline::Input::SceneMeshes) {
            descriptor.InputLayout = {mesh_input.data(), static_cast<UINT>(mesh_input.size())};
        }
        const auto vertex_path = shader_root / pass.vertex_shader;
        const auto pixel_path = shader_root / pass.PixelShader(sample_count);
        const auto vertex = ReadShader(vertex_path);
        const auto pixel = ReadShader(pixel_path);
        descriptor.VS = {vertex.data(), vertex.size()};
        descriptor.PS = {pixel.data(), pixel.size()};
        auto& native = pipelines.passes.emplace_back(DrawPass{pass.name, pass.input, pass.binding, pass.target,
            pass.blend != Pipeline::Blend::Opaque, Pipeline::UsesFrameSnapshots(pass.binding) ? 2u : 0u, signature, {}});
        CheckNative(device->CreateGraphicsPipelineState(&descriptor, IID_PPV_ARGS(&native.state)), device,
                    pass.input == Pipeline::Input::CharacterMeshes ? "CreateGraphicsPipelineState(character)" :
                    lines ? "CreateGraphicsPipelineState(selection)" : pass.input == Pipeline::Input::SceneMeshes ?
                        "CreateGraphicsPipelineState(mesh)" : "CreateGraphicsPipelineState(fullscreen)",
                    "Pass: " + pass.name + "\nVS: " + PathText(vertex_path) + "\nPS: " + PathText(pixel_path));
    }
    return pipelines;
}

} // namespace SymoCraft::Rendering::Detail::D3D12
