#include "camera_jitter.hlsli"
#include "sun_projection.hlsli"
#include "daylight_atmosphere.hlsli"

// The default finite world fills water up to Y=85. Its shipped water_still
// atlas material uses layer 10 on horizontal faces and layer 11 on the sides.
static const int RiverSurfaceY = 85;
static const float WaterHorizontalLayer = 10.0f;
static const float WaterSideLayer = 11.0f;

struct VertexInput
{
    int3 position : POSITION;
    float3 texture_coordinate : TEXCOORD0;
    float direction : DIRECTION;
};

struct VertexOutput
{
    float4 position : SV_POSITION;
    float3 texture_coordinate : TEXCOORD0;
    nointerpolation uint river_surface : TEXCOORD1;
    float3 to_eye : TEXCOORD2;
    float submerged_depth : TEXCOORD3;
};

VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    output.position = JitterCameraClip(mul(model_view_projection, float4(input.position, 1.0f)));
    output.texture_coordinate = input.texture_coordinate;
    output.river_surface = input.position.y == RiverSurfaceY &&
                           input.texture_coordinate.z == WaterHorizontalLayer;
    output.to_eye = camera_position_world.xyz - float3(input.position);
    // The scene adapter marks solid faces touching actual water, including edited riverbeds.
    output.submerged_depth = input.direction < 0.0f ? max(0, RiverSurfaceY - input.position.y) : 0;
    return output;
}

struct ReflectedVertex
{
    float4 position : SV_POSITION;
    float3 texture_coordinate : TEXCOORD0;
    float3 source_position : TEXCOORD1;
    float above_water : SV_ClipDistance0;
};

ReflectedVertex ReflectedVS(VertexInput input)
{
    float3 mirrored = float3(input.position);
    mirrored.y = 2.0f * RiverSurfaceY - mirrored.y;
    ReflectedVertex output;
    output.position = JitterCameraClip(mul(model_view_projection, float4(mirrored, 1.0f)));
    output.texture_coordinate = input.texture_coordinate;
    output.source_position = float3(input.position);
    bool water = input.texture_coordinate.z == WaterHorizontalLayer || input.texture_coordinate.z == WaterSideLayer;
    output.above_water = water ? -1.0f : float(input.position.y - RiverSurfaceY);
    return output;
}

Texture2DArray<float4> texture_array : register(t0);
Texture2D<float4> reflected_scene : register(t1);
SamplerState point_wrap_sampler : register(s0);

float4 SampleBlock(float3 texture_coordinate)
{
    float4 color = texture_array.Sample(point_wrap_sampler, texture_coordinate);
    if (color.a < 0.01f)
        discard;
    return color;
}

struct ShadowVertex
{
    float4 position : SV_POSITION;
    float3 texture_coordinate : TEXCOORD0;
    float3 world_position : TEXCOORD1;
    float2 ndc : TEXCOORD2;
    float caster : SV_ClipDistance0;
};

ShadowVertex ShadowVS(VertexInput input)
{
    SunBasis basis = MakeSunBasis();
    ShadowVertex output;
    output.world_position = float3(input.position);
    float3 projected = SunProjection(output.world_position, basis);
    output.ndc = projected.xy;
    output.position = float4(projected, 1);
    output.texture_coordinate = input.texture_coordinate;
    bool water = input.texture_coordinate.z == WaterHorizontalLayer || input.texture_coordinate.z == WaterSideLayer;
    output.caster = water ? -1.0f : 1.0f;
    return output;
}

struct ShadowSample
{
    float stored : SV_TARGET;
    float depth : SV_DEPTH;
};

ShadowSample ShadowPS(ShadowVertex input)
{
    SampleBlock(input.texture_coordinate);
    SunBasis basis = MakeSunBasis();
    // Warped triangle vertices interpolate linearly on the GPU. Intersect the
    // texel's actual sun ray with the caster plane; this also works for large quads.
    float3 normal = cross(ddx(input.world_position), ddy(input.world_position));
    float facing = dot(normal, basis.toward_sun);
    float depth = SunDepth(input.world_position, basis);
    if (abs(facing) > 1e-5f * length(normal))
    {
        float2 offset = UnwarpSunPlane(input.ndc) -
                        (SunPlane(input.world_position, basis) - SunFocus(basis));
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

float3 ShadeBlock(float3 albedo, float3 position, bool mirrored)
{
    float3 normal = cross(ddy(position), ddx(position));
    // The reflected view reverses the winding of the original world coordinates.
    normal *= (mirrored ? -1.0f : 1.0f) * rsqrt(max(dot(normal, normal), 1e-16f));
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

float4 PSMain(ReflectedVertex input) : SV_TARGET
{
    float4 block = SampleBlock(input.texture_coordinate);
    block.rgb = ShadeBlock(block.rgb, input.source_position, true);
    float3 virtual_eye = camera_position_world.xyz;
    virtual_eye.y = 2.0f * RiverSurfaceY - virtual_eye.y;
    float3 path = input.source_position - virtual_eye;
    // The main view will fog the eye-to-water segment. Only the segment
    // between the reflecting water and the bank belongs to this image.
    float crossing = path.y > 0.0001f ? saturate((RiverSurfaceY - virtual_eye.y) / path.y) : 0.0f;
    block.rgb = FogDaySurface(block.rgb, virtual_eye + crossing * path, input.source_position);
    return block;
}

float4 TerrainPS(VertexOutput input) : SV_TARGET
{
    if (input.river_surface != 0) discard;
    float4 block = SampleBlock(input.texture_coordinate);
    // The default atlas declares layer 28 as oak leaves on all faces.
    block.a = input.texture_coordinate.z == 28.0f ? 253.0f / 255.0f : 1.0f;
    block.rgb = ShadeBlock(block.rgb, camera_position_world.xyz - input.to_eye, false);
    float distance = length(input.to_eye);
    if (input.submerged_depth <= 0.0f)
        return block;

    float vertical_fraction = input.to_eye.y / max(distance, 0.0001f);
    float water_distance = min(distance, input.submerged_depth / max(vertical_fraction, 0.0001f));
    // Red attenuates fastest. The actual bed color progressively gives way to the water color.
    float3 transmission = exp(-float3(0.31f, 0.22f, 0.16f) * water_distance);
    float3 bed = lerp(PaletteRadiance(float3(0.055f, 0.25f, 0.31f)), block.rgb, transmission);
    return float4(bed, block.a);
}

// World-space angular wave numbers (radians per block), amplitudes in blocks.
static const float2 WaveA = float2(0.67f, 0.40f);
static const float2 WaveB = float2(-0.46f, 0.97f);
static const float2 WaveAmplitude = float2(0.044f, 0.018f);

struct WaterVertex
{
    float4 position : SV_POSITION;
    float3 texture_coordinate : TEXCOORD0;
    float3 to_eye : TEXCOORD1;
    float3 flat_clip_xyw : TEXCOORD2;
    float2 phase : TEXCOORD3;
    nointerpolation float2 camera_right_xz : TEXCOORD4;
    float visible : SV_ClipDistance0;
};

WaterVertex WaterVS(VertexInput input)
{
    WaterVertex output;
    float3 flat = float3(input.position);
    output.phase = float2(dot(flat.xz, WaveA) - 1.65f * frame_time_seconds,
                          dot(flat.xz, WaveB) + 1.19f * frame_time_seconds + 0.70f);
    // The crest reaches the original waterline and the trough stays inside the water voxel.
    // Adjacent draws evaluate the same height at their shared world-space vertices.
    float3 surface = flat;
    surface.y += dot(WaveAmplitude, sin(output.phase) - 1.0f);
    output.position = JitterCameraClip(mul(model_view_projection, float4(surface, 1)));
    output.flat_clip_xyw = JitterCameraClip(mul(model_view_projection, float4(flat, 1))).xyw;
    output.texture_coordinate = input.texture_coordinate;
    output.to_eye = camera_position_world.xyz - surface;
    float2 right = model_view_projection[0].xz;
    output.camera_right_xz = right / max(length(right), 0.0001f);
    output.visible = input.position.y == RiverSurfaceY &&
                     input.texture_coordinate.z == WaterHorizontalLayer ? 1.0f : -1.0f;
    return output;
}

float3 SampleMovingReflection(float2 uv)
{
    // The atlas sampler wraps and samples pointwise. Here the moving mirror needs a
    // continuous sample and must stay on its own image even at the viewport boundary.
    uint width, height;
    reflected_scene.GetDimensions(width, height);
    int2 last = int2(width, height) - 1;
    float2 pixel = clamp(uv * float2(width,height) - 0.5f, 0.0f, float2(last));
    int2 lo = int2(pixel);
    int2 hi = min(lo + 1, last);
    float2 weight = frac(pixel);
    float3 a = lerp(reflected_scene.Load(int3(lo,0)).rgb,
                    reflected_scene.Load(int3(hi.x,lo.y,0)).rgb, weight.x);
    float3 b = lerp(reflected_scene.Load(int3(lo.x,hi.y,0)).rgb,
                    reflected_scene.Load(int3(hi,0)).rgb, weight.x);
    return lerp(a, b, weight.y);
}

float4 WaterPS(WaterVertex input) : SV_TARGET
{
    // Attenuate individual waves when their crests become smaller than a pixel in the distance.
    float2 resolved = 1.0f - smoothstep(0.7f, 2.5f, fwidth(input.phase));
    float2 derivatives = WaveAmplitude * cos(input.phase) * resolved;
    float2 slope = derivatives.x * WaveA + derivatives.y * WaveB;
    float3 normal = normalize(float3(-slope.x, 1, -slope.y));
    float3 view = input.to_eye / max(length(input.to_eye), 0.0001f);
    float3 direction_change = reflect(-view, normal) - reflect(-view, float3(0,1,0));

    float2 mirror_uv = input.flat_clip_xyw.xy / input.flat_clip_xyw.z * float2(0.5f,-0.5f) + 0.5f;
    // The auxiliary camera mirrors Y. A ray tilted upwards therefore looks further down this image.
    mirror_uv += float2(0.095f * dot(direction_change.xz, input.camera_right_xz),
                        0.105f * direction_change.y);
    float3 reflected = SampleMovingReflection(mirror_uv);
    float3 water_tint = lerp(SampleBlock(input.texture_coordinate).rgb, PaletteRadiance(float3(0.18f, 0.43f, 0.55f)), 0.5f);
    float facing = saturate(abs(dot(normal, view)));
    float reflectance = 0.045f + 0.94f * pow(1.0f - facing, 1.2f);
    return float4(lerp(water_tint, reflected, 0.94f), reflectance);
}
