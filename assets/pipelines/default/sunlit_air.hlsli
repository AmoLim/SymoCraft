#ifndef SYMOCRAFT_SUNLIT_AIR_HLSLI
#define SYMOCRAFT_SUNLIT_AIR_HLSLI

#include "sun_projection.hlsli"
#include "daylight_atmosphere.hlsli"

struct ShaftSampling
{
    int near_count;
    float near_limit;
    float trace_limit;
    float distribution;
    float distance_exponent;
};

ShaftSampling MakeShaftSampling(float render_distance, float scene_factor)
{
    ShaftSampling plan;
    plan.trace_limit = max(128.0f, 0.98f * render_distance);
    plan.near_limit = lerp(0.98f * min(render_distance, 256.0f), 100.0f, scene_factor);
    plan.near_count = int(15.0f + 7.5f * scene_factor);
    plan.distribution = 2.0f - 0.5f * scene_factor;
    plan.distance_exponent = 0.9f - 0.4f * scene_factor;
    return plan;
}

float3 DayShaftColor(float time_phase)
{
    float noon = DayNoon(time_phase);
    float dusk = 1.0f - noon;
    float3 evening = 6.8f * pow(float3(0.62f, 0.39f, 0.24f), 1.5f + dusk);
    float3 light = lerp(evening, float3(0.4f, 0.75f, 1.3f), noon * noon);
    return (1.0f + dusk * dusk) * pow(light, 0.5f + 0.75f * dusk);
}

// The fixed clear-day view and distance terms apply once for the whole ray.
float ShaftViewWeight(float3 ray, float depth, float far_distance, float3 sun, float scene, float time_phase)
{
    float sky = 1.0f - saturate(ray.y);
    float sky_weight = smoothstep(0.0f, 1.0f, lerp(sky * sky, 1.0f, 0.5f * scene));
    float exponent = min(depth / far_distance, 1.0f) * (3.0f - 2.0f * scene);
    float angular = 0.5f * (1.0f + clamp(dot(ray, sun), -1.0f, 1.0f));
    float dusk = 1.0f - DayNoon(time_phase);
    float daytime = lerp(0.125f + 0.875f * dusk * dusk, 1.0f, scene);
    float above_horizon = saturate((abs(sun.y) - 0.05f) / 0.15f);
    return 1.4f * daytime * angular * pow(sky_weight, exponent) * above_horizon;
}

float ShaftVisibility(float3 position, SunBasis sun, float2 focus, int2 dimensions)
{
    float2 ndc = WarpSunPlane(SunPlane(position, sun) - focus);
    if (dot(ndc, ndc) >= 1.0f)
        return 1.0f;
    float2 uv = SunMapUv(ndc);
    int2 texel = min(int2(uv * dimensions), dimensions - 1);
    return saturate((sun_depth.Load(int3(texel, 0)) - SunDepth(position, sun)) * 65536.0f);
}

float ShaftCumulativeWeight(float distance, ShaftSampling plan)
{
    float fraction = pow(saturate(distance / plan.trace_limit), plan.distance_exponent);
    return smoothstep(0.0f, 1.0f, fraction);
}

// The river is the native world's only translucent surface. Its asset tint
// stands in for the biome vertex color normally carried by a water G-buffer.
float3 RiverTransmission(float surface_distance, float render_distance)
{
    const float3 tint = float3(0.18f, 0.43f, 0.55f);
    float3 inverse = 1.0f - tint;
    float3 transfer = normalize(1.0f - inverse * inverse * inverse * inverse);
    transfer.g *= 0.88f;
    float ratio = saturate(surface_distance / render_distance);
    return lerp(transfer, 1.0f, ratio * ratio * ratio * ratio);
}

float3 SliceEnergy(float start, float end, float front, float3 transmission, ShaftSampling plan)
{
    float wa = ShaftCumulativeWeight(start, plan);
    float wb = ShaftCumulativeWeight(end, plan);
    float split = ShaftCumulativeWeight(clamp(front, start, end), plan);
    return (split - wa) + transmission * (wb - split);
}

// Localize the forest contribution to paths that actually cross gaps in
// nearby cover. Test the sun-facing footprint of one voxel around the ray.
// The center tap still gates every contribution, including at silhouettes.
float GapCoverage(float3 p, SunBasis sun, float2 focus, int2 extent)
{
    float3 u = 0.5f * sun.right;
    float3 v = 0.5f * sun.up;
    float a = (1.0f - ShaftVisibility(p + u, sun, focus, extent))
            * (1.0f - ShaftVisibility(p - u, sun, focus, extent));
    float b = (1.0f - ShaftVisibility(p + v, sun, focus, extent))
            * (1.0f - ShaftVisibility(p - v, sun, focus, extent));
    return max(a, b);
}

float3 TraceShaftLight(float3 ray, float front_distance, float opaque_distance, bool sky,
                       float scene_factor, float render_distance, float eye_skylight, float dither)
{
    ShaftSampling plan = MakeShaftSampling(render_distance, scene_factor);
    ShaftSampling open_air = MakeShaftSampling(render_distance, 0.0f);
    float endpoint = sky ? plan.trace_limit : min(plan.trace_limit, opaque_distance);
    SunBasis sun = MakeSunBasis();
    float phase = sky_zenith.w;
    float forest_gain = ShaftViewWeight(ray, opaque_distance, render_distance, sun.toward_sun, scene_factor, phase);
    float open_gain = OpenAirDensity() *
                      ShaftViewWeight(ray, opaque_distance, render_distance, sun.toward_sun, 0.0f, phase);
    if (forest_gain < 0.0001f || endpoint <= 0.0f)
        return 0;

    // The history represents nearby cover. Localize only the paths through
    // real canopy gaps to that range. Unobstructed air keeps the open-sky
    // response even while a previous canopy is fading from the history.
    ShaftSampling local = plan;
    local.trace_limit = min(local.trace_limit, CanopyRange);
    float2 focus = SunFocus(sun);
    uint width, height;
    sun_depth.GetDimensions(width, height);
    int2 extent = int2(width, height);
    float3 transmission = RiverTransmission(front_distance, render_distance);
    float3 integral = 0;
    float previous = 0;
    float limit = min(plan.trace_limit, plan.near_limit);
    float end_of_samples = min(endpoint, limit);
    [loop] for (int i = 0; i <= plan.near_count; ++i)
    {
        float t = (i + dither) / plan.near_count;
        float distance = end_of_samples * pow(saturate(t), plan.distribution);
        float sample_distance = distance == endpoint ? 0.5f * (distance + previous) : distance;
        float3 p = camera_position_world.xyz + sample_distance * ray;
        float visibility = ShaftVisibility(p, sun, focus, extent);
        if (visibility > 0)
        {
            float3 base = open_gain * SliceEnergy(previous, distance, front_distance, transmission, open_air);
            float3 covered = forest_gain * SliceEnergy(previous, distance, front_distance, transmission, local);
            float gap = 0;
            if (scene_factor > 0.0f && previous < local.trace_limit)
                gap = scene_factor * GapCoverage(p, sun, focus, extent);
            integral += visibility * lerp(base, max(covered, base), gap);
        }
        previous = distance;
        if (distance >= endpoint) break;
    }
    if (previous < endpoint)
        integral += SliceEnergy(previous, endpoint, front_distance, transmission, open_air) * open_gain * eye_skylight;
    return integral * DayShaftColor(phase) * celestial_direction_intensity.w;
}

#endif
