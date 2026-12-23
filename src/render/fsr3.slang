// AMD's FidelityFX Super Resolution 3.1, which scales a scene up to the size of the picture.
// The passes are in AMD's headers. This file has what those headers expect from the program:
// images, constants, and functions with the names AMD chose. fsr3.cpp runs the passes, and
// docs/render.md explains what they get.

// Matches Constants in fsr3.cpp.
struct Constants
{
    int2 render_size;
    int2 previous_render_size;
    int2 upscale_size;
    int2 previous_upscale_size;
    // The size of the picture and of the images, and the render size divided by it.
    int2 max_size;
    float2 downscale_factor;
    float4 device_to_view_depth;
    float2 jitter;
    float2 previous_jitter;
    float tan_half_fov;
    float jitter_sequence_length;
    float frame_index;
    float unused0;
    uint spd_mips;
    uint spd_work_groups;
    float2 unused1;
    // These have no jitter, and are relative to this frame's origin.
    float4x4 clip_to_world;
    float4x4 previous_view_projection;
    float4 eye;
    float4 previous_eye;
};

// In the order of Binding in fsr3.cpp. For images in pairs, the frames take turns at reading
// one and writing the other.
[[vk::binding(0, 0)]] ConstantBuffer<Constants> fsr;
[[vk::binding(1, 0)]] SamplerState linear_clamp;
[[vk::binding(2, 0)]] Texture2D<float4> input_color;
[[vk::binding(3, 0)]] Texture2D<float> input_depth;
[[vk::binding(4, 0)]] Texture2D<float2> dilated_motion;
[[vk::binding(5, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> dilated_motion_out;
[[vk::binding(6, 0)]] Texture2D<float> dilated_depth;
[[vk::binding(7, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> dilated_depth_out;
[[vk::binding(8, 0)]] [[vk::image_format("r32ui")]] RWTexture2D<uint> reconstructed_depth;
// The farthest depth, and later the luma instability, which share an image.
[[vk::binding(9, 0)]] Texture2D<float> intermediate;
[[vk::binding(10, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> intermediate_out;
[[vk::binding(11, 0)]] Texture2D<float> current_luma;
[[vk::binding(12, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> current_luma_out;
[[vk::binding(13, 0)]] Texture2D<float> previous_luma;
[[vk::binding(14, 0)]] Texture2D<float4> luma_history;
[[vk::binding(15, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> luma_history_out;
// The mip pyramid. The passes write six levels, and read the sixth back.
[[vk::binding(16, 0)]] Texture2D<float2> spd_mips;
[[vk::binding(17, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> spd_mip0;
[[vk::binding(18, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> spd_mip1;
[[vk::binding(19, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> spd_mip2;
[[vk::binding(20, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> spd_mip3;
[[vk::binding(21, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> spd_mip4;
[[vk::binding(22, 0)]] [[vk::image_format("rg16f")]] globallycoherent RWTexture2D<float2> spd_mip5;
[[vk::binding(23, 0)]] Texture2D<float> farthest_mip1;
[[vk::binding(24, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> farthest_mip1_out;
[[vk::binding(25, 0)]] Texture2D<float4> reactive;
[[vk::binding(26, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> reactive_out;
[[vk::binding(27, 0)]] Texture2D<float> accumulation;
[[vk::binding(28, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> accumulation_out;
[[vk::binding(29, 0)]] Texture2D<float> shading_change;
[[vk::binding(30, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> shading_change_out;
[[vk::binding(31, 0)]] [[vk::image_format("r8")]] RWTexture2D<float> new_locks;
// The upscaled picture with each pixel's lock, which the next frame adds to.
[[vk::binding(32, 0)]] Texture2D<float4> history;
[[vk::binding(33, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> history_out;
[[vk::binding(34, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> output;
// Bytes 0 to 3 are SPD's counter, and bytes 16 to 31 the frame's luma.
[[vk::binding(35, 0)]] globallycoherent RWByteAddressBuffer state;
// The distance each pixel moved since the last frame.
[[vk::binding(36, 0)]] Texture2D<float2> input_moved;

#define FFX_GPU 1
#define FFX_HLSL 1
#define FFX_HLSL_SM 60
#define FFX_HALF 0
// Uses the bindings above, not the SDK's.
#define FFX_IMPLICIT_SHADER_REGISTER_BINDING_HLSL 0
// Only for Xbox, but the compiler warns if it is missing.
#define __XBATG_EXTRA_16_BIT_OPTIMISATION 0
// Uses shared memory, since devices differ in how they arrange quads in compute.
#define FFX_SPD_NO_WAVE_OPERATIONS 1
// Light goes above white, depth is inverted, and present.slang does the sharpening.
#define FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT 1
#define FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS 1
#define FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS 0
#define FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH 1
#define FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING 0
#define FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE 0
#define FFX_FSR3UPSCALER_OPTION_UPSAMPLE_USE_LANCZOS_TYPE 2
#define FFX_FSR3UPSCALER_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF 0
#define FFX_FSR3UPSCALER_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF 0
#define FFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF 0
#define FFX_FSR3UPSCALER_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF 0

#include "ffx_core.h"

FfxInt32x2 RenderSize() { return fsr.render_size; }
FfxInt32x2 PreviousFrameRenderSize() { return fsr.previous_render_size; }
FfxInt32x2 MaxRenderSize() { return fsr.max_size; }
FfxInt32x2 UpscaleSize() { return fsr.upscale_size; }
FfxInt32x2 PreviousFrameUpscaleSize() { return fsr.previous_upscale_size; }
FfxInt32x2 MaxUpscaleSize() { return fsr.max_size; }
FfxFloat32x2 Jitter() { return fsr.jitter; }
FfxFloat32x2 PreviousFrameJitter() { return fsr.previous_jitter; }
FfxFloat32x4 DeviceToViewSpaceTransformFactors() { return fsr.device_to_view_depth; }
FfxFloat32x2 DownscaleFactor() { return fsr.downscale_factor; }
FfxFloat32 TanHalfFoV() { return fsr.tan_half_fov; }
FfxFloat32 JitterSequenceLength() { return fsr.jitter_sequence_length; }
FfxFloat32 FrameIndex() { return fsr.frame_index; }
FfxUInt32 MipCount() { return fsr.spd_mips; }
FfxUInt32 NumWorkGroups() { return fsr.spd_work_groups; }
FfxUInt32x2 WorkGroupOffset() { return FfxUInt32x2(0, 0); }

// The SDK's defaults, apart from the exposure, which is not used. Motion is already without
// jitter, and units are metres.
FfxFloat32x2 MotionVectorScale() { return FfxFloat32x2(1.0, 1.0); }
FfxFloat32x2 MotionVectorJitterCancellation() { return FfxFloat32x2(0.0, 0.0); }
FfxFloat32 ViewSpaceToMetersFactor() { return 1.0; }
FfxFloat32 VelocityFactor() { return 1.0; }
FfxFloat32 AccumulationAddedPerFrame() { return 1.0 / 3.0; }
FfxFloat32 MinDisocclusionAccumulation() { return -1.0 / 3.0; }
FfxFloat32 Exposure() { return 1.0; }
FfxFloat32 DeltaPreExposure() { return 1.0; }
FfxFloat32 DeltaTime() { return 1.0 / 60.0; }

// Images are as big as the picture, but only the render size of them is drawn.
int2 clamp_to_render(int2 at) { return clamp(at, int2(0, 0), fsr.render_size - 1); }
int2 clamp_to_upscale(int2 at) { return clamp(at, int2(0, 0), fsr.upscale_size - 1); }

// Dispatches round up to whole groups, so some threads are outside.
bool is_inside(int2 at, int2 size) { return all(at >= int2(0, 0)) && all(at < size); }

// The sky is infinitely far, so only the camera's turning moves it.
float2 get_sky_motion(int2 pixel)
{
    const float2 ndc = ((float2(pixel) + 0.5) / float2(fsr.render_size)) * 2.0 - 1.0;
    const float4 seen = mul(fsr.clip_to_world, float4(ndc, 0.0, 1.0));
    const float3 then = fsr.previous_eye.xyz + ((seen.xyz / seen.w) - fsr.eye.xyz);
    const float4 clip = mul(fsr.previous_view_projection, float4(then, 1.0));
    if (clip.w <= 1.0e-6)
    {
        return float2(0.0, 0.0);
    }
    return ((clip.xy / clip.w) - ndc) * 0.5;
}

FfxFloat32 LoadInputDepth(FfxInt32x2 at) { return input_depth.Load(int3(clamp_to_render(at), 0)); }
FfxFloat32x3 LoadInputColor(FfxInt32x2 at) { return input_color.Load(int3(clamp_to_render(at), 0)).rgb; }
FfxFloat32x2 LoadInputMotionVector(FfxInt32x2 at)
{
    const int3 pixel = int3(clamp_to_render(at), 0);
    return input_depth.Load(pixel) <= 0.0 ? get_sky_motion(pixel.xy) : input_moved.Load(pixel);
}

// These masks are not used.
FfxFloat32 LoadReactiveMask(FfxInt32x2 at) { return 0.0; }
FfxInt32x2 GetTransparencyAndCompositionMaskResourceDimensions() { return FfxInt32x2(1, 1); }
FfxFloat32 SampleTransparencyAndCompositionMask(FfxFloat32x2 uv) { return 0.0; }

// Only used with the SDK's table, which is off.
FfxFloat32 SampleLanczos2Weight(FfxFloat32 x) { return 0.0; }

void StoreDilatedMotionVector(FfxInt32x2 at, FfxFloat32x2 motion)
{
    if (is_inside(at, fsr.max_size))
    {
        dilated_motion_out[uint2(at)] = motion;
    }
}
FfxFloat32x2 LoadDilatedMotionVector(FfxInt32x2 at)
{
    return dilated_motion.Load(int3(clamp_to_render(at), 0));
}

void StoreDilatedDepth(FfxInt32x2 at, FfxFloat32 depth)
{
    if (is_inside(at, fsr.max_size))
    {
        dilated_depth_out[uint2(at)] = depth;
    }
}
FfxFloat32 LoadDilatedDepth(FfxInt32x2 at) { return dilated_depth.Load(int3(clamp_to_render(at), 0)); }

// Keeps the nearest depth, which is the largest since depth is inverted.
void StoreReconstructedDepth(FfxInt32x2 at, FfxFloat32 depth)
{
    InterlockedMax(reconstructed_depth[uint2(at)], asuint(depth));
}
FfxFloat32 LoadReconstructedPrevDepth(FfxInt32x2 at)
{
    return asfloat(reconstructed_depth[uint2(clamp_to_render(at))]);
}

void StoreFarthestDepth(FfxInt32x2 at, FfxFloat32 depth)
{
    if (is_inside(at, fsr.max_size))
    {
        intermediate_out[uint2(at)] = depth;
    }
}
FfxFloat32 LoadFarthestDepth(FfxInt32x2 at) { return intermediate.Load(int3(clamp_to_render(at), 0)); }

void StoreLumaInstability(FfxInt32x2 at, FfxFloat32 instability)
{
    if (is_inside(at, fsr.max_size))
    {
        intermediate_out[uint2(at)] = instability;
    }
}
FfxFloat32 SampleLumaInstability(FfxFloat32x2 uv)
{
    return intermediate.SampleLevel(linear_clamp, uv, 0.0);
}

void StoreCurrentLuma(FfxInt32x2 at, FfxFloat32 luma)
{
    if (is_inside(at, fsr.max_size))
    {
        current_luma_out[uint2(at)] = luma;
    }
}
FfxFloat32 LoadCurrentLuma(FfxInt32x2 at) { return current_luma.Load(int3(clamp_to_render(at), 0)); }
FfxFloat32 SampleCurrentLuma(FfxFloat32x2 uv)
{
    return current_luma.SampleLevel(linear_clamp, uv, 0.0);
}
FfxFloat32 LoadPreviousLuma(FfxInt32x2 at)
{
    const int2 last = fsr.previous_render_size - 1;
    return previous_luma.Load(int3(clamp(at, int2(0, 0), last), 0));
}

void StoreLumaHistory(FfxInt32x2 at, FfxFloat32x4 value)
{
    if (is_inside(at, fsr.max_size))
    {
        luma_history_out[uint2(at)] = value;
    }
}
FfxFloat32x4 SampleLumaHistory(FfxFloat32x2 uv)
{
    return luma_history.SampleLevel(linear_clamp, uv, 0.0);
}

void StorePyramid(FfxInt32x2 at, FfxFloat32x2 value, FfxUInt32 level)
{
    const uint2 pixel = uint2(at);
    switch (level)
    {
    case 0: spd_mip0[pixel] = value; break;
    case 1: spd_mip1[pixel] = value; break;
    case 2: spd_mip2[pixel] = value; break;
    case 3: spd_mip3[pixel] = value; break;
    case 4: spd_mip4[pixel] = value; break;
    case 5: spd_mip5[pixel] = value; break;
    default: break;
    }
}
FfxFloat32x2 RWLoadPyramid(FfxInt32x2 at, FfxUInt32 level)
{
    return level == 5 ? spd_mip5[uint2(at)] : FfxFloat32x2(0.0, 0.0);
}
FfxInt32x2 GetSPDMipDimensions(FfxUInt32 level)
{
    uint width, height, levels;
    spd_mips.GetDimensions(level, width, height, levels);
    return FfxInt32x2(int(width), int(height));
}
FfxFloat32x2 SampleSPDMipLevel(FfxFloat32x2 uv, FfxUInt32 level)
{
    return spd_mips.SampleLevel(linear_clamp, uv, float(level));
}

void SPD_IncreaseAtomicCounter(inout FfxUInt32 counter) { state.InterlockedAdd(0, 1u, counter); }
void SPD_ResetAtomicCounter() { state.Store(0, 0u); }

FfxFloat32x4 LoadFrameInfo() { return asfloat(state.Load4(16)); }
void StoreFrameInfo(FfxFloat32x4 value) { state.Store4(16, asuint(value)); }
FfxFloat32x4 FrameInfo() { return LoadFrameInfo(); }

void StoreFarthestDepthMip1(FfxInt32x2 at, FfxFloat32 depth)
{
    if (is_inside(at, fsr.max_size / 2))
    {
        farthest_mip1_out[uint2(at)] = depth;
    }
}
FfxInt32x2 GetFarthestDepthMip1ResourceDimensions()
{
    uint width, height;
    farthest_mip1.GetDimensions(width, height);
    return FfxInt32x2(int(width), int(height));
}
FfxFloat32 SampleFarthestDepthMip1(FfxFloat32x2 uv)
{
    return farthest_mip1.SampleLevel(linear_clamp, uv, 0.0);
}

void StoreShadingChange(FfxInt32x2 at, FfxFloat32 change)
{
    if (is_inside(at, fsr.max_size / 2))
    {
        shading_change_out[uint2(at)] = change;
    }
}
FfxFloat32 SampleShadingChange(FfxFloat32x2 uv)
{
    return shading_change.SampleLevel(linear_clamp, uv, 0.0);
}

void StoreDilatedReactiveMasks(FfxInt32x2 at, FfxFloat32x4 masks)
{
    if (is_inside(at, fsr.max_size))
    {
        reactive_out[uint2(at)] = masks;
    }
}
FfxFloat32x4 SampleDilatedReactiveMasks(FfxFloat32x2 uv)
{
    return reactive.SampleLevel(linear_clamp, uv, 0.0);
}

void StoreAccumulation(FfxInt32x2 at, FfxFloat32 value)
{
    if (is_inside(at, fsr.max_size))
    {
        accumulation_out[uint2(at)] = value;
    }
}
FfxFloat32 SampleAccumulation(FfxFloat32x2 uv)
{
    return accumulation.SampleLevel(linear_clamp, uv, 0.0);
}

void StoreNewLocks(FfxInt32x2 at, FfxFloat32 value)
{
    if (is_inside(at, fsr.max_size))
    {
        new_locks[uint2(at)] = value;
    }
}
FfxFloat32 LoadRwNewLocks(FfxInt32x2 at) { return new_locks[uint2(clamp_to_upscale(at))]; }

FfxFloat32x4 LoadHistory(FfxInt32x2 at)
{
    const int2 last = fsr.previous_upscale_size - 1;
    return history.Load(int3(clamp(at, int2(0, 0), last), 0));
}
void StoreInternalColorAndWeight(FfxInt32x2 at, FfxFloat32x4 value)
{
    if (is_inside(at, fsr.max_size))
    {
        history_out[uint2(at)] = value;
    }
}
void StoreUpscaledOutput(FfxInt32x2 at, FfxFloat32x3 color)
{
    if (is_inside(at, fsr.upscale_size))
    {
        output[uint2(at)] = float4(color, 1.0);
    }
}

// A namespace for each pass, since two of them define the same SPD functions.
#define FSR3UPSCALER_BIND_SRV_FRAME_INFO 1
#include "fsr3upscaler/ffx_fsr3upscaler_common.h"

namespace prepare_inputs
{
#include "fsr3upscaler/ffx_fsr3upscaler_prepare_inputs.h"
}
namespace luma_pyramid
{
#include "fsr3upscaler/ffx_fsr3upscaler_luma_pyramid.h"
}
namespace shading_change_pyramid
{
#include "fsr3upscaler/ffx_fsr3upscaler_shading_change_pyramid.h"
}
namespace shading_change_pass
{
#include "fsr3upscaler/ffx_fsr3upscaler_shading_change.h"
}
namespace prepare_reactivity
{
#include "fsr3upscaler/ffx_fsr3upscaler_prepare_reactivity.h"
}
namespace luma_instability
{
#include "fsr3upscaler/ffx_fsr3upscaler_luma_instability.h"
}
namespace accumulate
{
#include "fsr3upscaler/ffx_fsr3upscaler_sample.h"
#include "fsr3upscaler/ffx_fsr3upscaler_upsample.h"
#include "fsr3upscaler/ffx_fsr3upscaler_reproject.h"
#include "fsr3upscaler/ffx_fsr3upscaler_accumulate.h"
}

[[shader("compute")]]
[numthreads(8, 8, 1)]
void fsr3_prepare_inputs(uint3 id : SV_DispatchThreadID)
{
    prepare_inputs::PrepareInputs(int2(id.xy));
}

[[shader("compute")]]
[numthreads(256, 1, 1)]
void fsr3_luma_pyramid(uint3 group : SV_GroupID, uint index : SV_GroupIndex)
{
    luma_pyramid::ComputeAutoExposure(group, index);
}

[[shader("compute")]]
[numthreads(256, 1, 1)]
void fsr3_shading_change_pyramid(uint3 group : SV_GroupID, uint index : SV_GroupIndex)
{
    shading_change_pyramid::ComputeShadingChangePyramid(group, index);
}

[[shader("compute")]]
[numthreads(8, 8, 1)]
void fsr3_shading_change(uint3 id : SV_DispatchThreadID)
{
    shading_change_pass::ShadingChange(int2(id.xy));
}

[[shader("compute")]]
[numthreads(8, 8, 1)]
void fsr3_prepare_reactivity(uint3 id : SV_DispatchThreadID)
{
    prepare_reactivity::PrepareReactivity(int2(id.xy));
}

[[shader("compute")]]
[numthreads(8, 8, 1)]
void fsr3_luma_instability(uint3 id : SV_DispatchThreadID)
{
    luma_instability::LumaInstability(int2(id.xy));
}

[[shader("compute")]]
[numthreads(8, 8, 1)]
void fsr3_accumulate(uint3 id : SV_DispatchThreadID)
{
    accumulate::Accumulate(int2(id.xy));
}
