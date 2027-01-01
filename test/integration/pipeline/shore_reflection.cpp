#include <symocraft/assets/asset_paths.h>
#include <symocraft/assets/character.h>
#include <symocraft/platform/window.h>
#include <symocraft/pipeline/description.h>
#include <symocraft/renderer/renderer.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <optional>
#include <utility>
#include <vector>

namespace {
using namespace SymoCraft;
using namespace SymoCraft::Rendering;

MeshData Quad(std::array<glm::ivec3, 4> corners, unsigned layer) {
    MeshData data;
    for (unsigned index : {0u, 1u, 2u, 0u, 2u, 3u})
        data.vertices.push_back({corners[index], {0.5f, 0.5f, static_cast<float>(layer)}, 0.0f});
    return data;
}

MeshData WaterGrid(int begin_x, int end_x, int begin_z = -12) {
    MeshData result;
    result.vertices.reserve(static_cast<std::size_t>(end_x - begin_x) * (6 - begin_z) * 6);
    for (int x = begin_x; x < end_x; ++x) {
        for (int z = begin_z; z < 6; ++z) {
            const auto tile = Quad({{{x+1,85,z}, {x,85,z}, {x,85,z+1}, {x+1,85,z+1}}}, 10);
            result.vertices.insert(result.vertices.end(), tile.vertices.begin(), tile.vertices.end());
        }
    }
    return result;
}

MeshData Riverbed(int y, unsigned layer) {
    auto result = Quad({{{12,y,-12}, {-12,y,-12}, {-12,y,6}, {12,y,6}}}, layer);
    for (auto& vertex : result.vertices) vertex.normal = -1.0f;
    return result;
}

TextureArrayData Atlas() {
    TextureArrayData atlas;
    atlas.width = atlas.height = 1;
    atlas.color_space = ColorSpace::SRGB;
    atlas.layers = 11;
    atlas.pixels.assign(4 * atlas.layers, 255);
    const auto set = [&](unsigned layer, std::array<std::uint8_t, 4> rgba) {
        std::copy(rgba.begin(), rgba.end(), atlas.pixels.begin() + 4 * layer);
    };
    set(1, {235, 20, 15, 255});
    set(2, {15, 230, 20, 255});
    set(3, {255, 255, 255, 0});
    set(4, {160, 160, 160, 255});
    set(5, {0, 0, 0, 255});
    set(6, {255, 0, 0, 255});
    set(10, {40, 120, 175, 255});
    return atlas;
}

glm::ivec2 Project(const Screenshot& image, const CameraParameters& camera, glm::vec3 position) {
    const auto forward = glm::normalize(camera.forward);
    const auto right = glm::normalize(glm::cross(forward, camera.up));
    const auto up = glm::cross(right, forward);
    const auto offset = position - camera.position;
    const double half_height = glm::dot(forward, offset) * std::tan(camera.vertical_fov_radians * 0.5);
    const int x = static_cast<int>(image.extent.width * 0.5 + glm::dot(right, offset) / half_height * image.extent.height * 0.5);
    const int y = static_cast<int>(image.extent.height * 0.5 - glm::dot(up, offset) / half_height * image.extent.height * 0.5);
    if (x < 0 || x >= static_cast<int>(image.extent.width) || y < 0 || y >= static_cast<int>(image.extent.height))
        throw std::runtime_error("Expected landmark outside viewport");
    return {x, y};
}

std::array<int, 3> Pixel(const Screenshot& image, int x, int y) {
    const auto pixel = 4 * (static_cast<size_t>(y) * image.extent.width + x);
    return {image.pixels.at(pixel), image.pixels.at(pixel + 1), image.pixels.at(pixel + 2)};
}

std::array<int, 3> Sample(const Screenshot& image, const CameraParameters& camera, glm::vec3 position) {
    const auto point = Project(image, camera, position);
    return Pixel(image, point.x, point.y);
}

Screenshot Capture(Renderer& renderer, Window& window, FrameInput& frame) {
    window.PollInt();
    ++frame.frame_id;
    auto result = renderer.Render(frame);
    if (!result.screenshot) throw std::runtime_error("Missing presented D3D12 screenshot");
    return std::move(*result.screenshot);
}

// Measure the lower silhouette of the red reflection, away from its side edges.
std::vector<int> ReflectedEdge(const Screenshot& image, const CameraParameters& camera) {
    const auto inside = Project(image, camera, {16,82,-7});
    const auto below = Project(image, camera, {16,78,-7});
    std::vector<int> rows;
    for (int x = inside.x-40; x <= inside.x+40; ++x) {
        int last_red = -1;
        for (int y = inside.y; y <= below.y; ++y) {
            const auto color = Pixel(image, x, y);
            if (color[0] - color[1] > 45) last_red = y;
        }
        if (last_red < inside.y || last_red == below.y)
            throw std::runtime_error("Reflected bank edge missing or outside measurement region");
        rows.push_back(last_red);
    }
    return rows;
}

// The submerged green panel extends beyond the finite sheet. Where the sheet
// ends, untouched green changes into water over green. This measures rasterized
// coverage: distorting the reflected texture on a stationary plane cannot move it.
std::vector<int> SurfaceEdge(const Screenshot& image, const CameraParameters& camera) {
    const auto edge = Project(image, camera, {10,85,-2});
    std::vector<int> rows;
    for (int x = edge.x-20; x <= edge.x+20; ++x) {
        const auto dry = Pixel(image, x, edge.y-9);
        // Identify the green panel by its hue even when the bank casts a shadow.
        if (dry[1] < 3 * std::max(dry[0], dry[2]) || dry[1] < 80)
            throw std::runtime_error("Missing green background at waterline");
        int y = edge.y-8;
        while (y <= edge.y+9) {
            const auto color = Pixel(image, x, y);
            if (std::abs(color[0]-dry[0]) > 22 || std::abs(color[2]-dry[2]) > 22) break;
            ++y;
        }
        if (y <= edge.y-8 || y > edge.y+9) throw std::runtime_error("Waterline outside measurement region");
        rows.push_back(y);
    }
    return rows;
}

constexpr std::array WavePhases{0.0f, 0.55f, 1.25f, 2.1f};

std::vector<Screenshot> WaveFrames(Platform::Runtime& runtime, const RendererConfig& config,
                                   FrameInput frame, bool split, std::optional<float> isolated_phase = {}) {
    auto window = Window::Create(runtime, "SymoCraft wave comparison", 640, 480, false, true, WindowMode::Native);
    Renderer renderer(*window, config);
    if (renderer.GetInfo().actual_samples != config.requested_samples)
        throw std::runtime_error("Unexpected D3D12 sample count");
    const auto atlas = renderer.CreateTextureArray(Atlas());
    std::vector<MeshDraw> draws;
    auto append = [&](MeshData mesh) { draws.push_back({renderer.CreateMesh(mesh), atlas}); };
    // Match triangle order across a real chunk boundary at x=16.
    if (split) {
        append(WaterGrid(4,16,-2));
        append(WaterGrid(16,28,-2));
    } else {
        append(WaterGrid(4,28,-2));
    }
    append(Quad({{{11,86,-7}, {21,86,-7}, {21,90,-7}, {11,90,-7}}}, 1));
    append(Quad({{{6,81,-4}, {12,81,-4}, {12,85,-4}, {6,85,-4}}}, 2));
    frame.draws = draws;
    std::vector<Screenshot> images;
    for (float seconds : WavePhases) {
        if (isolated_phase && seconds != *isolated_phase) continue;
        frame.animation_time_seconds = seconds;
        images.push_back(Capture(renderer, *window, frame));
    }
    for (const auto& draw : draws) renderer.DestroyMesh(draw.mesh);
    renderer.DestroyTextureArray(atlas);
    renderer.Shutdown();
    window->Destroy();
    return images;
}

void WaveContinuity(Platform::Runtime& runtime, const RendererConfig& config, FrameInput frame) {
    frame.camera.position = {16,88,8};
    frame.camera.forward = glm::normalize(glm::vec3{16,85,-7} - frame.camera.position);
    // Both submissions must see the same history, frame counter and animation time.
    // Keep moving clouds and their bloom out of the dry-bank color oracle.
    // Cloud motion, direct sunlight and reflected skylight have separate tests.
    auto wave_light = *frame.pipeline_constants;
    for (auto slot : {1,2,3,4})
        for (unsigned channel = 0; channel < 3; ++channel) wave_light[slot][channel] = 0.0f;
    wave_light[1][3] = 0.25f;
    frame.pipeline_constants = wave_light;
    const auto split = WaveFrames(runtime, config, frame, true);
    const auto combined = WaveFrames(runtime, config, frame, false);
    // For the exact dry material check, restart each shutter phase with the
    // same temporal state and jitter. Keep the continuous movies for motion.
    std::vector<Screenshot> dry_frames;
    for (float seconds : WavePhases)
        dry_frames.push_back(std::move(WaveFrames(runtime,config,frame,true,seconds).front()));
    const auto& reference = dry_frames.front();
    std::vector<int> previous_edge;
    int moving_intervals = 0;
    int largest_motion = 0;
    std::vector<int> previous_surface;
    int surface_motion = 0;
    int largest_seam_step = 0;
    for (std::size_t phase = 0; phase < split.size(); ++phase) {
        const auto& image = split[phase];
        if (combined[phase].pixels != image.pixels)
            throw std::runtime_error("Adjacent chunk draws do not match the continuous water grid");
        const auto edge = ReflectedEdge(image, frame.camera);
        const auto surface = SurfaceEdge(image, frame.camera);
        for (std::size_t i = 0; i < previous_surface.size(); ++i)
            surface_motion = std::max(surface_motion, std::abs(surface[i]-previous_surface[i]));
        previous_surface = surface;
        // Camera looks straight along -Z, so the x=16 seam projects to the
        // central column through the full reflected silhouette.
        for (int i = 38; i <= 42; ++i)
            largest_seam_step = std::max(largest_seam_step, std::abs(edge[i] - edge[i-1]));
        if (!previous_edge.empty()) {
            int motion = 0;
            for (std::size_t i = 0; i < edge.size(); ++i)
                motion = std::max(motion, std::abs(edge[i] - previous_edge[i]));
            largest_motion = std::max(largest_motion, motion);
            if (motion > 0) ++moving_intervals;

            // The sky behind the bank now moves. Compare fully covered bank pixels
            // separately from the sky on the other side of its antialiased edge.
            const auto top = Project(image, frame.camera, {16,90,-7});
            for (int x = top.x-40; x <= top.x+40; ++x) {
                for (int y = top.y+2; y <= top.y+4; ++y) {
                    const auto color = Pixel(dry_frames[phase],x,y);
                    if (color[0] - color[1] <= 60 || color != Pixel(reference,x,y)) {
                        const auto before = Pixel(reference,x,y);
                        std::cerr << "Dry bank at " << x << ',' << y << " phase " << phase << ": "
                                  << before[0] << ',' << before[1] << ',' << before[2] << " -> "
                                  << color[0] << ',' << color[1] << ',' << color[2] << std::endl;
                        throw std::runtime_error("Wave animation changed the dry bank");
                    }
                }
                const auto sky = Pixel(image,x,top.y-3);
                if (sky[0] - sky[1] > 60)
                    throw std::runtime_error("Dry bank moved above its silhouette");
            }
        }
        previous_edge = edge;
    }
    std::cout << "Reflected edge max movement " << largest_motion << " px, changed intervals "
              << moving_intervals << "/3, max adjacent step at chunk seam " << largest_seam_step
              << " px, free waterline movement " << surface_motion << " px" << std::endl;
    if (moving_intervals < 2 || largest_motion < 2)
        throw std::runtime_error("Expected progressive motion of the reflected silhouette");
    if (surface_motion < 1)
        throw std::runtime_error("The free water surface edge has not risen or fallen");
    if (largest_seam_step > 2)
        throw std::runtime_error("Reflected silhouette has a discontinuity at the chunk seam");


}

int GreenDifference(const Screenshot& first, const Screenshot& second, glm::ivec2 point, int radius) {
    int maximum = 0;
    for (int y = point.y - radius; y <= point.y + radius; ++y)
        for (int x = point.x - radius; x <= point.x + radius; ++x)
            maximum = std::max(maximum, Pixel(first, x, y)[1] - Pixel(second, x, y)[1]);
    return maximum;
}

void DaySky(Renderer& renderer, Window& window, FrameInput& frame, TextureArrayHandle atlas,
            MeshHandle water, const std::filesystem::path& shader_root) {
    const auto daytime = Pipeline::LoadDescription(shader_root).SelectConstants("day");
    const glm::vec3 sun = glm::normalize(glm::vec3{daytime[0][0], daytime[0][1], daytime[0][2]});
    const glm::vec3 mirror{sun.x, -sun.y, sun.z};
    const auto bed = renderer.CreateMesh(Riverbed(84, 2));
    const std::array<MeshDraw, 2> river{{{water, atlas}, {bed, atlas}}};
    frame.draws = river;
    frame.camera.position = {0, 88, 5};
    auto capture_without_green = [&](std::size_t parameter) {
        auto colors = daytime;
        colors[parameter][1] = 0;
        frame.pipeline_constants = colors;
        auto shot = Capture(renderer, window, frame);
        frame.pipeline_constants.reset();
        return shot;
    };
    // The same celestial direction must project to different pixels as the camera turns.
    for (float yaw_offset : {0.0f, 0.18f}) {
        // The afternoon disk and its mirror lie farther apart than one vertical
        // field of view. Measure each with the same yaw offset and the correct pitch.
        auto green_change = [&](glm::vec3 direction, int radius) {
            frame.camera.forward = glm::normalize(direction + glm::vec3{yaw_offset,0,0});
            const auto day = Capture(renderer, window, frame);
            const auto sun_edit = capture_without_green(4);
            const auto projected = Project(day, frame.camera, frame.camera.position + direction * 100.0f);
            return GreenDifference(day, sun_edit, projected, radius);
        };
        const int disk_change = green_change(sun, 4);
        const int mirror_change = green_change(mirror, 9);
        std::cout << "Sun green-channel change at projected disk/reflection: "
                  << disk_change << "/" << mirror_change << '\n';
        if (disk_change < 50 || mirror_change < 25)
            throw std::runtime_error("The sun or its reflection missed its projected direction");
    }
    frame.camera.forward = {0, 0, -1};
    const auto day = Capture(renderer, window, frame);
    const auto cloud_edit = capture_without_green(3);
    std::array<int, 2> visible{};
    // Upper sky and the part of the visible water sheet backed by the solid bed.
    for (int x = 175; x < 465; x += 2) {
        for (int y = 20; y < 225; y += 2)
            visible[0] += Pixel(day,x,y)[1] - Pixel(cloud_edit,x,y)[1] > 18;
        for (int y = 317; y < 380; y += 2)
            visible[1] += Pixel(day,x,y)[1] - Pixel(cloud_edit,x,y)[1] > 12;
    }
    std::cout << "Cloud-sensitive samples in sky/water: " << visible[0] << "/" << visible[1] << '\n';
    if (visible[0] < 50 || visible[1] < 20)
        throw std::runtime_error("Expected visible clouds in both sky and water");
    // Track cloud coverage at fixed directions. Removing only cloud green isolates
    // the cloud mask from the gradient, sun and the moving water surface.
    frame.animation_time_seconds += 8.0f;
    const auto later = Capture(renderer, window, frame);
    const auto later_cloud_edit = capture_without_green(3);
    int drift = 0;
    for (int y = 20; y < 225; y += 2)
        for (int x = 100; x < 540; x += 2) {
            const bool before = Pixel(day,x,y)[1] - Pixel(cloud_edit,x,y)[1] > 18;
            const bool after = Pixel(later,x,y)[1] - Pixel(later_cloud_edit,x,y)[1] > 18;
            drift += before != after;
        }
    std::cout << "Fixed-view cloud coverage changes in eight seconds: " << drift << std::endl;
    if (drift < 100)
        throw std::runtime_error("Cloud silhouettes stayed stationary at a fixed camera");
    // A bank face in front of the disk must cover the corresponding sky region.
    constexpr int bank_z = 3;
    const auto at_bank = frame.camera.position + sun * ((bank_z - frame.camera.position.z) / sun.z);
    const int x = static_cast<int>(std::floor(at_bank.x)), y = static_cast<int>(std::floor(at_bank.y));
    const auto bank = renderer.CreateMesh(Quad({{{x-1,y-1,bank_z},{x+2,y-1,bank_z},{x+2,y+2,bank_z},{x-1,y+2,bank_z}}}, 6));
    const std::array<MeshDraw, 1> dry{{{bank, atlas}}};
    frame.draws = dry;
    frame.camera.forward = sun;
    const auto covered = Capture(renderer, window, frame);
    const auto disk = Project(covered, frame.camera, at_bank);
    const auto color = Pixel(covered,disk.x,disk.y);
    std::cout << "Foreground bank over sun RGB " << color[0] << "," << color[1] << "," << color[2] << std::endl;
    if (color[0] - color[1] < 100)
        throw std::runtime_error("Foreground bank did not occlude the sun");
    frame.draws = {};
    renderer.DestroyMesh(bank);
    renderer.DestroyMesh(bed);
}

// Compare the same receiver with and without an elevated block along the sun ray.
void CastShadow(Renderer& renderer, Window& window, FrameInput& frame, TextureArrayHandle atlas,
                const std::filesystem::path& shader_root) {
    const auto day = Pipeline::LoadDescription(shader_root).SelectConstants("day");
    const glm::vec3 light{day[0][0], day[0][1], day[0][2]};
    const glm::vec3 receiver = glm::vec3{4,94,-16} - light * (4.0f / light.y);
    const auto ground = renderer.CreateMesh(Quad({{{14,90,-24},{-14,90,-24},{-14,90,12},{14,90,12}}},1));
    const std::array<glm::ivec3,4> roof{{{7,94,-19},{1,94,-19},{1,94,-13},{7,94,-13}}};
    const auto canopy = renderer.CreateMesh(Quad(roof,1));
    const std::array<MeshDraw,2> draws{{{ground,atlas},{canopy,atlas}}};
    frame.camera.position = {0,105,7};
    frame.camera.forward = glm::normalize(receiver - frame.camera.position);
    frame.draws = std::span(draws).first(1);
    const auto direct = Capture(renderer,window,frame);
    frame.draws = draws;
    const auto shade = Capture(renderer,window,frame);
    renderer.UpdateMesh(canopy,Quad(roof,3));
    const auto cutout = Capture(renderer,window,frame);
    const auto red = [&](const Screenshot& image, glm::vec3 offset) {
        return Sample(image,frame.camera,receiver + offset)[0];
    };
    const glm::vec3 center{0}, outside{7,0,0};
    std::cout << "Receiver red in sun/shadow/transparent cutout: " << red(direct,center) << '/'
              << red(shade,center) << '/' << red(cutout,center) << std::endl;
    if (red(direct,center) - red(shade,center) < 12 ||
        std::abs(red(direct,center) - red(cutout,center)) > 2 ||
        std::abs(red(direct,outside) - red(shade,outside)) > 2)
        throw std::runtime_error("Expected a directional cast shadow with a lit cutout and lit exterior");
    frame.draws = {};
    renderer.DestroyMesh(canopy);
    renderer.DestroyMesh(ground);
}

// Keep the visible background fixed. The test board is above the sightline;
// only sunlight reaching the air in front of the camera passes through it.
void AirLighting(Renderer& renderer, Window& window, FrameInput& frame, TextureArrayHandle atlas,
                 const std::filesystem::path& shader_root) {
    frame.camera.position = {0,90,0};
    frame.camera.forward = {0,0,-1};
    frame.render_distance_blocks = 256.0f;
    frame.eye_sky_brightness = 1.0f;
    // A dark horizon leaves headroom for the strongest forest contribution.
    auto day = Pipeline::LoadDescription(shader_root).SelectConstants("day");
    for (auto slot : {1,2,3})
        for (int channel = 0; channel < 3; ++channel)
            day[slot][channel] = 0.12f;
    frame.pipeline_constants = day;
    auto advance = [&](std::span<const MeshDraw> draws, int count) {
        frame.draws = draws;
        frame.request_screenshot = false;
        for (int i = 0; i < count; ++i) {
            frame.animation_time_seconds += 1.0f / 15.0f;
            ++frame.frame_id;
            window.PollInt();
            if (renderer.Render(frame).status != FrameStatus::Presented)
                throw std::runtime_error("Missing frame during scene history adaptation");
        }
        frame.request_screenshot = true;
    };
    const float sun_crossing_x = 4.0f * day[0][0] / day[0][1];
    const int middle = static_cast<int>(std::floor(sun_crossing_x));
    // Put the central ray through the middle of a one-block leaf gap. The
    // half-block sun-facing neighbors fall just outside the opening.
    frame.camera.position.x = middle + 0.5f - sun_crossing_x;
    const int near_z = static_cast<int>(std::floor(4.0f * day[0][2] / day[0][1]));
    auto strip = [near_z](int lo, int hi, unsigned layer) {
        return Quad({{{hi,94,near_z-34},{lo,94,near_z-34},{lo,94,near_z},{hi,94,near_z}}}, layer);
    };
    const auto left = renderer.CreateMesh(strip(middle-14,middle,1));
    const auto right = renderer.CreateMesh(strip(middle+1,middle+14,1));
    const auto insert = renderer.CreateMesh(strip(middle,middle+1,1));
    const std::array<MeshDraw,3> board{{{left,atlas},{right,atlas},{insert,atlas}}};
    advance({},90);
    frame.draws = std::span(board).first(2);
    const auto outside = Capture(renderer,window,frame);
    frame.draws = {};
    const auto open_sky = Capture(renderer,window,frame);
    const auto canopy = renderer.CreateMesh(Quad({{{-96,102,-96},{96,102,-96},
                                                  {96,102,96},{-96,102,96}}},1));
    const std::array<MeshDraw,1> canopy_draw{{{canopy,atlas}}};
    advance(canopy_draw,260);
    frame.draws = {};
    const auto unblocked = Capture(renderer,window,frame);
    advance(canopy_draw,12);
    frame.draws = board;
    const auto solid = Capture(renderer,window,frame);
    advance(canopy_draw,12);
    frame.draws = std::span(board).first(2);
    const auto aperture = Capture(renderer,window,frame);
    renderer.UpdateMesh(insert,strip(middle,middle+1,3));
    advance(canopy_draw,12);
    frame.draws = board;
    const auto transparent = Capture(renderer,window,frame);

    const int cx = static_cast<int>(outside.extent.width / 2);
    const int cy = static_cast<int>(outside.extent.height / 2);
    // Average the same 9x9 patch around the horizontal sightline in every frame.
    auto luminance = [&](const Screenshot& image) {
        double sum = 0;
        for (int y = cy-4; y <= cy+4; ++y)
            for (int x = cx-4; x <= cx+4; ++x) {
                const auto c = Pixel(image,x,y);
                sum += 0.2126*c[0] + 0.7152*c[1] + 0.0722*c[2];
            }
        return sum / 81;
    };
    const double open_air = luminance(outside);
    const double full_light = luminance(unblocked);
    const double shadow = luminance(solid);
    const double hole = luminance(aperture);
    const double alpha = luminance(transparent);
    std::cout << "Off-disk air luminance, gap with open history / clear ray with forest history / board / gap / cutout: "
              << open_air << " / " << full_light << " / " << shadow << " / "
              << hole << " / " << alpha << std::endl;
    // An unobstructed ray sees the same broad daylight at either history value.
    // The forest enhancement instead requires opposed blockers around a lit path.
    const double uniform_shift = std::abs(full_light - luminance(open_sky));
    std::cout << "Unobstructed ray response to forest history " << uniform_shift << std::endl;
    if (hole - open_air < 1.0 || hole - shadow < 1.0 ||
        std::abs(alpha - hole) > 1.0 || uniform_shift > 2.0)
        throw std::runtime_error("Expected localized forest shafts through a physical or alpha opening");
    // A black receiver contributes no surface radiance. Moving it changes the
    // length of the integration path while keeping the sampled texel black.
    auto black_face = [](int z) {
        return Quad({{{-5,89,z},{5,89,z},{5,91,z},{-5,91,z}}},5);
    };
    const auto backstop = renderer.CreateMesh(black_face(-8));
    const std::array<MeshDraw,1> receiver{{{backstop,atlas}}};
    auto sample_receiver = [&] {
        advance(canopy_draw,12);
        frame.draws = receiver;
        return luminance(Capture(renderer,window,frame));
    };
    const double near_receiver = sample_receiver();
    renderer.UpdateMesh(backstop,black_face(-32));
    const double far_receiver = sample_receiver();
    std::cout << "Forest air in front of a black surface at 8 / 32 blocks: "
              << near_receiver << " / " << far_receiver << std::endl;
    if (far_receiver - near_receiver < 3.0)
        throw std::runtime_error("A more distant black receiver must expose a longer sunlit path");
    frame.draws = {};
    renderer.DestroyMesh(backstop);
    frame.pipeline_constants.reset();
    renderer.DestroyMesh(canopy);
    renderer.DestroyMesh(insert);
    renderer.DestroyMesh(right);
    renderer.DestroyMesh(left);
}

// A neutral texel separates the incident light's color from the material hue.
void SurfaceLighting(Renderer& renderer, Window& window, FrameInput& frame, TextureArrayHandle atlas,
                     const std::filesystem::path& shader_root) {
    const auto floor = renderer.CreateMesh(Quad({{{9,90,-1},{9,90,-7},{1,90,-7},{1,90,-1}}},4));
    const auto wall = renderer.CreateMesh(Quad({{{6,90,1},{6,90,7},{6,98,7},{6,98,1}}},4));
    const std::array<MeshDraw,2> draws{{{floor,atlas},{wall,atlas}}};
    frame.draws = draws;
    // Isolate the surface irradiance from temporal atmospheric lighting. A sun
    // below the shaft cutoff still lights the test floor. Preserve its original
    // normal irradiance and azimuth so the backlit wall receives only sky fill.
    auto crosslit = Pipeline::LoadDescription(shader_root).SelectConstants("day");
    constexpr float elevation_component = 0.04f;
    const auto horizontal = glm::normalize(glm::vec2{crosslit[0][0], crosslit[0][2]})
                          * std::sqrt(1.0f - elevation_component * elevation_component);
    crosslit[5][1] *= crosslit[0][1] / elevation_component;
    crosslit[0][0] = horizontal.x;
    crosslit[0][1] = elevation_component;
    crosslit[0][2] = horizontal.y;
    frame.pipeline_constants = crosslit;
    frame.camera.position = {-9,98,0};
    frame.camera.forward = glm::normalize(glm::vec3{5,93,0} - frame.camera.position);
    const auto day = Capture(renderer,window,frame);
    auto ambient_only = crosslit;
    ambient_only[5][1] = 0.0f;
    frame.pipeline_constants = ambient_only;
    const auto ambient = Capture(renderer,window,frame);
    frame.pipeline_constants.reset();
    const glm::vec3 floor_point{5,90,-4}, wall_point{6,94,4};
    const auto lit = Sample(day,frame.camera,floor_point);
    const auto open_sky = Sample(ambient,frame.camera,floor_point);
    const auto side = Sample(ambient,frame.camera,wall_point);
    const auto backlit = Sample(day,frame.camera,wall_point);
    std::cout << "Gray material RGB in sun / sky fill / backlit wall: "
              << lit[0] << ',' << lit[1] << ',' << lit[2] << " / "
              << open_sky[0] << ',' << open_sky[1] << ',' << open_sky[2] << " / "
              << backlit[0] << ',' << backlit[1] << ',' << backlit[2] << std::endl;
    if (lit[0] < 155 || lit[0] <= lit[2] || open_sky[2] - open_sky[0] < 8 ||
        lit[0] - open_sky[0] < 20 || open_sky[1] - side[1] < 8 || side != backlit)
        throw std::runtime_error("Expected a warm sunlit top, cool sky fill and less ambient light on the backlit wall");
    frame.draws = {};
    renderer.DestroyMesh(wall);
    renderer.DestroyMesh(floor);
}

// Render the shipped mesh on a gray floor. A roof outside the camera ray
// blocks the sun, and the projected head lands clear of the visible body.
void VillagerLighting(Renderer& renderer, Window& window, FrameInput& frame, TextureArrayHandle atlas,
                      const std::filesystem::path& shader_root) {
    const auto day = Pipeline::LoadDescription(shader_root).SelectConstants("day");
    const glm::vec3 sun{day[0][0], day[0][1], day[0][2]};
    const auto ground = renderer.CreateMesh(Quad({{{10,90,-10},{-10,90,-10},{-10,90,10},{10,90,10}}},4));
    const auto roof = renderer.CreateMesh(Quad({{{5,94,-4},{0,94,-4},{0,94,1},{5,94,1}}},4));
    const std::array<MeshDraw,2> draws{{{ground,atlas},{roof,atlas}}};
    const auto model = renderer.CreateCharacterMesh(Assets::LoadCharacter(Assets::Resolve("characters/Bracken.glb")));
    std::array villagers{CharacterDraw{model}, CharacterDraw{model}};
    for (auto& draw : villagers) {
        draw.scene_lighting = true;
        draw.object_transform[3] = {0,90,0,1};
    }
    villagers[1].object_transform[3].x = 2.0f;
    frame.camera.position = {3,94,5};
    frame.camera.forward = glm::normalize(glm::vec3{0,91,0} - frame.camera.position);
    frame.draws = std::span(draws).first(1);
    frame.characters = villagers;
    const auto lit = Capture(renderer, window, frame);
    frame.draws = draws;
    const auto shade = Capture(renderer, window, frame);
    frame.draws = std::span(draws).first(1);
    frame.characters = std::span(villagers).last(1);
    const auto removed = Capture(renderer, window, frame);
    villagers[0].scene_lighting = false;
    frame.characters = villagers;
    const auto unlit = Capture(renderer, window, frame);

    const glm::vec3 receiver = glm::vec3{0,91.5f,0} - sun * (1.5f / sun.y);
    const auto red = [&](const Screenshot& shot, glm::vec3 point) {
        return Sample(shot, frame.camera, point)[0];
    };
    const glm::vec3 top{0,91.83f,0};
    const int direct = red(lit, top), covered = red(shade, top);
    const int shadow = red(lit, receiver), clear = red(removed, receiver);
    std::cout << "Bracken top lit/covered " << direct << '/' << covered
              << ", floor cast/removed/unlit " << shadow << '/' << clear << '/' << red(unlit, receiver) << std::endl;
    if (direct - covered < 12 || covered < 1 || clear - shadow < 12 ||
        std::abs(clear - red(unlit, receiver)) > 5 ||
        std::abs(red(lit, receiver + glm::vec3{2,0,0}) - red(removed, receiver + glm::vec3{2,0,0})) > 5)
        throw std::runtime_error("Expected independent Bracken lighting, shadow casting and removal");
    frame.draws = {};
    frame.characters = {};
    renderer.DestroyCharacterMesh(model);
    renderer.DestroyMesh(roof);
    renderer.DestroyMesh(ground);
}

void Run(unsigned samples) {
    Platform::Runtime runtime;
    RendererConfig config;
    config.shader_asset_root = Assets::Resolve("shaders/d3d12");
    config.requested_samples = samples;
    config.vsync = false;
    FrameInput frame;
    frame.request_screenshot = true;
    // The low horizontal sun keeps the texture and edge tests independent of the
    // changing temporal phase of shafts. Daytime illumination is exercised below.
    auto crosslit = Pipeline::LoadDescription(config.shader_asset_root).SelectConstants("day");
    const float sun_x = crosslit[0][0];
    crosslit[0][0] = -crosslit[0][2];
    crosslit[0][2] = sun_x;
    crosslit[0][1] = 0.0f;
    frame.pipeline_constants = crosslit;
    WaveContinuity(runtime, config, frame);
    auto window = Window::Create(runtime, "SymoCraft shoreline reflection probe", 640, 480, false, true, WindowMode::Native);
    Renderer renderer(*window, config);
    if (renderer.GetInfo().actual_samples != config.requested_samples)
        throw std::runtime_error("Unexpected D3D12 sample count");
    const auto atlas = renderer.CreateTextureArray(Atlas());
    const auto water = renderer.CreateMesh(WaterGrid(-12,12));
    const std::array<glm::ivec3, 4> face{{{-1,85,-7}, {1,85,-7}, {1,91,-7}, {-1,91,-7}}};
    const auto landmark = renderer.CreateMesh(Quad(face, 1));
    const std::array<MeshDraw, 2> draws{{{water, atlas}, {landmark, atlas}}};
    frame.draws = draws;
    for (float x : {0.0f, 4.0f}) {
        frame.camera.position = {x, 88, 8};
        frame.camera.forward = glm::normalize(glm::vec3{0, 85, -7} - frame.camera.position);
        for (unsigned layer : {1u, 2u}) {
            renderer.UpdateMesh(landmark, Quad(face, layer));
            window->PollInt();
            ++frame.frame_id;
            const auto result = renderer.Render(frame);
            if (!result.screenshot) throw std::runtime_error("Expected presented D3D12 screenshot");
            // The real landmark is three units above the plane. Its mirror is three below.
            for (float y : {88.0f, 82.0f}) {
                const auto color = Sample(*result.screenshot, frame.camera, {0, y, -7});
                const int difference = color[0] - color[1];
                if ((layer == 1 && difference < 60) || (layer == 2 && difference > -60))
                    throw std::runtime_error("Landmark or its reflected image failed to follow the scene edit");
            }
        }
    }
    const auto bed = renderer.CreateMesh(Riverbed(84, 1));
    const std::array<MeshDraw, 2> river{{{water, atlas}, {bed, atlas}}};
    frame.draws = river;
    frame.camera.position = {0, 96, 3};
    frame.camera.forward = glm::normalize(glm::vec3{0, 85, 0} - frame.camera.position);
    // Change only the bed material. How much of that edit reaches the pixel measures transmission.
    std::array<int, 3> contrast{};
    const std::array depths{1, 4, 12};
    for (std::size_t i = 0; i < depths.size(); ++i) {
        std::array<std::array<int, 3>, 2> colors{};
        for (unsigned layer : {1u, 2u}) {
            renderer.UpdateMesh(bed, Riverbed(85 - depths[i], layer));
            window->PollInt();
            ++frame.frame_id;
            const auto result = renderer.Render(frame);
            if (!result.screenshot) throw std::runtime_error("Missing riverbed readback");
            colors[layer - 1] = Sample(*result.screenshot, frame.camera, {0, 85, 0});
        }
        contrast[i] = (colors[0][0] - colors[1][0]) + (colors[1][1] - colors[0][1]);
        std::cout << "Riverbed depth " << depths[i] << ", material contrast " << contrast[i] << '\n';
    }
    if (contrast[0] < 120 || contrast[1] >= contrast[0] || contrast[2] >= contrast[1] ||
        contrast[2] > contrast[0] / 4)
        throw std::runtime_error("Expected a visible shallow bed with decreasing material contrast at depth");
    frame.pipeline_constants.reset();
    DaySky(renderer, *window, frame, atlas, water, config.shader_asset_root);
    CastShadow(renderer, *window, frame, atlas, config.shader_asset_root);
    SurfaceLighting(renderer, *window, frame, atlas, config.shader_asset_root);
    VillagerLighting(renderer, *window, frame, atlas, config.shader_asset_root);
    AirLighting(renderer, *window, frame, atlas, config.shader_asset_root);
    renderer.DestroyMesh(bed);
    renderer.DestroyMesh(landmark);
    renderer.DestroyMesh(water);
    renderer.DestroyTextureArray(atlas);
    renderer.Shutdown();
    window->Destroy();
    window.reset();
    runtime.Shutdown();
}
}

int main() {
    try {
        for (unsigned samples : {1u,4u}) {
            std::cout << "Requested D3D12 samples " << samples << std::endl;
            Run(samples);
        }
        std::cout << "Shoreline edits, depth-dependent transmission, animated reflections and chunk continuity passed.\n";
        return 0;
    } catch (const SymoCraft::Rendering::RenderError& error) {
        std::cerr << error.what() << ' ' << error.NativeCode() << ' ' << error.Diagnostic() << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
