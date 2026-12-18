// The world, drawn at the render scale, brought up to the picture's size by
// AMD's FidelityFX Super Resolution 3.1 upscaler: the SDK's own passes (its
// headers, which build.py fetches into vendor/FidelityFX), at full precision,
// and here what the SDK leaves to the program that uses them: where each pass
// reads and writes its images, and its constants. fsr3.cpp runs the passes.
//
// Each frame the world is drawn with its projection moved by a fraction of a
// pixel, a different fraction each frame, and the passes gather the frames
// into one at the picture's size, each frame's pixels put back where they have
// since moved. A pixel's motion is the camera's: worked out from its depth and
// the camera of this frame and the last (camera_motion). The world's light is
// given as it is, 1 white and more brighter; FSR 3 squeezes it itself.
//
// Its images are the picture's size, which the size the world is drawn at
// never exceeds: what is read of them at that smaller size is kept within it.

// ---- What the SDK's own program would bind ----

// fsr3.cpp Constants: what changes from frame to frame.
struct Constants
{
    int2 render_size;
    int2 previous_render_size;
    int2 upscale_size;
    int2 previous_upscale_size;
    // The picture's size, which the images are, and the render size over it.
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
    // The camera: this frame's view and projection without its jitter, the
    // other way, from clip space to the scene's; the last frame's, without
    // its jitter; what to add to a point to have it as the last frame
    // measured it; and the eye this frame, and the last frame's in its own
    // measure (w unused).
    float4x4 clip_to_world;
    float4x4 previous_view_projection;
    float4 shift;
    float4 eye;
    float4 previous_eye;
};

// fsr3.cpp Binding, in the same order. Where a pair of images is taken in
// turns, one read and the other written, each frame's set has them the other
// way round from the last's.
[[vk::binding(0, 0)]] ConstantBuffer<Constants> fsr;
[[vk::binding(1, 0)]] SamplerState linear_clamp; // between texels, at every level
[[vk::binding(2, 0)]] Texture2D<float4> input_color;
[[vk::binding(3, 0)]] Texture2D<float> input_depth;
[[vk::binding(4, 0)]] Texture2D<float2> dilated_motion;
[[vk::binding(5, 0)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> dilated_motion_out;
[[vk::binding(6, 0)]] Texture2D<float> dilated_depth;
[[vk::binding(7, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> dilated_depth_out;
[[vk::binding(8, 0)]] [[vk::image_format("r32ui")]] RWTexture2D<uint> reconstructed_depth;
// The farthest depth, then the luma's instability: the SDK's one image for both.
[[vk::binding(9, 0)]] Texture2D<float> intermediate;
[[vk::binding(10, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> intermediate_out;
[[vk::binding(11, 0)]] Texture2D<float> current_luma;
[[vk::binding(12, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> current_luma_out;
[[vk::binding(13, 0)]] Texture2D<float> previous_luma;
[[vk::binding(14, 0)]] Texture2D<float4> luma_history;
[[vk::binding(15, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> luma_history_out;
// SPD's pyramid: every level read, its first six written, the sixth read back
// by the last group to finish.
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
// The picture at its own size with each pixel's lock: what the next frame
// gathers onto.
[[vk::binding(32, 0)]] Texture2D<float4> history;
[[vk::binding(33, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> history_out;
[[vk::binding(34, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> output;
// SPD's counter (bytes 0 to 3), and the frame's luma as the luma pyramid
// leaves it (bytes 16 to 31).
[[vk::binding(35, 0)]] globallycoherent RWByteAddressBuffer state;

// ---- The SDK's core, then what its passes ask of the program ----

#define FFX_GPU 1
#define FFX_HLSL 1
#define FFX_HLSL_SM 60
#define FFX_HALF 0
// Bindings as declared above, not by the SDK's own register numbers.
#define FFX_IMPLICIT_SHADER_REGISTER_BINDING_HLSL 0
// The SDK asks after this for Xbox Series consoles, by a name the compiler
// warns of where it is not defined.
#define __XBATG_EXTRA_16_BIT_OPTIMISATION 0
// SPD's reductions through group-shared memory rather than quad operations,
// which a compute shader's quads leave to the device to arrange.
#define FFX_SPD_NO_WAVE_OPERATIONS 1
// Light past white; motion at the render size and without the jitter; depth
// the wrong way round, as the renderer has it; the Lanczos weights worked
// out, not looked up in the SDK's table; sharpening left to present.slang.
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

// What is the same every frame: the SDK's own defaults where it has them.
// The motion is in the picture's share already, and has no jitter in it to
// take out. The world's units are metres. Its light is as it is, with no
// exposure of FSR's own and nothing to undo of the last frame's. The time
// between frames is only for how fast the frame's luma follows the light,
// which nothing here reads.
FfxFloat32x2 MotionVectorScale() { return FfxFloat32x2(1.0, 1.0); }
FfxFloat32x2 MotionVectorJitterCancellation() { return FfxFloat32x2(0.0, 0.0); }
FfxFloat32 ViewSpaceToMetersFactor() { return 1.0; }
FfxFloat32 VelocityFactor() { return 1.0; }
FfxFloat32 AccumulationAddedPerFrame() { return 1.0 / 3.0; }
FfxFloat32 MinDisocclusionAccumulation() { return -1.0 / 3.0; }
FfxFloat32 Exposure() { return 1.0; }
FfxFloat32 DeltaPreExposure() { return 1.0; }
FfxFloat32 DeltaTime() { return 1.0 / 60.0; }

// A pixel at the render size, kept within what was drawn; and one at the
// picture's.
int2 in_render(int2 at) { return clamp(at, int2(0, 0), fsr.render_size - 1); }
int2 in_upscale(int2 at) { return clamp(at, int2(0, 0), fsr.upscale_size - 1); }

// Whether a pass's thread is within an image `size` big: a dispatch rounds
// up to whole groups.
bool inside(int2 at, int2 size) { return all(at >= int2(0, 0)) && all(at < size); }

// Where the point a pixel shows was on the screen the last frame, as an
// offset in the picture's share (the SDK's motion), from its depth and the
// camera of either frame: unprojected without this frame's jitter, moved
// into the last frame's measure, and projected without the last frame's
// jitter. What was drawn at the furthest the camera sees, the sky, is as
// far as can be: only the camera's turning moves it. Clip space's y points
// down the screen, as the picture's does.
float2 camera_motion(int2 at)
{
    const int2 pixel = in_render(at);
    const float depth = input_depth.Load(int3(pixel, 0));
    const float2 ndc = ((float2(pixel) + 0.5) / float2(fsr.render_size)) * 2.0 - 1.0;
    const float4 seen = mul(fsr.clip_to_world, float4(ndc, depth, 1.0));
    const float3 point = seen.xyz / seen.w;
    const float3 then = depth <= 0.0 ? fsr.previous_eye.xyz + (point - fsr.eye.xyz)
                                     : point + fsr.shift.xyz;
    const float4 clip = mul(fsr.previous_view_projection, float4(then, 1.0));
    if (clip.w <= 1.0e-6)
    {
        return float2(0.0, 0.0);
    }
    return ((clip.xy / clip.w) - ndc) * 0.5;
}

FfxFloat32 LoadInputDepth(FfxInt32x2 at) { return input_depth.Load(int3(in_render(at), 0)); }
FfxFloat32x3 LoadInputColor(FfxInt32x2 at) { return input_color.Load(int3(in_render(at), 0)).rgb; }
FfxFloat32x2 LoadInputMotionVector(FfxInt32x2 at) { return camera_motion(at); }

// No reactive mask, and no transparency and composition mask, yet.
FfxFloat32 LoadReactiveMask(FfxInt32x2 at) { return 0.0; }
FfxInt32x2 GetTransparencyAndCompositionMaskResourceDimensions() { return FfxInt32x2(1, 1); }
FfxFloat32 SampleTransparencyAndCompositionMask(FfxFloat32x2 uv) { return 0.0; }

// The table of Lanczos weights, which only the SDK's table permutation reads.
FfxFloat32 SampleLanczos2Weight(FfxFloat32 x) { return 0.0; }

void StoreDilatedMotionVector(FfxInt32x2 at, FfxFloat32x2 motion)
{
    if (inside(at, fsr.max_size))
    {
        dilated_motion_out[uint2(at)] = motion;
    }
}
FfxFloat32x2 LoadDilatedMotionVector(FfxInt32x2 at)
{
    return dilated_motion.Load(int3(in_render(at), 0));
}

void StoreDilatedDepth(FfxInt32x2 at, FfxFloat32 depth)
{
    if (inside(at, fsr.max_size))
    {
        dilated_depth_out[uint2(at)] = depth;
    }
}
FfxFloat32 LoadDilatedDepth(FfxInt32x2 at) { return dilated_depth.Load(int3(in_render(at), 0)); }

// The last frame's nearest depth where each pixel's point was then: the
// nearest of those that land there kept, which is the largest, the depth
// being the wrong way round.
void StoreReconstructedDepth(FfxInt32x2 at, FfxFloat32 depth)
{
    InterlockedMax(reconstructed_depth[uint2(at)], asuint(depth));
}
FfxFloat32 LoadReconstructedPrevDepth(FfxInt32x2 at)
{
    return asfloat(reconstructed_depth[uint2(in_render(at))]);
}

void StoreFarthestDepth(FfxInt32x2 at, FfxFloat32 depth)
{
    if (inside(at, fsr.max_size))
    {
        intermediate_out[uint2(at)] = depth;
    }
}
FfxFloat32 LoadFarthestDepth(FfxInt32x2 at) { return intermediate.Load(int3(in_render(at), 0)); }

void StoreLumaInstability(FfxInt32x2 at, FfxFloat32 instability)
{
    if (inside(at, fsr.max_size))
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
    if (inside(at, fsr.max_size))
    {
        current_luma_out[uint2(at)] = luma;
    }
}
FfxFloat32 LoadCurrentLuma(FfxInt32x2 at) { return current_luma.Load(int3(in_render(at), 0)); }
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
    if (inside(at, fsr.max_size))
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
    if (inside(at, fsr.max_size / 2))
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
    if (inside(at, fsr.max_size / 2))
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
    if (inside(at, fsr.max_size))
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
    if (inside(at, fsr.max_size))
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
    if (inside(at, fsr.max_size))
    {
        new_locks[uint2(at)] = value;
    }
}
FfxFloat32 LoadRwNewLocks(FfxInt32x2 at) { return new_locks[uint2(in_upscale(at))]; }

FfxFloat32x4 LoadHistory(FfxInt32x2 at)
{
    const int2 last = fsr.previous_upscale_size - 1;
    return history.Load(int3(clamp(at, int2(0, 0), last), 0));
}
void StoreInternalColorAndWeight(FfxInt32x2 at, FfxFloat32x4 value)
{
    if (inside(at, fsr.max_size))
    {
        history_out[uint2(at)] = value;
    }
}
void StoreUpscaledOutput(FfxInt32x2 at, FfxFloat32x3 color)
{
    if (inside(at, fsr.upscale_size))
    {
        output[uint2(at)] = float4(color, 1.0);
    }
}

// ---- The passes ----
//
// Each pass's part of the SDK in a namespace of its own: the two pyramids
// define the same SPD callbacks, and include SPD itself, each for its own.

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

// In the SDK's order (fsr3.cpp record): the depth dilated, the motion taken
// at the nearest of each pixel's neighbours, the last frame's depth
// reconstructed and the luma; the luma's pyramid, and the farthest depth's;
// how the shading changed since the last frame, and its pyramid; the
// reactivity, disocclusion and accumulation; how unstable each pixel's luma
// has been; and the frames gathered into the output.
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
