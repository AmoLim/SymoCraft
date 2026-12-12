#ifndef SYMOCRAFT_DAYLIGHT_ATMOSPHERE_HLSLI
#define SYMOCRAFT_DAYLIGHT_ATMOSPHERE_HLSLI

#include "draw_constants.hlsli"

// Sky palette values are display colors. Block albedo, render targets and all
// illumination below are linear; hardware decodes the game's sRGB atlas.
float3 PaletteRadiance(float3 display)
{
    return pow(max(display, 0.0f), 2.2f);
}

float DayNoon(float phase)
{
    return sqrt(saturate(sin(phase * 6.28318530718f)));
}

float3 ClearDaySky(float3 ray)
{
    float dusk = 1.0f - DayNoon(sky_zenith.w);
    float3 upper = lerp(sky_zenith.rgb, sky_zenith.rgb * float3(0.72f, 0.522f, 0.47f), dusk * dusk);
    float3 lower = lerp(sky_horizon.rgb, 0.5f * float3(1.45f, 0.86f, 0.50f) +
                        0.25f * sky_horizon.rgb, dusk * dusk);
    return lerp(PaletteRadiance(lower), PaletteRadiance(upper), sqrt(saturate(ray.y)));
}

float3 DaySurfaceSun()
{
    float noon = DayNoon(sky_zenith.w);
    float3 evening = 5.0f * pow(float3(0.64f, 0.45f, 0.30f), 2.5f - noon);
    float3 illumination = lerp(evening, 2.05f * float3(0.65f, 0.55f, 0.375f), noon);
    return illumination * PaletteRadiance(celestial_color.rgb);
}

float AirAltitude(float y)
{
    // Match the height profile to the native river surface (85) in place of
    // the reference world's sea level (63).
    float remaining = 1.0f - saturate((y - 85.1f) / 60.0f);
    return remaining * remaining;
}

// Scale atmospheric extinction and open-air in-scattering together. Local
// shafts through foliage and fog hiding the draw boundary stay independent.
float OpenAirDensity()
{
    return max(0.0f, sky_horizon.w);
}

float3 FogDaySurface(float3 radiance, float3 start, float3 end)
{
    float3 path = end - start;
    float distance = length(path);
    if (distance < 1e-4f || frame_render_distance <= 0.0f)
        return radiance;
    float3 direction = path / distance;
    float altitude = 0.1f + 0.9f * AirAltitude(end.y);
    float eye_altitude = AirAltitude(start.y + 15.0f);
    altitude = lerp(altitude, 1.0f, 0.8f * eye_altitude) * (1.0f - 0.5f * eye_altitude);
    float range_scale = min(1.0f, 192.0f / frame_render_distance);
    float optical_depth = OpenAirDensity() * 1e-6f * distance * distance * distance * range_scale;
    float skylight = 1.0f - saturate(frame_eye_skylight);
    float visibility = 1.0f - skylight * skylight * skylight * skylight;
    float haze = (1.0f - exp(-optical_depth)) * (0.70f * altitude) * (0.2f + 0.8f * visibility);
    float3 horizon = ClearDaySky(float3(1, 0, 0)) * (0.9f + 0.3f * DayNoon(sky_zenith.w));
    radiance = lerp(radiance, horizon, haze);

    // The pack's non-LOD border fog uses cylindrical distance to the eye,
    // with a sixteenth-power roll-off into the same sky seen behind the bank.
    float boundary = max(length(path.xz), abs(path.y)) / frame_render_distance;
    float border = 1.0f - exp(-3.0f * pow(min(boundary, 2.0f), 16.0f));
    return lerp(radiance, ClearDaySky(direction), border);
}

#endif
