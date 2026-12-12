#include "shaft_noise_data.hlsli"

float ShaftDither(float2 gl_pixel, uint frame)
{
    uint2 cell = uint2(gl_pixel) & 127u;
    uint index = cell.y * 128u + cell.x;
    uint packed = shaft_tile[index >> 2u];
    float spatial = float((packed >> (8u * (index & 3u))) & 255u) / 255.0f;
    return frac(spatial + 1.61803398875f * float(frame % 3600u));
}
