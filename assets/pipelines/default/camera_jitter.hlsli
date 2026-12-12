#ifndef SYMOCRAFT_CAMERA_JITTER_HLSLI
#define SYMOCRAFT_CAMERA_JITTER_HLSLI

#include "draw_constants.hlsli"

float2 CameraJitterNdc()
{
    static const int2 phases[8] = {
        int2(1,-3), int2(-1,3), int2(5,1), int2(3,-5),
        int2(-5,5), int2(-7,-1), int2(3,-7), int2(7,7)
    };
    return float2(phases[uint(frame_index) & 7u]) * (camera_inverse_extent / 64.0f);
}

float4 JitterCameraClip(float4 clip)
{
    clip.xy += CameraJitterNdc() * clip.w;
    return clip;
}

#endif
