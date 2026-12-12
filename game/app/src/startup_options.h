#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace SymoCraft {
    inline constexpr std::string_view RiverShadowCheckpoint = "river-shadow";
    inline constexpr std::string_view RiverSunbeamsCheckpoint = "river-sunbeams";

    struct StartupOptions {
        std::optional<std::uint32_t> seed;
        unsigned int frame_limit = 0;
        bool check_assets = false;
        bool world_summary = false;
        bool regression_scene = false;
        bool test_edits = false;
        std::string_view checkpoint = "spawn";
        std::string_view profile_scenario;
        std::string_view npc_scene;
        unsigned scenario_seconds = 60;
        unsigned width = 1920, height = 1080;
        bool vsync = false;
        std::string_view renderer = "d3d12";
        std::uint32_t requested_samples = 4;
        bool enable_validation = true;
        std::string_view sky_preset; // Empty selects the bundled pipeline default.
    };

    // Throws invalid_argument; views refer to the caller's argument storage.
    StartupOptions ParseStartupOptions(std::span<const std::string_view> arguments);
    inline constexpr std::string_view StartupUsage =
        "Usage: SymoCraft [--check-assets [--renderer opengl|d3d12|vulkan] [--sky day|noon|sunset] | "
        "[--renderer opengl|d3d12|vulkan] [--msaa 1|2|4|8|16|32] [--validation 0|1] "
        "[--sky day|noon|sunset] [--seed 0..4294967295] "
        "[--scene terrain|regression] [--checkpoint NAME (seed 12: river-shadow on the bank, river-sunbeams beneath the canopy)] [--test-edits] [--npc-scene independent|contest|demo] "
        "[--world-summary | --smoke-frames 1..10000]] or "
        "SymoCraft --profile-scenario static|walk|edit [--scenario-seconds 1..1200] [--seed N] "
        "[--renderer opengl|d3d12|vulkan] [--msaa 1|2|4|8|16|32] [--validation 0|1] "
        "[--width 1920 --height 1080 --vsync 0|1] [--sky day|noon|sunset]";
}
