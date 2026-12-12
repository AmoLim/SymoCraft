#include "camera_jitter.hlsli"
#include "daylight_atmosphere.hlsli"

struct SkyVertex
{
    float4 position : SV_POSITION;
    float3 direction : TEXCOORD0;
};

SkyVertex SkyVS(uint vertex : SV_VertexID)
{
    float2 ndc = float2(vertex == 2 ? 3.0f : -1.0f, vertex == 1 ? 3.0f : -1.0f);
    SkyVertex output;
    output.position = float4(ndc, 0, 1);
    ndc -= CameraJitterNdc();
    output.direction = camera_ray_forward.xyz + ndc.x * camera_ray_right.xyz + ndc.y * camera_ray_up.xyz;
    return output;
}

SkyVertex MirroredSkyVS(uint vertex : SV_VertexID)
{
    SkyVertex output = SkyVS(vertex);
    output.direction.y = -output.direction.y;
    return output;
}

float Lattice(int2 cell)
{
    uint hash = uint(cell.x) * 1597334677u + uint(cell.y) * 3812015801u;
    hash = (hash ^ (hash >> 16)) * 0x7feb352du;
    hash = (hash ^ (hash >> 15)) * 0x846ca68bu;
    return float((hash ^ (hash >> 16)) >> 8) / 16777216.0f;
}

float CloudNoise(float2 p)
{
    int2 cell = int2(floor(p));
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(Lattice(cell), Lattice(cell + int2(1,0)), f.x),
                lerp(Lattice(cell + int2(0,1)), Lattice(cell + int2(1,1)), f.x), f.y);
}

// One column is either entirely clear or filled across the thickness of the
// deck. Sampling the broad cloud shapes only at cell centres gives them
// contiguous masses and a stepped silhouette.
bool CloudColumn(int2 cell)
{
    float2 center = float2(cell) + 0.5f;
    float bank = CloudNoise(center * float2(0.20f, 0.26f));
    float detail = CloudNoise(center * float2(0.44f, 0.49f) + float2(7, 4));
    return 0.74f * bank + 0.26f * detail > 0.60f;
}

float3 BlockClouds(float3 sky, float3 ray, float3 sun)
{
    if (ray.y <= 0.045f)
        return sky;

    // Trace the short segment between cloud base and top in cloud-cell units.
    // Testing the first occupied column gives an actual bottom or vertical
    // face, including at a stepped edge viewed obliquely.
    // Translate the whole deck continuously in cell space, preserving the
    // shape of each cloud. Both views sample the same game-time phase.
    float2 drift = frame_time_seconds * float2(0.16f, 0.045f);
    float2 entry = ray.xz * (12.0f / ray.y) + float2(-68.7f, 37.2f) + drift;
    int2 cell = int2(floor(entry));
    int2 step = int2(ray.x >= 0 ? 1 : -1, ray.z >= 0 ? 1 : -1);
    float2 stride = rcp(max(abs(ray.xz), 1e-7f));
    float2 local = frac(entry);
    float2 crossing = float2(step.x > 0 ? 1.0f-local.x : local.x,
                             step.y > 0 ? 1.0f-local.y : local.y) * stride;
    float exit_distance = 0.38f / ray.y;
    float3 normal = float3(0, -1, 0);
    [loop] for (int i = 0; i < 14; ++i) {
        if (CloudColumn(cell)) {
            // Cloud bases receive blue skylight. The vertical walls receive
            // more diffuse light, with the sun-facing walls the brightest.
            float side = 1.0f + normal.y;
            float diffuse = saturate(dot(normal, sun));
            float3 reflected_sky = lerp(PaletteRadiance(sky_horizon.rgb), PaletteRadiance(sky_zenith.rgb), 0.30f);
            float3 cloud = lerp(reflected_sky, PaletteRadiance(cloud_color.rgb), 0.49f + 0.38f*side + 0.13f*diffuse);
            cloud += PaletteRadiance(cloud_color.rgb) * DaySurfaceSun() * (0.30f * diffuse * celestial_direction_intensity.w);
            float visibility = smoothstep(0.045f, 0.18f, ray.y);
            return lerp(sky, cloud, visibility);
        }
        if (min(crossing.x, crossing.y) >= exit_distance)
            break;
        if (crossing.x < crossing.y) {
            cell.x += step.x;
            crossing.x += stride.x;
            normal = float3(-step.x, 0, 0);
        } else {
            cell.y += step.y;
            crossing.y += stride.y;
            normal = float3(0, 0, -step.y);
        }
    }
    return sky;
}

float4 SkyPS(SkyVertex input) : SV_TARGET
{
    float3 ray = normalize(input.direction);
    float3 sky = ClearDaySky(ray);
    float3 sun = celestial_direction_intensity.xyz;
    // Chord distance retains a circular silhouette for every view orientation.
    float radius = length(ray - sun);
    float edge = max(0.0004f, fwidth(radius));
    float disc = 1.0f - smoothstep(0.018f - edge, 0.018f + edge, radius);
    float halo = 0.33f * exp2(-17.0f * radius) + 0.27f * exp2(-65.0f * radius);
    float3 light = PaletteRadiance(celestial_color.rgb) * celestial_direction_intensity.w;
    sky += light * halo;
    sky = lerp(sky, light * (4.5f * (1.0f + 0.5f * DayNoon(sky_zenith.w))), disc);

    sky = BlockClouds(sky, ray, sun);
    return float4(sky, 1);
}
