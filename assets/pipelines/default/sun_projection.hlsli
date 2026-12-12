#ifndef SYMOCRAFT_SUN_PROJECTION_HLSLI
#define SYMOCRAFT_SUN_PROJECTION_HLSLI

// Shared radius in blocks for cover detection and near-field scattering.
static const float CanopyRange = 24.0f;
Texture2D<float> sun_depth : register(t2);

// The clear-day profile uses a 256-block orthographic half-width. Iris 1.21.1
// supplies the camera-centered light view with these default clip distances.
// Remap its OpenGL clip z to D3D depth after the pack's 0.2 contraction.
static const float ShadowHalfWidth = 256.0f;
static const float ShadowRadialBias = 1.0f - 25.6f / ShadowHalfWidth;
static const float ShadowNear = -100.05f;
static const float ShadowFar = 156.0f;
static const float ShadowDepth = (ShadowFar - ShadowNear) / 0.2f;
static const float ShadowCenterDepth = 0.5f - 0.1f * (ShadowFar + ShadowNear) / (ShadowFar - ShadowNear);

struct SunBasis
{
    float3 toward_sun;
    float3 right;
    float3 up;
};

SunBasis MakeSunBasis()
{
    SunBasis basis;
    float3 direction = celestial_direction_intensity.xyz;
    basis.toward_sun = dot(direction,direction) > 1e-8f ? normalize(direction) : float3(0,1,0);
    float3 reference = abs(basis.toward_sun.y) < 0.99f ? float3(0,1,0) : float3(0,0,1);
    // In the afternoon the first map axis follows the solar orbit toward
    // zenith. The second is perpendicular to the orbit, rotated with the
    // native world's river-facing sun azimuth.
    basis.up = normalize(cross(basis.toward_sun, reference));
    basis.right = cross(basis.up, basis.toward_sun);
    return basis;
}

float2 SunPlane(float3 position, SunBasis basis)
{
    return float2(dot(position, basis.right), dot(position, basis.up));
}

float3 ShadowGridCenter()
{
    // The host snaps the light camera independently along all three world
    // axes with a two-block interval and signed remainder at negative positions.
    return 2.0f * trunc(camera_position_world.xyz * 0.5f) + 1.0f;
}

float2 SunFocus(SunBasis basis)
{
    return SunPlane(ShadowGridCenter(), basis);
}

float2 WarpSunPlane(float2 offset)
{
    return offset / (ShadowHalfWidth * (1.0f - ShadowRadialBias) + ShadowRadialBias * length(offset));
}

float2 UnwarpSunPlane(float2 ndc)
{
    float denominator = max(1.0f - ShadowRadialBias * length(ndc), 1e-6f);
    return ndc * (ShadowHalfWidth * (1.0f - ShadowRadialBias) / denominator);
}

float SunDepth(float3 position, SunBasis basis)
{
    return ShadowCenterDepth - dot(position - ShadowGridCenter(), basis.toward_sun) / ShadowDepth;
}

float SunAxisAtDepth(float depth, SunBasis basis)
{
    return dot(ShadowGridCenter(), basis.toward_sun) + (ShadowCenterDepth - depth) * ShadowDepth;
}

// XY is warped light-space NDC. Z is the depth stored by the caster pass.
float3 SunProjection(float3 position, SunBasis basis)
{
    return float3(WarpSunPlane(SunPlane(position, basis) - SunFocus(basis)), SunDepth(position, basis));
}

float2 SunMapUv(float2 ndc)
{
    return ndc * float2(0.5f,-0.5f) + 0.5f;
}

#endif
