#pragma once
#include "scene_mesh_adapter.h"

#include <symocraft/renderer/types.h>
#include <iosfwd>

namespace SymoCraft {
struct StartupOptions;

namespace Application::Detail {
Rendering::ColorSpace AtlasColorSpace(Rendering::Backend backend);
bool CheckRendererAssets(const StartupOptions& options, std::ostream& errors);
Rendering::RendererConfig MakeRendererConfig(const StartupOptions& options);
AppRendering::SceneMeshAdapter SelectSceneMeshAdapter(const StartupOptions& options);
}
}
