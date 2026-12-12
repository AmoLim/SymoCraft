#include "draw_constants.hlsli"
#include "frame_depth.hlsli"

Texture2D<float4> temporal_current : register(t7);
Texture2D<float4> temporal_history : register(t8);

cbuffer TemporalCamera : register(b1)
{
    column_major float4x4 previous_clip_from_current_eye_relative_world;
    float4 temporal_state; // camera translation in blocks, history valid
};

struct TemporalVertex
{
    float4 position : SV_POSITION;
    float3 eye_ray : TEXCOORD0;
};

TemporalVertex TemporalVS(uint id : SV_VertexID)
{
    float2 ndc = float2(id == 2 ? 3.0f : -1.0f, id == 1 ? 3.0f : -1.0f);
    TemporalVertex result;
    result.position = float4(ndc, 0, 1);
    result.eye_ray = camera_ray_forward.xyz + ndc.x * camera_ray_right.xyz + ndc.y * camera_ray_up.xyz;
    return result;
}

// Cardinal cubic basis at offsets [-1, 0, 1, 2], tension 0.7. Keeping the
// twelve non-corner texels is the expansion of five bilinear cross samples.
float4 HistoryKernel(float fraction)
{
    float t = fraction;
    float rest = 1.0f - t;
    float outside_left = -0.7f * t * rest * rest;
    float outside_right = -0.7f * rest * t * t;
    float center_left = rest * (1.0f + t - 1.3f * t * t);
    return float4(outside_left, center_left, 1.0f - center_left - outside_left - outside_right, outside_right);
}

float3 FilterHistory(float2 uv, int2 size)
{
    float2 pixel = uv * float2(size) - 0.5f;
    int2 base = int2(floor(pixel)) - 1;
    float4 wx = HistoryKernel(frac(pixel.x));
    float4 wy = HistoryKernel(frac(pixel.y));
    float3 rgb = 0;
    float mass = 0;
    [unroll] for (int y = 0; y < 4; ++y)
    {
        [unroll] for (int x = 0; x < 4; ++x)
        {
            if ((x == 1 || x == 2) || (y == 1 || y == 2))
            {
                int2 tap = clamp(base + int2(x, y), 0, size - 1);
                float4 history = temporal_history.Load(int3(tap, 0));
                float weight = wx[x] * wy[y];
                // Bypassed materials display their RGB but contribute black to
                // the following frame, just as a separate history output would.
                rgb += history.rgb * history.a * weight;
                mass += weight;
            }
        }
    }
    return rgb / mass;
}

float2 NativeAxialDistances(float2 depths)
{
    float near_plane = camera_ray_right.w;
    float far_plane = camera_ray_up.w;
    return (near_plane * far_plane) / ((1.0f - depths) * far_plane + depths * near_plane);
}

float2 LinearDepthPair(float2 device_depths, float2 axial)
{
    // Project the same native world distances into the reference depth range
    // before comparing neighbors. A clear texel is sky even with a short lens.
    float2 reference = saturate((2.0f * axial) / (frame_render_distance + axial));
    return float2(device_depths.x >= 1.0f ? 1.0f : reference.x,
                  device_depths.y >= 1.0f ? 1.0f : reference.y);
}

float3 ConstrainHistory(float3 history, float3 lower, float3 upper)
{
    float3 center = 0.5f * (upper + lower);
    float3 offset = history - center;
    float3 normalized = abs(offset) / (0.5f * (upper - lower) + 1e-8f);
    float outside = max(normalized.r, max(normalized.g, normalized.b));
    return center + offset / max(1.0f, outside);
}

int MaterialId(float4 color)
{
    return int(color.a * 255.1f);
}

float4 TemporalPS(TemporalVertex input) : SV_TARGET
{
    int2 pixel = int2(input.position.xy);
    float4 current = temporal_current.Load(int3(pixel, 0));
    int material = MaterialId(current);
    bool bypass = (material >= 100 && material <= 199) || material == 254;
    if (bypass || temporal_state.y <= 0)
        return float4(current.rgb, bypass ? 0.0f : 1.0f);

    uint width, height;
    temporal_current.GetDimensions(width, height);
    int2 size = int2(width, height);
    float2 uv = input.position.xy / float2(size);
    float2 depths = FrameDepths(pixel);
    float2 distances = NativeAxialDistances(depths);
    float2 prior = uv;
    // 0.56 is a device-depth threshold in the reference camera (near 0.05).
    // Compare its physical distance instead of applying it to the native lens.
    const float reference_near = 0.05f;
    float near_cutoff = reference_near * frame_render_distance /
                        (0.44f * frame_render_distance + 0.56f * reference_near);
    if (depths.y >= 1.0f || distances.y > near_cutoff)
    {
        float4 clip = mul(previous_clip_from_current_eye_relative_world, float4(input.eye_ray * distances.y, 1));
        if (clip.w <= 0.0f) return float4(current.rgb, 1);
        prior = float2(0.5f, -0.5f) * clip.xy / clip.w + 0.5f;
    }
    if (any(prior <= 0.0f) || any(prior >= 1.0f))
        return float4(current.rgb, 1);
    float3 previous = FilterHistory(prior, size);
    if (all(previous == 0.0f) || any(isnan(previous)))
        return float4(current.rgb, 1);

    float3 lower = current.rgb;
    float3 upper = current.rgb;
    float2 center_depth = LinearDepthPair(depths, distances);
    float edge = 0;
    // The original neighborhood is visited in bottom-left screen coordinates.
    // Its last depth discontinuity determines the leaf-edge multiplier.
    const int2 offsets[] = {
        int2(1,-1), int2(1,1), int2(-1,-1), int2(-1,1),
        int2(1,0), int2(0,-1), int2(-1,0), int2(0,1)
    };
    int2 minimum = min(size - 1, int2(2,1));
    int2 anchor = clamp(pixel, minimum, max(minimum, size - int2(2,3)));
    [unroll] for (int i = 0; i < 8; ++i)
    {
        int2 tap = clamp(anchor + offsets[i], 0, size - 1);
        float4 neighbor = temporal_current.Load(int3(tap, 0));
        lower = min(lower, neighbor.rgb);
        upper = max(upper, neighbor.rgb);
        float2 neighbor_samples = FrameDepths(tap);
        float2 neighbor_depth = LinearDepthPair(neighbor_samples, NativeAxialDistances(neighbor_samples));
        float2 difference = abs(neighbor_depth - center_depth);
        if (max(difference.x, difference.y) > 0.09f)
        {
            float nearest = min(center_depth.x, neighbor_depth.x) * frame_render_distance;
            edge = nearest < 112.0f && MaterialId(neighbor) == 253 ? 18.0f : 6.0f;
        }
    }
    if (material == 253) edge *= 3.0f;
    float2 motion_pixels = (uv - prior) * float2(size);
    float still = exp(-10.0f * dot(motion_pixels, motion_pixels));
    float weight = max(0.35f, 0.70f + 0.20f * still - min(temporal_state.x, 0.05f) * edge);
    return float4(lerp(current.rgb, ConstrainHistory(previous, lower, upper), weight), 1);
}

float4 TemporalPresentPS(TemporalVertex input) : SV_TARGET
{
    return float4(temporal_history.Load(int3(input.position.xy, 0)).rgb, 1);
}
