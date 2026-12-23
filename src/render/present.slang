// Puts the picture for the screen together: the scene is sharpened and fitted to the screen's
// brightness, the interface goes over it, and the result is encoded. See "Colours and HDR" in
// docs/render.md.

struct Output
{
    // 0 for sRGB, 1 for HDR10.
    uint mode;
    // The brightness of white, as a share of 10000 nits.
    float white;
    // The brightest light the screen can show, where white is 1.
    float headroom;
    // For RCAS: 0 for none, up to 1.
    float sharpness;
    // The top left of the pane, in the picture's pixels.
    int2 corner;
};

// The scene is the size of the pane. The interface is the size of the picture, with its colours
// multiplied by alpha.
[[vk::binding(0, 0)]] Texture2D<float4> world;
[[vk::binding(1, 0)]] Texture2D<float4> interface;
[[vk::push_constant]] ConstantBuffer<Output> output;

// RCAS, the sharpening pass of AMD's FSR 1. It expects light from 0 to 1, so light is
// compressed before it and expanded after.
#define FFX_GPU 1
#define FFX_HLSL 1
#define FFX_HLSL_SM 60
#define FFX_HALF 0
#define FFX_IMPLICIT_SHADER_REGISTER_BINDING_HLSL 0
#include "ffx_core.h"

float3 compress_light(float3 light)
{
    return light / (1.0 + max(max(light.r, light.g), light.b));
}

float3 expand_light(float3 value)
{
    return value / max(1.0 - max(max(value.r, value.g), value.b), 1.0e-5);
}

FfxFloat32x4 FsrRcasLoadF(FfxInt32x2 at)
{
    uint width, height;
    world.GetDimensions(width, height);
    const int2 inside = clamp(at, int2(0, 0), int2(int(width), int(height)) - 1);
    return float4(compress_light(max(world.Load(int3(inside, 0)).rgb, 0.0)), 1.0);
}

void FsrRcasInputF(inout FfxFloat32 r, inout FfxFloat32 g, inout FfxFloat32 b) {}

#define FSR_RCAS_F 1
#include "fsr1/ffx_fsr1.h"

[[shader("vertex")]]
float4 vertex_present(uint corner : SV_VertexID) : SV_Position
{
    const float2 at = float2(float((corner << 1) & 2), float(corner & 2));
    return float4((at * 2.0) - 1.0, 0.0, 1.0);
}

// Bends light above white towards the brightest the screen can show.
float limit_brightness(float light, float headroom)
{
    if (light <= 1.0)
    {
        return light;
    }
    if (headroom <= 1.0)
    {
        return 1.0;
    }
    const float room = headroom - 1.0;
    return 1.0 + (room * (1.0 - exp(-(light - 1.0) / room)));
}

float encode_srgb(float linear)
{
    return linear <= 0.0031308 ? linear * 12.92 : (1.055 * pow(linear, 1.0 / 2.4)) - 0.055;
}

// Desktops show sRGB with a power of 2.2, which is darker in the darks than the sRGB curve.
float match_desktop(float light)
{
    return light <= 1.0 ? pow(encode_srgb(max(light, 0.0)), 2.2) : light;
}

float3 encode_hdr10(float3 light)
{
    const float3 seen = float3(match_desktop(light.r), match_desktop(light.g),
                               match_desktop(light.b));
    // From the primaries of BT.709 to those of BT.2020, by BT.2087.
    const float3 wide = float3(dot(float3(0.6274, 0.3293, 0.0433), seen),
                               dot(float3(0.0691, 0.9195, 0.0114), seen),
                               dot(float3(0.0164, 0.0880, 0.8956), seen));
    // The curve of ST 2084, where 1 is 10000 nits.
    const float3 y = pow(saturate(max(wide, 0.0) * output.white), 0.1593017578125);
    return pow((0.8359375 + (18.8515625 * y)) / (1.0 + (18.6875 * y)), 78.84375);
}

[[shader("fragment")]]
float4 fragment_present(float4 position : SV_Position) : SV_Target
{
    const int2 pixel = int2(position.xy);
    const float4 over = interface.Load(int3(pixel, 0));
    float3 sharpened;
    FsrRcasF(sharpened.r, sharpened.g, sharpened.b, uint2(pixel - output.corner),
             uint4(asuint(output.sharpness), 0, 0, 0));
    const float3 light = expand_light(sharpened);
    const float headroom = output.headroom;
    const float3 lit = float3(limit_brightness(light.r, headroom), limit_brightness(light.g, headroom),
                              limit_brightness(light.b, headroom));
    const float3 seen = over.rgb + (lit * (1.0 - over.a));
    if (output.mode == 1)
    {
        return float4(encode_hdr10(seen), 1.0);
    }
    return float4(seen, 1.0);
}
