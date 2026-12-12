#ifndef SYMOCRAFT_FRAME_DEPTH_HLSLI
#define SYMOCRAFT_FRAME_DEPTH_HLSLI

#ifdef SYMOCRAFT_MS_DEPTH
Texture2DMS<float> surface_depth : register(t4);
Texture2DMS<float> opaque_depth : register(t5);
#else
Texture2D<float> surface_depth : register(t4);
Texture2D<float> opaque_depth : register(t5);
#endif

void FrameDepthSize(out uint width, out uint height)
{
#ifdef SYMOCRAFT_MS_DEPTH
    uint samples;
    surface_depth.GetDimensions(width, height, samples);
#else
    surface_depth.GetDimensions(width, height);
#endif
}

float2 FrameDepths(int2 pixel)
{
#ifdef SYMOCRAFT_MS_DEPTH
    uint width, height, samples;
    surface_depth.GetDimensions(width, height, samples);
    float2 nearest = 1.0f;
    [loop] for (uint i = 0; i < samples; ++i)
        nearest = min(nearest, float2(surface_depth.Load(pixel,i), opaque_depth.Load(pixel,i)));
    return nearest;
#else
    return float2(surface_depth.Load(int3(pixel,0)), opaque_depth.Load(int3(pixel,0)));
#endif
}

#endif
