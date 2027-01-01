#define SYMOCRAFT_WORLD_CHARACTER
#include "camera_jitter.hlsli"
#include "surface_lighting.hlsli"

struct VertexInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float3 color : COLOR0;
};

struct ShadowVertex
{
    float4 position : SV_POSITION;
    float3 world_position : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

ShadowVertex ShadowVS(VertexInput input)
{
    ShadowVertex output;
    output.world_position = mul(object_to_world, float4(input.position, 1));
    float3 projected = SunProjection(output.world_position, MakeSunBasis());
    output.ndc = projected.xy;
    output.position = float4(projected, 1);
    return output;
}

ShadowSample ShadowPS(ShadowVertex input)
{
    return SurfaceShadow(input.world_position, input.ndc);
}

struct VertexOutput
{
    float4 position : SV_POSITION;
    float3 world_position : TEXCOORD0;
    float3 normal : NORMAL;
    float3 color : COLOR0;
};

VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    float4 local = float4(input.position, 1);
    output.position = JitterCameraClip(mul(model_view_projection, local));
    output.world_position = mul(object_to_world, local);
    // Cofactors preserve hard normals on parts with nonuniform bind scales.
    float3 x = object_to_world[0].xyz;
    float3 y = object_to_world[1].xyz;
    float3 z = object_to_world[2].xyz;
    float3x3 cofactor = float3x3(cross(y, z), cross(z, x), cross(x, y));
    output.normal = mul(cofactor, input.normal);
    output.color = input.color;
    return output;
}

float4 PSMain(VertexOutput input) : SV_TARGET
{
    float3 normal = input.normal * rsqrt(max(dot(input.normal, input.normal), 1e-16f));
    // Reserve space below the leaf code for MSAA blends at moving silhouettes.
    return float4(ShadeSurface(input.color, input.world_position, normal), 224.0f / 255.0f);
}
