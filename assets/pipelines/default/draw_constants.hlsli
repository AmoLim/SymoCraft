#ifndef SYMOCRAFT_DRAW_CONSTANTS_HLSLI
#define SYMOCRAFT_DRAW_CONSTANTS_HLSLI

cbuffer DrawConstants : register(b0)
{
    column_major float4x4 model_view_projection : packoffset(c0);
    float4 camera_position_world : packoffset(c4);
    float frame_time_seconds : packoffset(c5);
    float frame_render_distance : packoffset(c5.y);
    float frame_eye_skylight : packoffset(c5.z);
    float frame_index : packoffset(c5.w);
#ifdef SYMOCRAFT_WORLD_CHARACTER
    // The two world character passes reuse the ray slots for the posed part.
    row_major float3x4 object_to_world : packoffset(c6);
#else
    float4 camera_ray_right : packoffset(c6);
    float4 camera_ray_up : packoffset(c7);
    float4 camera_ray_forward : packoffset(c8);
#endif
    float4 celestial_direction_intensity : packoffset(c9);
    float4 sky_zenith : packoffset(c10);
    float4 sky_horizon : packoffset(c11); // RGB horizon color, W open-air haze density.
    float4 cloud_color : packoffset(c12);
    float4 celestial_color : packoffset(c13);
    // Ambient/direct irradiance, sky tint weight, lower hemisphere intensity.
    float4 surface_light : packoffset(c14);
    float2 camera_inverse_extent : packoffset(c15);
};

#endif
