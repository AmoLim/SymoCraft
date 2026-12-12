#pragma once

#include <symocraft/pipeline/description.h>

namespace SymoCraft::Test {

// Texture diagnostics compare decoded texels with the asset's RGB values.
inline Pipeline::Constants TextureFixtureLighting(const std::filesystem::path& shader_root) {
    auto constants = Pipeline::LoadDescription(shader_root).SelectConstants();
    constants[0][3] = 0.0f; // No sunlit air between the diagnostic texel and the camera.
    constants[5] = {1.0f, 0.0f, 0.0f, 1.0f}; // Unit white fill on every face, no direct light.
    return constants;
}

} // namespace SymoCraft::Test
