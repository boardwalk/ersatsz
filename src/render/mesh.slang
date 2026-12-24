// Draws the meshes of a scene, lit by the sun and the sky. Each draw in the lists from
// cull.slang names the instance it draws. Every pixel also stores how far it moved since the
// last frame, for FSR 3.

// Matches the renderer.
static const int kMaxRings = 12;
// A draw is Vulkan's five words, then the slot of its instance.
static const uint kCommandWords = 6;

struct Globals
{
    // This one has the frame's jitter.
    float4x4 view_projection;
    // From the last frame, without jitter, but relative to this frame's origin.
    float4x4 view_projection_before;
    // xy: the jitter in clip space; zw: the size of a pixel in clip space.
    float4 jitter;
    float4 light_direction; // xyz: from the sun
    float4 eye;             // xyz: where the camera is
    // x: the radius of the curved world, or 0 for flat; y: the distance at which the curve
    // starts; z: the distance at which haze hides about two thirds, or 0 for none.
    float4 distance;
    float4 background;      // rgb: the sky and the haze
    // Only points with dot(xyz, point) + w of at least 0 are drawn.
    float4 beyond;
    // xyz: the view's origin, in whole metres.
    int4 origin;
    // Two for each ring: xy: the centre, z: where the far form starts, w: where it is complete,
    // or 0 for none; then x: the longest shift. See FarForm in scene.h.
    float4 rings[kMaxRings * 2];
    // The part of the picture drawn through doorways: from xy up to zw.
    int4 window;
};

struct Instance
{
    float4x4 model;
    // From the last frame.
    float4x4 before;
    // xyz: its origin, in whole metres; w: its ring of the ground, or -1.
    int4 at;
    float4 color;
    // x: its mesh; y: its group; z: the views it is drawn in.
    uint4 what;
};

struct Draw
{
    // 0 for lit, 1 for the background's colour, 2 for the dark edges of triangles, 3 for the
    // instance's own colour.
    float flat;
    // The start of the list among the draws.
    uint first;
};

[[vk::binding(0, 0)]] ConstantBuffer<Globals> globals;
[[vk::binding(1, 0)]] StructuredBuffer<Instance> instances;
[[vk::push_constant]] ConstantBuffer<Draw> draw;
// The view through doorways, and how far each of its pixels moved.
[[vk::binding(2, 0)]] Texture2D<float4> through;
[[vk::binding(3, 0)]] Texture2D<float2> through_moved;
[[vk::binding(4, 0)]] StructuredBuffer<uint> draws;

struct VertexInput
{
    float3 position : POSITION;
    // w here and in far_normal: the corner's shift east and south in its far form, as shares of
    // the longest shift.
    float4 normal : NORMAL;
    // a: 1 if it is checkered.
    float4 color : COLOR;
    float far_height : FARHEIGHT;
    float4 far_normal : FARNORMAL;
    float3 far_color : FARCOLOR;
    uint draw : SV_DrawIndex;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float3 normal;
    float4 color;
    float3 world;
    nointerpolation float shown;
    float4 before;
    // The distance past the plane `Globals::beyond`. Vulkan clips what is negative.
    float beyond : SV_ClipDistance0;
};

static const float kLineLift = 1.004;

// Lowers a point by the curve of the world, which is only in the picture.
float4 apply_curve(float4 world)
{
    if (globals.distance.x > 0.0)
    {
        float out = max(distance(world.xz, globals.eye.xz) - globals.distance.y, 0.0);
        world.y -= (out * out) / (2.0 * globals.distance.x);
    }
    return world;
}

[shader("vertex")]
VertexOutput vertex_main(VertexInput input)
{
    uint slot = draws[((draw.first + input.draw) * kCommandWords) + 5];
    Instance instance = instances[slot];
    float3 own = input.position;
    float3 own_normal = input.normal.xyz;
    float3 own_color = input.color.rgb;
    // Whole metres are subtracted as integers to stay exact.
    float3 offset = float3(instance.at.xyz - globals.origin.xyz);
    float4 far_form = float4(0.0, 0.0, 0.0, 0.0);
    if (instance.at.w >= 0)
    {
        far_form = globals.rings[instance.at.w * 2];
    }
    if (far_form.w > 0.0)
    {
        float2 off = abs(mul(instance.model, float4(own, 1.0)).xz + offset.xz - far_form.xy);
        float far = saturate((max(off.x, off.y) - far_form.z) / (far_form.w - far_form.z));
        float shift = globals.rings[(instance.at.w * 2) + 1].x;
        own.y = lerp(own.y, input.far_height, far);
        own.xz += float2(input.normal.w, input.far_normal.w) * (shift * far);
        own_normal = lerp(own_normal, input.far_normal.xyz, far);
        own_color = lerp(own_color, input.far_color, far);
    }
    float4 world = mul(instance.model, float4(own, 1.0)) + float4(offset, 0.0);

    VertexOutput output;
    output.position = mul(globals.view_projection, apply_curve(world));
    if (draw.flat > 2.5)
    {
        // Slightly nearer, so that lines on a surface are visible.
        output.position.z *= kLineLift;
    }
    // The far form and the curve change by much less than a pixel in one frame, so the current
    // ones are used.
    output.before = mul(globals.view_projection_before,
                        apply_curve(mul(instance.before, float4(own, 1.0)) + float4(offset, 0.0)));
    // Only correct if the scale is the same on every axis.
    output.normal = mul(instance.model, float4(own_normal, 0.0)).xyz;
    output.color = float4(instance.color.rgb * own_color, input.color.a);
    output.world = world.xyz;
    output.beyond = dot(globals.beyond.xyz, world.xyz) + globals.beyond.w;
    output.shown = instance.color.a;
    return output;
}

float4 shade(float3 normal, float3 color, float3 world)
{
    if (draw.flat > 2.5)
    {
        return float4(color, 1.0);
    }
    if (draw.flat > 1.5)
    {
        return float4(0.01, 0.012, 0.016, 1.0);
    }
    if (draw.flat > 0.5)
    {
        return float4(globals.background.rgb, 1.0);
    }
    float3 facing = normalize(normal);
    float sun = max(dot(facing, -normalize(globals.light_direction.xyz)), 0.0);
    // Light from the sky, and less from the ground.
    float sky = lerp(0.10, 0.34, (facing.y * 0.5) + 0.5);
    float3 lit = color * (sky + (sun * 0.72));
    if (globals.distance.z > 0.0)
    {
        float left = exp(-distance(world, globals.eye.xyz) / globals.distance.z);
        lit = lerp(globals.background.rgb, lit, left);
    }
    return float4(lit, 1.0);
}

// The order in which pixels of a 4 by 4 square are left out of something that is partly faded.
static const float kScatter[16] = {
    0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0,
};

bool is_left_out(float2 pixel, float shown)
{
    if (shown >= 1.0)
    {
        return false;
    }
    uint2 at = uint2(pixel) % 4u;
    return (kScatter[(at.y * 4u) + at.x] + 0.5) / 16.0 >= shown;
}

// `moved` is from the pixel's position now to its last one, as a share of the picture and
// without jitter.
struct PixelOutput
{
    float4 color : SV_Target0;
    float2 moved : SV_Target1;
};

PixelOutput make_output(float4 color, VertexOutput input)
{
    PixelOutput result;
    result.color = color;
    float2 now = ((input.position.xy * globals.jitter.zw) - 1.0) - globals.jitter.xy;
    result.moved = input.before.w > 1.0e-6 ? ((input.before.xy / input.before.w) - now) * 0.5
                                           : float2(0.0, 0.0);
    return result;
}

static const float kCheckerDark = 0.84;

// Checkers are one metre wide, and lie on whole metres of the world.
float3 get_surface_color(VertexOutput input)
{
    if (input.color.a < 0.5)
    {
        return input.color.rgb;
    }
    const int2 metre = int2(floor(input.world.xz)) + globals.origin.xz;
    return ((metre.x + metre.y) & 1) != 0 ? input.color.rgb * kCheckerDark : input.color.rgb;
}

[shader("fragment")]
PixelOutput fragment_main(VertexOutput input)
{
    if (is_left_out(input.position.xy, input.shown))
    {
        discard;
    }
    return make_output(shade(input.normal, get_surface_color(input), input.world), input);
}

[shader("fragment")]
PixelOutput fragment_window(VertexOutput input)
{
    if (is_left_out(input.position.xy, input.shown))
    {
        discard;
    }
    const int3 pixel = int3(int2(input.position.xy), 0);
    if (any(pixel.xy < globals.window.xy) || any(pixel.xy >= globals.window.zw))
    {
        return make_output(float4(globals.background.rgb, 1.0), input);
    }
    PixelOutput result;
    result.color = through.Load(pixel);
    result.moved = through_moved.Load(pixel);
    return result;
}
