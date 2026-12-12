#include "shaft_display.hlsli"

Texture2D<float4> linear_scene : register(t9);
Texture2D<float4> bloom_a : register(t10);
Texture2D<float4> bloom_b : register(t11);

float4 PostVS(uint id : SV_VertexID) : SV_POSITION
{
    return float4(id == 2 ? 3.0f : -1.0f, id == 1 ? 3.0f : -1.0f, 0, 1);
}

// Two reduced surfaces hold all six bloom levels. The top row is LOD 2,
// the lower row holds LODs 3 through 7, left to right. Never read across
// tile boundaries, even for tiny or odd-sized windows.
struct Tile
{
    int2 origin;
    int2 extent;
    int level;
};

Tile BloomTile(int2 base, int level)
{
    Tile tile;
    tile.level = level;
    tile.extent = base >> (level - 2);
    tile.origin = level == 2 ? int2(0, 0) : int2(base.x - (base.x >> (level - 3)), base.y);
    return tile;
}

Tile PixelTile(int2 base, int2 pixel)
{
    int level = 2;
    if (pixel.y >= base.y)
    {
        level = 3;
        [unroll] for (int i = 3; i < 7; ++i)
            if (pixel.x >= base.x - (base.x >> (i - 2))) ++level;
    }
    return BloomTile(base, level);
}

int2 BaseExtent(Texture2D<float4> atlas)
{
    uint width, height;
    atlas.GetDimensions(width, height);
    return int2(width, (height + 1) / 2);
}

// Build two box-filtered source levels. Reading the coarser one for the last
// four levels bounds the remaining reduction to at most 8x8 taps per sample.
float4 ReducePS(float4 position : SV_POSITION) : SV_TARGET
{
    uint width, height;
    linear_scene.GetDimensions(width, height);
    int2 frame = int2(width, height);
    int2 base = (frame + 3) / 4;
    int2 pixel = int2(position.xy);
    Tile tile = PixelTile(base, pixel);
    int2 local = pixel - tile.origin;
    if ((tile.level != 2 && tile.level != 4) || any(local >= tile.extent)) return 0;

    int step_size = int(1) << tile.level;
    int2 begin = local * step_size;
    int2 end = min(begin + step_size, frame);
    float3 sum = 0;
    [loop] for (int y = begin.y; y < end.y; ++y)
        [loop] for (int x = begin.x; x < end.x; ++x)
            sum += linear_scene.Load(int3(x, y, 0)).rgb;
    int2 size = end - begin;
    return float4(sum / float(size.x * size.y), 1);
}

static const float FilterWeights[7] = { 1, 6, 15, 20, 15, 6, 1 };

float4 BlurHorizontalPS(float4 position : SV_POSITION) : SV_TARGET
{
    int2 base = BaseExtent(bloom_a);
    int2 pixel = int2(position.xy);
    Tile target = PixelTile(base, pixel);
    int2 local = pixel - target.origin;
    if (any(local >= target.extent)) return 0;

    Tile source = BloomTile(base, target.level < 4 ? 2 : 4);
    int block = int(1) << (target.level - source.level);
    float3 sum = 0;
    [loop] for (int tap = -3; tap <= 3; ++tap)
    {
        int2 start = source.origin + block * int2(clamp(local.x + tap, 0, target.extent.x - 1), local.y);
        float3 radiance = 0;
        [loop] for (int y = 0; y < block; ++y)
            [loop] for (int x = 0; x < block; ++x)
                radiance += bloom_a.Load(int3(start + int2(x, y), 0)).rgb;
        sum += FilterWeights[tap + 3] * radiance;
    }
    return float4(sum / (64.0f * block * block), 1);
}

float4 BlurVerticalPS(float4 position : SV_POSITION) : SV_TARGET
{
    int2 pixel = int2(position.xy);
    Tile tile = PixelTile(BaseExtent(bloom_b), pixel);
    int2 local = pixel - tile.origin;
    if (any(local >= tile.extent)) return 0;

    float3 sum = 0;
    [unroll] for (int tap = -3; tap <= 3; ++tap)
    {
        int y = tile.origin.y + clamp(local.y + tap, 0, tile.extent.y - 1);
        sum += FilterWeights[tap + 3] * bloom_b.Load(int3(pixel.x, y, 0)).rgb;
    }
    // The reference applies weights before interpolation in fourth-root space.
    float weight = tile.level < 5 ? 1.0f : (tile.level == 7 ? 0.6f : 0.8f);
    return float4(weight * sqrt(sqrt(max(0.0f, sum / (64.0f * 128.0f)))), 1);
}

float3 BloomRadiance(Tile tile, float2 uv)
{
    float2 p = clamp(uv * tile.extent - 0.5f, 0.0f, float2(tile.extent - 1));
    int2 a = tile.origin + int2(p);
    int2 b = min(a + 1, tile.origin + tile.extent - 1);
    float2 blend = frac(p);
    float3 upper = lerp(bloom_a.Load(int3(a, 0)).rgb, bloom_a.Load(int3(b.x, a.y, 0)).rgb, blend.x);
    float3 lower = lerp(bloom_a.Load(int3(a.x, b.y, 0)).rgb, bloom_a.Load(int3(b, 0)).rgb, blend.x);
    float3 value = lerp(upper, lower, blend.y);
    value *= value;
    return 128.0f * value * value;
}

float4 DisplayPS(float4 position : SV_POSITION) : SV_TARGET
{
    uint width, height;
    linear_scene.GetDimensions(width, height);
    float2 uv = position.xy / float2(width, height);
    float4 scene = linear_scene.Load(int3(position.xy, 0));
    int2 base = BaseExtent(bloom_a);
    float3 bloom = 0;
    [unroll] for (int level = 2; level <= 7; ++level)
    {
        Tile tile = BloomTile(base, level);
        if (all(tile.extent > 0))
            bloom += BloomRadiance(tile, uv);
    }
    float3 radiance = lerp(scene.rgb, 0.155f * bloom, 0.12f);
    return float4(SceneDisplay(radiance), scene.a);
}
