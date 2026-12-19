// Puts a frame together for the screen: the world's picture, in linear light
// where 1 is white and more is brighter, as FSR 3 left it at the picture's
// size (fsr3.slang), sharpened and brought to what the screen can show; then
// the interface over it, at white; then encoded as the screen takes it.
//
// The interface's picture holds its colours multiplied by how much it covers,
// which is what blending it over nothing leaves: so it goes over the world as
// it would have been blended over it.
//
// For a screen without HDR the output is the light itself, which the sRGB
// image it is written to encodes. For HDR10 it is that light as the desktop
// shows the same picture without HDR, made brighter where the world is
// brighter than white, in BT.2020's primaries and through ST 2084's curve.

struct Output
{
    // 0 for sRGB, 1 for HDR10.
    uint mode;
    // How bright white is shown, as a share of ST 2084's 10000 nits.
    float white;
    // How many times brighter than white the world can be shown.
    float headroom;
    // How much the world is sharpened: RCAS's own measure, 1 the most and
    // 0 none.
    float sharpness;
    // The top left corner of the pane being put together, in the picture's
    // pixels.
    int2 corner;
};

// The world of one pane, at the pane's size, and the interface, at the
// picture's. A picture is put together a pane at a time, each drawn only
// where the pane is.
[[vk::binding(0, 0)]] Texture2D<float4> world;
[[vk::binding(1, 0)]] Texture2D<float4> interface;
[[vk::push_constant]] ConstantBuffer<Output> output;

// RCAS, from AMD's FidelityFX Super Resolution 1, as the FidelityFX SDK has
// it, at full precision: each pixel sharpened as far as its four neighbours
// allow without going past the lightest or darkest of them. It is made for
// values from 0 to 1, so it is given the world's light squeezed into those,
// in a way that can be undone, as FSR 3 itself squeezes light.
#define FFX_GPU 1
#define FFX_HLSL 1
#define FFX_HLSL_SM 60
#define FFX_HALF 0
#define FFX_IMPLICIT_SHADER_REGISTER_BINDING_HLSL 0
#include "ffx_core.h"

float3 squeezed(float3 light)
{
    return light / (1.0 + max(max(light.r, light.g), light.b));
}

float3 unsqueezed(float3 value)
{
    return value / max(1.0 - max(max(value.r, value.g), value.b), 1.0e-5);
}

FfxFloat32x4 FsrRcasLoadF(FfxInt32x2 at)
{
    uint width, height;
    world.GetDimensions(width, height);
    const int2 inside = clamp(at, int2(0, 0), int2(int(width), int(height)) - 1);
    return float4(squeezed(max(world.Load(int3(inside, 0)).rgb, 0.0)), 1.0);
}

void FsrRcasInputF(inout FfxFloat32 r, inout FfxFloat32 g, inout FfxFloat32 b) {}

#define FSR_RCAS_F 1
#include "fsr1/ffx_fsr1.h"

// One triangle that covers the picture.
[[shader("vertex")]]
float4 vertex_present(uint corner : SV_VertexID) : SV_Position
{
    const float2 at = float2(float((corner << 1) & 2), float(corner & 2));
    return float4((at * 2.0) - 1.0, 0.0, 1.0);
}

// The world's light as it can be shown: as it is up to white, and past white
// bent toward the brightest the screen can show, which it never reaches. A
// stand-in until the world has light past white and a look is chosen for it.
float shown(float light, float headroom)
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

float encoded(float linear)
{
    return linear <= 0.0031308 ? linear * 12.92 : (1.055 * pow(linear, 1.0 / 2.4)) - 0.055;
}

// Light as a desktop shows it where it shows the same picture without HDR:
// by a 2.2 power of the sRGB value, as screens do, not by the sRGB curve,
// whose darks are lighter. Past white, as it is.
float as_desktop_shows(float light)
{
    return light <= 1.0 ? pow(encoded(max(light, 0.0)), 2.2) : light;
}

float3 hdr10(float3 light)
{
    const float3 seen = float3(as_desktop_shows(light.r), as_desktop_shows(light.g),
                               as_desktop_shows(light.b));
    // BT.2087's matrix from BT.709's primaries to BT.2020's.
    const float3 wide = float3(dot(float3(0.6274, 0.3293, 0.0433), seen),
                               dot(float3(0.0691, 0.9195, 0.0114), seen),
                               dot(float3(0.0164, 0.0880, 0.8956), seen));
    // ST 2084, where 1 is 10000 nits.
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
    const float3 light = unsqueezed(sharpened);
    const float headroom = output.headroom;
    const float3 lit = float3(shown(light.r, headroom), shown(light.g, headroom),
                              shown(light.b, headroom));
    const float3 seen = over.rgb + (lit * (1.0 - over.a));
    if (output.mode == 1)
    {
        return float4(hdr10(seen), 1.0);
    }
    return float4(seen, 1.0);
}
