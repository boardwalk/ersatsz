// Draws every mesh: the mesh's own colours times one colour for each instance,
// lit by one sun and the sky.
//
// Nothing is bound for each draw. A frame binds one set holding every
// instance the renderer keeps, and the lists of draws cull.slang made of
// them, each of which says which instance it draws. A draw that is in no
// list says where its instances start instead.
//
// Beside its colour, each pixel has how far what it shows moved across the
// picture since the frame before, for FSR 3 to follow it by: from the
// camera's moving, and the instance's.
//
// A view seen through a doorway is clipped to what is beyond the doorway:
// see View::clip_plane in scene.h.

// The most sizes of block the ground has, each with its far form; the same
// as the renderer's.
static const int kMaxRings = 12;
// A draw in a list: Vulkan's five words, then the slot of the instance it
// draws.
static const uint kCommandWords = 6;

struct Globals
{
    // The scene to clip space, with the frame's jitter; and as the frame
    // before had it, without, measured as this frame's scene is.
    float4x4 view_projection;
    float4x4 view_projection_before;
    // xy: how far the jitter moves the picture in clip space; zw: how much
    // of clip space a pixel is, each way.
    float4 jitter;
    float4 light_direction; // xyz: the way the light travels
    float4 eye;             // xyz: where the camera is
    // x: the radius of the planet the world curves like, or 0 for flat; y:
    // how far from the camera the curve starts; z: how far off haze has
    // taken all but a third of a thing's colour, or 0 for none.
    float4 distance;
    float4 background;      // rgb: what shows where there is nothing
    // What is drawn is beyond this plane: where the dot product of a point
    // with xyz, plus w, is not less than nothing.
    float4 beyond;
    // xyz: where the view is measured from, in whole metres.
    int4 origin;
    // How the ground of each size of block turns into its far form, see
    // FarForm in scene.h, two for each: the first's xy, where round, east and
    // south; z, from how far; w, by how far, or 0 for none. The second's x,
    // how far a whole share of a corner's far shift is.
    float4 rings[kMaxRings * 2];
    // The pixels of what is seen through doorways that are drawn: from xy up
    // to but not including zw.
    int4 window;
};

// One the renderer keeps: see Instance in scene.h.
struct Instance
{
    // From where it is measured from.
    float4x4 model;
    // As it was the frame before.
    float4x4 before;
    // xyz: where it is measured from, in whole metres; w: the ring of the
    // ground it turns as, or -1.
    int4 at;
    // rgb: its colour; a: how much of it is drawn.
    float4 color;
    // x: its mesh; y: its group; z: the views it is drawn in.
    uint4 what;
};

struct Draw
{
    // 1 for the background's colour. 2 for the dark of a triangle's edge.
    float flat;
    // Where the list drawn starts among the draws.
    uint first;
};


[[vk::binding(0, 0)]] ConstantBuffer<Globals> globals;
[[vk::binding(1, 0)]] StructuredBuffer<Instance> instances;
[[vk::push_constant]] ConstantBuffer<Draw> draw;
// What is seen through doorways: a picture the size of this one, and how
// far what each of its pixels shows moved.
[[vk::binding(2, 0)]] Texture2D<float4> through;
[[vk::binding(3, 0)]] Texture2D<float2> through_moved;
[[vk::binding(4, 0)]] StructuredBuffer<uint> draws;

struct VertexInput
{
    float3 position : POSITION;
    // The fourth part of each way up is how far east, and how far south,
    // the corner is in its far form, as a share of the instance's shift.
    float4 normal : NORMAL;
    // a: 1 where it is checkered, see Vertex in scene.h.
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
    // a: whether it is checkered, the same at every corner of a face.
    float4 color;
    float3 world;
    nointerpolation float shown;
    // Where it was in clip space the frame before.
    float4 before;
    // How far beyond the plane that the view keeps what is beyond it is:
    // what is short of it is clipped away.
    float beyond : SV_ClipDistance0;
};

// Where the world puts what is at `world`: the curve of the world is in the
// picture only, so everything is where it is, and is drawn lower the further
// from the camera it is.
float4 drawn_at(float4 world)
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
    // A mesh with a far form turns into it with distance: this is the one
    // thing that has to be done for each corner on each frame, because how
    // far off a corner is changes with every step the camera takes.
    float3 own = input.position;
    float3 own_normal = input.normal.xyz;
    float3 own_color = input.color.rgb;
    // Where it is measured from, from where the view is: whole metres,
    // taken from each other before either is a float.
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
    output.position = mul(globals.view_projection, drawn_at(world));
    // The frame before, the far form and the curve are taken as they are
    // now: from step to step of the camera they change by far less than a
    // pixel.
    output.before = mul(globals.view_projection_before,
                        drawn_at(mul(instance.before, float4(own, 1.0)) + float4(offset, 0.0)));
    // Good while a shape is scaled the same amount on every axis.
    output.normal = mul(instance.model, float4(own_normal, 0.0)).xyz;
    output.color = float4(instance.color.rgb * own_color, input.color.a);
    output.world = world.xyz;
    output.beyond = dot(globals.beyond.xyz, world.xyz) + globals.beyond.w;
    output.shown = instance.color.a;
    return output;
}

float4 shade(float3 normal, float3 color, float3 world)
{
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
    // Light from the sky above and, weaker, bounced from the ground below.
    float sky = lerp(0.10, 0.34, (facing.y * 0.5) + 0.5);
    float3 lit = color * (sky + (sun * 0.72));
    if (globals.distance.z > 0.0)
    {
        float left = exp(-distance(world, globals.eye.xyz) / globals.distance.z);
        lit = lerp(globals.background.rgb, lit, left);
    }
    return float4(lit, 1.0);
}

// The order in which the pixels of each square of four by four are left
// out of something drawn less than whole, so that those left out are
// scattered evenly however many there are.
static const float kScatter[16] = {
    0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0,
};

// Whether a pixel is left out of something of which `shown` is drawn.
bool left_out(float2 pixel, float shown)
{
    if (shown >= 1.0)
    {
        return false;
    }
    uint2 at = uint2(pixel) % 4u;
    return (kScatter[(at.y * 4u) + at.x] + 0.5) / 16.0 >= shown;
}

// What the world's fragment shaders write: the light, and how far what the
// pixel shows moved, as a share of the picture each way, from where it is
// now, without the jitter, to where it was.
struct Drawn
{
    float4 color : SV_Target0;
    float2 moved : SV_Target1;
};

Drawn drawn(float4 color, VertexOutput input)
{
    Drawn result;
    result.color = color;
    float2 now = ((input.position.xy * globals.jitter.zw) - 1.0) - globals.jitter.xy;
    result.moved = input.before.w > 1.0e-6 ? ((input.before.xy / input.before.w) - now) * 0.5
                                           : float2(0.0, 0.0);
    return result;
}

// How much darker the dark squares of a checkerboard are.
static const float kCheckerDark = 0.84;

// The colour of what a fragment shows, before it is lit: a checkered top
// is darker on every other square metre of the world, counted from where
// the view is measured from, which is whole metres.
float3 surface(VertexOutput input)
{
    if (input.color.a < 0.5)
    {
        return input.color.rgb;
    }
    const int2 metre = int2(floor(input.world.xz)) + globals.origin.xz;
    return ((metre.x + metre.y) & 1) != 0 ? input.color.rgb * kCheckerDark : input.color.rgb;
}

[shader("fragment")]
Drawn fragment_main(VertexOutput input)
{
    if (left_out(input.position.xy, input.shown))
    {
        discard;
    }
    return drawn(shade(input.normal, surface(input), input.world), input);
}

// A doorway: what is seen through it, at the same pixel, and how that
// moved.
[shader("fragment")]
Drawn fragment_window(VertexOutput input)
{
    if (left_out(input.position.xy, input.shown))
    {
        discard;
    }
    const int3 pixel = int3(int2(input.position.xy), 0);
    if (any(pixel.xy < globals.window.xy) || any(pixel.xy >= globals.window.zw))
    {
        return drawn(float4(globals.background.rgb, 1.0), input);
    }
    Drawn result;
    result.color = through.Load(pixel);
    result.moved = through_moved.Load(pixel);
    return result;
}
