#include "draw_constants.hlsli"
#include "sun_projection.hlsli"
#include "frame_depth.hlsli"

Texture2D<float> previous_value : register(t3);

// Measure the canopy along nearby sun rays. The shadow map records the first
// solid surface seen by the sun, including the atlas's actual holes in leaves.
float NearbyCanopy()
{
    uint width, height;
    sun_depth.GetDimensions(width, height);
    SunBasis sun = MakeSunBasis();
    float2 focus = SunFocus(sun);
    float3 eye = camera_position_world.xyz;
    float2 forward = camera_ray_forward.xz;
    float2 horizontal_right = camera_ray_right.xz;
    float2 side = horizontal_right / max(length(horizontal_right), 1e-5f);
    // The footprint extends across the air visible in front of the player.
    // When looking straight up or down, keep a centered patch instead.
    float2 heading = float2(-side.y, side.x);
    if (dot(heading, forward) < 0.0f) heading = -heading;
    float looking_forward = saturate(length(forward));
    float covered = 0;
    [loop] for (int row = 0; row < 5; ++row)
    {
        [loop] for (int col = 0; col < 5; ++col)
        {
            float2 offset = (2.0f * (col - 2)) * side +
                            (2.0f * (row - 2) + 4.5f * looking_forward) * heading;
            float3 reference_position = eye + float3(offset.x, 2, offset.y);
            float2 uv = SunMapUv(WarpSunPlane(SunPlane(reference_position, sun) - focus));
            int2 at = clamp(int2(uv * float2(width, height)), 0, int2(width, height) - 1);
            float stored = sun_depth.Load(int3(at, 0));
            if (stored >= 1.0f) continue;
            float3 caster = (reference_position - eye) + (SunDepth(reference_position, sun) - stored) * ShadowDepth * sun.toward_sun;
            // Ignore the terrain below the player and distant hills that share
            // the same projected texel. Only low, nearby cover encloses the view.
            if (caster.y > 0.5f && caster.y < 18.0f && dot(caster.xz, caster.xz) < CanopyRange * CanopyRange)
                covered += 1.0f;
        }
    }
    return covered / 25.0f;
}

float NearUpperCover()
{
    uint width, height;
    FrameDepthSize(width, height);
    float covered = 0;
    [unroll] for (int row = 0; row < 2; ++row)
    {
        [unroll] for (int col = 0; col < 5; ++col)
        {
            float2 uv = float2((col + 0.5f) / 5.0f, 0.1f + 0.25f * row);
            int2 at = min(int2(uv * float2(width, height)), int2(width, height) - 1);
            float depth = FrameDepths(at).y;
            if (depth >= 1.0f) continue;
            float near_plane = camera_ray_right.w;
            float far_plane = camera_ray_up.w;
            float axial = near_plane * far_plane / ((1.0f - depth) * far_plane + depth * near_plane);
            float2 ndc = (uv - 0.5f) * float2(2, -2);
            float3 position = axial * (camera_ray_forward.xyz + ndc.x * camera_ray_right.xyz +
                                        ndc.y * camera_ray_up.xyz);
            if (position.y > 0.25f && dot(position, position) < CanopyRange * CanopyRange)
                covered += 1.0f;
        }
    }
    return covered * 0.1f;
}

float HistoryPS() : SV_TARGET
{
    float before = previous_value.Load(int3(0,0,0));
    float seconds = camera_ray_forward.w;
    if (seconds <= 0) return before;
    uint interval = uint(max(1.0f, floor(0.06666f / seconds + 0.5f)));
    if (uint(frame_index) % interval != 0) return before;
    float canopy = NearbyCanopy();
    float view_cover = NearUpperCover();
    // Coverage estimates from the near sun map and opaque upper view. Zero
    // samples in both agree on open sky; no contrast remap is applied.
    float enclosure = 1.0f - (1.0f - canopy) * (1.0f - view_cover);
    float target = round(saturate(enclosure) * 255.0f);
    float current = round(before * 255.0f);
    float step_down = view_cover <= 0.2f ? 3.0f : 2.0f;
    return (current + clamp(target - current, -step_down, 1.0f)) / 255.0f;
}
