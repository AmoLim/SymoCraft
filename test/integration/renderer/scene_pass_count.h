#pragma once

#include <symocraft/pipeline/description.h>
#include <algorithm>
#include <stdexcept>

namespace SymoCraft::Test {

struct PassCounts {
    std::size_t scene = 1;
    std::size_t fullscreen = 0;
};

inline PassCounts ReadPassCounts(const std::filesystem::path& shader_root) {
    const auto plan = Pipeline::LoadDescription(shader_root);
    const auto is_scene = [](const Pipeline::Pass& pass) {
        return pass.input == Pipeline::Input::SceneMeshes;
    };
    if (std::none_of(plan.passes.begin(), plan.passes.end(), [&](const auto& pass) {
            return is_scene(pass) && (pass.target == Pipeline::Target::FrameColorDepth ||
                                      pass.target == Pipeline::Target::LinearSceneDepth);
        }))
        throw std::runtime_error("Expected a scene pass drawing to the presented frame");
    const auto is_fullscreen = [](const Pipeline::Pass& pass) {
        return pass.input == Pipeline::Input::FullscreenTriangle;
    };
    return {
        static_cast<std::size_t>(std::count_if(plan.passes.begin(), plan.passes.end(), is_scene)),
        static_cast<std::size_t>(std::count_if(plan.passes.begin(), plan.passes.end(), is_fullscreen))
    };
}

}
