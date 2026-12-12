#ifndef SYMOCRAFT_SHAFT_DISPLAY_HLSLI
#define SYMOCRAFT_SHAFT_DISPLAY_HLSLI

float DisplayLuma(float3 rgb)
{
    return dot(rgb, float3(0.299f, 0.587f, 0.114f));
}

float3 DisplaySRGB(float3 linear_rgb)
{
    float3 nonlinear = 1.055f * pow(max(0.0f, linear_rgb), 1.0f / 2.4f) - 0.055f;
    return float3(linear_rgb.r < 0.0031308f ? 12.92f * linear_rgb.r : nonlinear.r,
                  linear_rgb.g < 0.0031308f ? 12.92f * linear_rgb.g : nonlinear.g,
                  linear_rgb.b < 0.0031308f ? 12.92f * linear_rgb.b : nonlinear.b);
}

// Unit exposure, middle gray .25 -> .25 and white 8 -> 1.
static const float DisplayContrast = 1.05f;
static const float DisplayMiddle = pow(0.25f, DisplayContrast);
static const float DisplayWhite = pow(8.0f, DisplayContrast);
static const float DisplayScale = (DisplayWhite - 4.0f * DisplayMiddle) / (DisplayWhite - DisplayMiddle);
static const float DisplayOffset = DisplayMiddle * (4.0f - DisplayScale);

float3 SceneDisplay(float3 radiance)
{
    float3 powered = pow(max(radiance, 0.0f), DisplayContrast);
    float3 display = DisplaySRGB(powered / (DisplayScale * powered + DisplayOffset));
    float luma = DisplayLuma(radiance);
    float dark = 1.0f - smoothstep(0.0f, 0.1f, luma);
    display = lerp(display, pow(max(radiance, 0.0f), 1.0f / 2.2f), 0.75f * dark);
    display = lerp(display, 1.0f, smoothstep(0.0f, 16.0f, luma));
    display = saturate(lerp(display, DisplayLuma(display), 0.25f * dark));
    float mean = dot(display, 1.0f / 3.0f);
    return mean + 1.07f * (display - mean);
}

#endif
