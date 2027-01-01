#ifndef SYMOCRAFT_SURFACE_LIGHTING_HLSLI
#define SYMOCRAFT_SURFACE_LIGHTING_HLSLI

#include "sun_projection.hlsli"
#include "daylight_atmosphere.hlsli"

struct ShadowSample
{
    float stored : SV_TARGET;
    float depth : SV_DEPTH;
};

ShadowSample SurfaceShadow(float3 position, float2 ndc)
{
    SunBasis basis = MakeSunBasis();
    // Warped triangle vertices interpolate linearly on the GPU. Intersect the
    // texel's actual sun ray with the caster plane; this also works for large quads.
    float3 normal = cross(ddx(position), ddy(position));
    float facing = dot(normal, basis.toward_sun);
    float depth = SunDepth(position, basis);
    if (abs(facing) > 1e-5f * length(normal))
    {
        float2 offset = UnwarpSunPlane(ndc) -
                        (SunPlane(position, basis) - SunFocus(basis));
        depth += dot(offset, SunPlane(normal, basis)) / (facing * ShadowDepth);
    }
    ShadowSample output;
    output.stored = output.depth = saturate(depth);
    return output;
}

float SunVisibility(float3 world_position, float3 normal, SunBasis basis, float incidence)
{
    float2 plane = SunPlane(world_position, basis) - SunFocus(basis);
    float2 ndc = WarpSunPlane(plane);
    float depth = SunDepth(world_position, basis);
    if (dot(ndc, ndc) >= 1.0f || depth < 0 || depth > 1) return 1;
    float2 uv = SunMapUv(ndc);

    uint width, height;
    sun_depth.GetDimensions(width, height);
    float2 size = float2(width, height);
    float2 pixel = uv * size - 0.5f;
    int2 first = int2(floor(pixel));
    float2 fraction = frac(pixel);
    float2 depth_slope = SunPlane(normal, basis) / (ShadowDepth * max(incidence, 1e-5f));
    float visible = 0;
    [unroll] for (int y = 0; y < 2; ++y)
    {
        [unroll] for (int x = 0; x < 2; ++x)
        {
            int2 tap = clamp(first + int2(x,y), 0, int2(width,height) - 1);
            float2 tap_ndc = ((float2(tap) + 0.5f) / size - 0.5f) * float2(2,-2);
            float2 offset = UnwarpSunPlane(tap_ndc) - plane;
            // The plane correction accounts for the actual nonuniform texel
            // distances. Only a small world-space rounding tolerance remains.
            float receiver = depth + dot(offset, depth_slope) - 0.002f / ShadowDepth;
            float weight = (x == 0 ? 1 - fraction.x : fraction.x) *
                           (y == 0 ? 1 - fraction.y : fraction.y);
            visible += weight * (receiver <= sun_depth.Load(int3(tap,0)) ? 1.0f : 0.0f);
        }
    }
    return visible;
}

float3 ShadeSurface(float3 albedo, float3 position, float3 normal)
{
    SunBasis basis = MakeSunBasis();
    float incidence = saturate(dot(normal, basis.toward_sun));
    // An up-facing surface sees the upper hemisphere. A downward face receives
    // weaker ground bounce. Sky chromaticity and incident energy are independent.
    float3 sky = lerp(sky_horizon.rgb, sky_zenith.rgb, 0.5f);
    float3 sky_energy = PaletteRadiance(sky);
    float sky_luminance = dot(sky_energy, float3(0.2126f, 0.7152f, 0.0722f));
    float3 sky_tint = lerp(1.0f, sky_energy / max(sky_luminance, 0.0001f), surface_light.z);
    float sky_fraction = saturate(0.5f + 0.5f * normal.y);
    float3 irradiance = surface_light.x * lerp(surface_light.www, sky_tint, sky_fraction);
    if (incidence > 0 && surface_light.y * celestial_direction_intensity.w > 0)
    {
        float visible = SunVisibility(position, normal, basis, incidence);
        float3 sun_energy = DaySurfaceSun();
        irradiance += surface_light.y * celestial_direction_intensity.w * incidence * visible * sun_energy;
    }

    return albedo * max(irradiance, 0.0f);
}

#endif
