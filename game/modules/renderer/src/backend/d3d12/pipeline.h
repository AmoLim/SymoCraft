#pragma once

#include <d3d12.h>
#include <dxgiformat.h>
#include <wrl/client.h>
#include <symocraft/pipeline/description.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace SymoCraft::Rendering::Detail::D3D12 {

struct DrawPass {
    std::string name;
    Pipeline::Input input;
    Pipeline::Binding binding;
    Pipeline::Target target;
    bool alpha_over{};
    unsigned history_table{}; // Zero when the pass has no frame snapshot table.
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_signature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
};

struct PipelineSet {
    std::array<float,4> clear_color{};
    float clear_depth = 1.f;
    std::array<std::array<float, 4>, 6> frame_constants{};
    bool has_aux_target = false;
    bool has_history = false;
    bool has_color_history = false;
    bool has_linear_scene = false;
    unsigned HistoryRtvs() const { return (has_history ? 2u : 0u) + (has_color_history ? 2u : 0u); }
    unsigned HistorySrvs() const { return (has_history ? 8u : 0u) + (has_color_history ? 10u : 0u); }
    bool reads_aux_without_atlas = false;
    std::array<std::uint32_t, 2> aux2_extent{};
    std::uint32_t AuxiliarySlots() const { return aux2_extent[0] ? 2u : static_cast<std::uint32_t>(has_aux_target); }
    std::vector<DrawPass> passes;
};

// Slot 0 exposes b0 to both stages: MVP (c0-c3), eye (c4), time (c5.x),
// view-ray right/up/forward (c6-c8), then pipeline-defined constants (c9-c14).
// WorldCharacters uses c6-c8 for the three affine object-to-world rows.
// The optional atlas and auxiliary tables follow the constants, in that order.
PipelineSet CreatePipelines(ID3D12Device* device,
                            const std::filesystem::path& shader_root,
                            DXGI_FORMAT color_format, DXGI_FORMAT depth_format,
                            std::uint32_t sample_count, std::string_view preset);

} // namespace SymoCraft::Rendering::Detail::D3D12
