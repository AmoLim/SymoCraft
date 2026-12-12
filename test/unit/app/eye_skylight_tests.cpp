#include "eye_skylight.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
void Require(bool condition, const char* why) {
    if (!condition) throw std::runtime_error(why);
}
}
int main(int argc, char** argv) try {
    using namespace SymoCraft;
    Require(argc == 2, "Expected production block definitions");
    std::ifstream cfg(argv[1], std::ios::binary);
    auto world = World::VoxelWorld::Create(World::BlockDefinition::FromConfig(std::string(std::istreambuf_iterator<char>(cfg),{})), {12});
    const glm::vec3 eye{0.5f,200.5f,0.5f};
    AppRendering::EyeSkylight light;
    Require(light.Update(*world,eye,0.0) == 1.0f, "Air beneath open sky must have lightmap level 240");
    Require(world->TryEdit({World::EditOperation::Set,{0,201,0},6}).status == World::EditStatus::Changed,
            "Expected an overhead opaque block");
    Require(light.Update(*world,eye,0,true) == 1.0f, "Paused lightmap history must be frozen");
    const float halfway = light.Update(*world,eye,0.25);
    Require(std::abs(halfway - 232.0f/240.0f) < 1e-5f, "Half-life or adjacent skylight level changed");
    const float continued = light.Update(*world,eye,0.05);
    const float expected = 14.0f/15.0f + (halfway - 14.0f/15.0f) * std::exp2(-0.2f);
    Require(std::abs(continued - expected) < 1e-6f, "Normalized sky brightness must retain fractional precision");
    AppRendering::EyeSkylight enclosed;
    Require(std::abs(enclosed.Update(*world,eye,0.0) - 14.0f/15.0f) < 1e-5f, "Sky light must propagate under a one-block overhang");
    AppRendering::EyeSkylight forest;
    std::cout << "seed 12 river-sunbeams eye sky=" << forest.Update(*world,{-51.5f,94.55f,-24.5f},0) << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
