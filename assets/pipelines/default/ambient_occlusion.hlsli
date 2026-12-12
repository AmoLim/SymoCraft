#ifndef SYMOCRAFT_AMBIENT_OCCLUSION_HLSLI
#define SYMOCRAFT_AMBIENT_OCCLUSION_HLSLI

#include "draw_constants.hlsli"
#include "frame_depth.hlsli"
#include "shaft_dither.hlsli"

// Convert D3D perspective depth to the reference depth metric. The projection
// far plane is not the terrain render distance. Keep the sky at the endpoint.
float OcclusionDepth(float device_z)
{
    float n = camera_ray_right.w;
    float f = camera_ray_up.w;
    float z = n * f / lerp(f, n, device_z);
    return device_z >= 1.0f ? 1.0f : saturate(2.0f * z / (frame_render_distance + z));
}

float OcclusionTap(int2 pixel, int2 limit, float center)
{
    float z = OcclusionDepth(FrameDepths(clamp(pixel, int2(0, 0), limit)).y);
    float separation = 2.0f * (frame_render_distance - camera_ray_right.w) * (center - z);
    // Nearby blockers darken a contact. Remote silhouettes do not.
    return saturate(0.5f - separation) + saturate(0.5f * separation - 1.0f);
}

// COMPLEMENTARY SSAO quality 2 / intensity 100. Offsets are mirrored in pairs
// and jittered with the same tiled blue channel as the volumetric integrator.
float AmbientVisibility(int2 pixel, float device_depth, float2 noise_pixel)
{
    if (device_depth < 0.56f || device_depth >= 1.0f)
        return 1.0f;

    uint w, h;
    FrameDepthSize(w, h);
    int2 limit = int2(w, h) - 1;
    float depth = OcclusionDepth(device_depth);
    float range = lerp(camera_ray_right.w, frame_render_distance, depth);
    float radius = 0.4f * h / (length(camera_ray_up.xyz) * max(3.0f, range));
    float jitter = ShaftDither(noise_pixel, uint(frame_index));
    float visibility = 0.0f;
    [unroll] for (int i = 1; i <= 4; ++i)
    {
        float t = float(i) + jitter;
        float phase = 3.1415f * frac(t * 1.414f);
        float2 axis = float2(cos(phase), sin(phase)) * (t * 0.25f);
        float2 offset = radius * axis * axis;
        // D3D framebuffer y grows down.
        if (i & 1) offset.y = -offset.y;
        int2 delta = int2(round(offset));
        visibility += saturate(OcclusionTap(pixel - delta, limit, depth)
                             + OcclusionTap(pixel + delta, limit, depth));
    }
    return pow(visibility * 0.25f, 0.4f);
}

#endif
