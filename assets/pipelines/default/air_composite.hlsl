#include "camera_jitter.hlsli"
#include "sunlit_air.hlsli"
#include "ambient_occlusion.hlsli"

Texture2D<float> previous_scene_factor : register(t3);
Texture2D<float4> scene_color : register(t6);

struct AirVertex
{
    float4 position : SV_POSITION;
    float3 direction : TEXCOORD0;
};

AirVertex AirVS(uint id : SV_VertexID)
{
    float2 ndc = float2(id == 2 ? 3.0f : -1.0f, id == 1 ? 3.0f : -1.0f);
    AirVertex result;
    result.position = float4(ndc, 0, 1);
    ndc -= CameraJitterNdc();
    result.direction = camera_ray_forward.xyz + ndc.x * camera_ray_right.xyz + ndc.y * camera_ray_up.xyz;
    return result;
}

float EyeDistance(float device_depth, float ray_scale)
{
    // D3D stores perspective z in [0,1]. The frame rays have unit forward
    // component; their length restores radial distance at the image edges.
    float near_plane = camera_ray_right.w;
    float far_plane = camera_ray_up.w;
    return ray_scale * near_plane * far_plane / lerp(far_plane, near_plane, device_depth);
}

float4 AirPS(AirVertex input) : SV_TARGET
{
    int3 texel = int3(input.position.xy, 0);
    float2 layers = FrameDepths(texel.xy);
    float front = layers.x;
    float back = layers.y;
    float ray_scale = length(input.direction);
    float surface_distance = EyeDistance(front, ray_scale);
    float opaque_distance = EyeDistance(back, ray_scale);
    // Resolved depth can select different MSAA samples at silhouettes.
    // The frontmost surface cannot be behind its opaque receiver.
    surface_distance = min(surface_distance, opaque_distance);
    float history = saturate(previous_scene_factor.Load(int3(0, 0, 0)));
    float3 ray = input.direction / ray_scale;
    uint width, height;
    scene_color.GetDimensions(width, height);
    float2 noise_pixel = float2(input.position.x, float(height) - input.position.y);
    float3 shafts = TraceShaftLight(ray, surface_distance, opaque_distance, back >= 1.0f, history,
                                    frame_render_distance, frame_eye_skylight, ShaftDither(noise_pixel, uint(frame_index)));
    float4 scene = scene_color.Load(texel);
    // MSAA resolves alpha as well as RGB. Only an actual leaf sample gets
    // the vegetation code; mixed water/solid samples remain ordinary terrain.
    uint material = uint(scene.a * 255.1f);
    bool leaf = front >= back && material == 253u;
    // Posed characters have no motion vectors. Use the existing TAA bypass
    // code so their animation is not reprojected as stationary terrain.
    bool character = front >= back && material >= 224u && material < 253u;
    float3 surface = scene.rgb;
    if (front < 1.0f)
    {
        if (front >= back)
        {
            // Convert the display-space occlusion factor to linear light.
            float ao = AmbientVisibility(texel.xy, front, noise_pixel);
            surface *= pow(saturate(ao), 2.2f);
        }
        float3 eye = camera_position_world.xyz;
        surface = FogDaySurface(surface, eye, eye + surface_distance * ray);
    }
    return float4(surface + shafts, character ? 254.0f / 255.0f : (leaf ? 253.0f / 255.0f : 1.0f));
}
