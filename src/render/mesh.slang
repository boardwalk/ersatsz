// Draws every mesh: the mesh's own colours times one colour for each instance,
// lit by one sun and the sky.
//
// Nothing is bound for each draw. A frame binds one set holding every
// instance's data, and a draw says where its instances start.
//
// A view can be cut into: see Cut in scene.h. The world is then drawn by a
// fragment shader that works out, for the line of sight through each
// fragment, how far away the line enters the place being looked into, and
// keeps the fragment only if it is further away than that.

// The most boxes a cut's place can be made of; the same as the renderer's.
static const int kMaxCutBoxes = 16;

struct Globals
{
    float4x4 view_projection;
    float4 light_direction; // xyz: the way the light travels; w: 1 to colour by position
    float4 eye;             // xyz: where the camera is; w: how many boxes follow
    // x: the radius of the planet the world curves like, or 0 for flat; y:
    // how far from the camera the curve starts; z: how far off haze has
    // taken all but a third of a thing's colour, or 0 for none.
    float4 distance;
    float4 background;      // rgb: what shows where there is nothing
    // The boxes of the place a view is cut into, each a hair smaller than it
    // is. So the walls of the place itself, which lie right in the sides of
    // the boxes, and whatever lies flat against them, are plainly short of
    // where a line of sight enters, from whatever angle.
    float4 cut_low[kMaxCutBoxes];
    float4 cut_high[kMaxCutBoxes];
    // Or, if xyz is not nothing, the place is beyond a plane instead: where
    // the dot product of a point with xyz is at least w.
    float4 beyond;
};

struct Instance
{
    float4x4 model;
    float4 color;
    // How the mesh turns into its far form, see FarForm in scene.h: xy,
    // where round, east and south; z, from how far; w, by how far, or 0 for
    // a mesh that does not.
    float4 far_form;
    // x: how far a whole share of a corner's far shift is. y: how much of
    // it is drawn; see Instance in scene.h.
    float4 far_shift;
};

struct Draw
{
    uint first_instance;
    // 1 to draw in the instance's colour alone, unlit. 2 for the same even
    // in a picture that is coloured by position. 3 for the background's
    // colour. 4 for the dark of a triangle's edge.
    float flat;
};

static const float kPositionWave = 8.0;
// A line of sight that never enters the place has an entry this far away.
static const float kNoEntry = 1.0e30;

[[vk::binding(0, 0)]] ConstantBuffer<Globals> globals;
[[vk::binding(1, 0)]] StructuredBuffer<Instance> instances;
[[vk::push_constant]] ConstantBuffer<Draw> draw;
// What is seen through doorways: a picture the size of this one.
[[vk::binding(2, 0)]] Texture2D<float4> through;

struct VertexInput
{
    float3 position : POSITION;
    // The fourth part of each way up is how far east, and how far south,
    // the corner is in its far form, as a share of the instance's shift.
    float4 normal : NORMAL;
    float3 color : COLOR;
    float far_height : FARHEIGHT;
    float4 far_normal : FARNORMAL;
    float3 far_color : FARCOLOR;
    uint instance : SV_InstanceID;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float3 normal;
    float3 color;
    float3 world;
    nointerpolation float shown;
};

[shader("vertex")]
VertexOutput vertex_main(VertexInput input)
{
    Instance instance = instances[draw.first_instance + input.instance];
    // A mesh with a far form turns into it with distance: this is the one
    // thing that has to be done for each corner on each frame, because how
    // far off a corner is changes with every step the camera takes.
    float3 own = input.position;
    float3 own_normal = input.normal.xyz;
    float3 own_color = input.color;
    if (instance.far_form.w > 0.0)
    {
        float2 off = abs(mul(instance.model, float4(own, 1.0)).xz - instance.far_form.xy);
        float far = saturate((max(off.x, off.y) - instance.far_form.z) /
                             (instance.far_form.w - instance.far_form.z));
        own.y = lerp(own.y, input.far_height, far);
        own.xz += float2(input.normal.w, input.far_normal.w) * (instance.far_shift.x * far);
        own_normal = lerp(own_normal, input.far_normal.xyz, far);
        own_color = lerp(own_color, input.far_color, far);
    }
    float4 world = mul(instance.model, float4(own, 1.0));

    // The curve of the world is in the picture only: everything is where it
    // is, and is drawn lower the further from the camera it is.
    float4 drawn = world;
    if (globals.distance.x > 0.0)
    {
        float out = max(distance(world.xz, globals.eye.xz) - globals.distance.y, 0.0);
        drawn.y -= (out * out) / (2.0 * globals.distance.x);
    }

    VertexOutput output;
    output.position = mul(globals.view_projection, drawn);
    // Good while a shape is scaled the same amount on every axis.
    output.normal = mul(instance.model, float4(own_normal, 0.0)).xyz;
    output.color = instance.color.rgb * own_color;
    output.world = world.xyz;
    output.shown = instance.far_shift.y;
    return output;
}

// The same, for the world in a view that is cut into.
struct CutVertex
{
    float4 position : SV_Position;
    float3 normal;
    float3 color;
    float3 world;
    nointerpolation float shown;
};

[shader("vertex")]
CutVertex vertex_cut(VertexInput input)
{
    VertexOutput as_usual = vertex_main(input);
    CutVertex output;
    output.position = as_usual.position;
    output.normal = as_usual.normal;
    output.color = as_usual.color;
    output.world = as_usual.world;
    output.shown = as_usual.shown;
    return output;
}

float4 shade(float3 normal, float3 color, float3 world)
{
    if (draw.flat > 3.5)
    {
        return float4(0.01, 0.012, 0.016, 1.0);
    }
    if (draw.flat > 2.5)
    {
        return float4(globals.background.rgb, 1.0);
    }
    if (draw.flat > 1.5)
    {
        return float4(color, 1.0);
    }
    if (globals.light_direction.w > 0.5)
    {
        return float4(abs((frac(world / kPositionWave) * 2.0) - 1.0), 1.0);
    }
    if (draw.flat > 0.5)
    {
        return float4(color, 1.0);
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

[shader("fragment")]
float4 fragment_main(VertexOutput input) : SV_Target
{
    if (left_out(input.position.xy, input.shown))
    {
        discard;
    }
    return shade(input.normal, input.color, input.world);
}



// How far along the line of sight from the camera through `place` the line
// first enters the place being looked into, in the scene's units, or
// kNoEntry if it never does.
float entry(float3 place)
{
    float3 from = globals.eye.xyz;
    float3 along = normalize(place - from);
    // Stops a line that runs exactly along a side from dividing by zero.
    float3 safe = float3(abs(along.x) < 1.0e-8 ? 1.0e-8 : along.x,
                         abs(along.y) < 1.0e-8 ? 1.0e-8 : along.y,
                         abs(along.z) < 1.0e-8 ? 1.0e-8 : along.z);
    if (any(globals.beyond.xyz != 0.0))
    {
        // How far short of the plane the camera is, and how fast the line
        // closes on it.
        float short_of = globals.beyond.w - dot(globals.beyond.xyz, from);
        float closing = dot(globals.beyond.xyz, along);
        if (short_of <= 0.0)
        {
            return 0.0;
        }
        return closing > 0.0 ? short_of / closing : kNoEntry;
    }
    float first = kNoEntry;
    int boxes = min(int(globals.eye.w), kMaxCutBoxes);
    for (int i = 0; i < boxes; ++i)
    {
        float3 a = (globals.cut_low[i].xyz - from) / safe;
        float3 b = (globals.cut_high[i].xyz - from) / safe;
        float3 nearer = min(a, b);
        float3 further = max(a, b);
        float enters = max(max(nearer.x, nearer.y), max(nearer.z, 0.0));
        float leaves = min(min(further.x, further.y), further.z);
        if (leaves > enters)
        {
            first = min(first, enters);
        }
    }
    return first;
}

// How much further away a place is than where its line of sight enters the
// place being looked into: more than nothing if it is beyond there.
float beyond(float3 place)
{
    return distance(place, globals.eye.xyz) - entry(place);
}

// How many points of each pixel are drawn; the same as the renderer's.
static const int kSamples = 4;
// Where in a pixel those points are, from the middle of it, as Vulkan lays
// them down. A graphics card that puts them elsewhere still gets every
// fragment in a pixel cut at the same places as every other, which is what
// matters; only the smoothing of the cut's edge would be a little off.
static const float2 kPoints[kSamples] = {
    float2(-0.125, -0.375),
    float2(0.375, -0.125),
    float2(-0.375, 0.125),
    float2(0.125, 0.375),
};

struct Kept
{
    float4 color : SV_Target;
    // Which of the pixel's drawn points the fragment is kept at.
    uint points : SV_Coverage;
};

// The world in a view that is cut into: kept only where it is beyond the
// place where its line of sight enters.
[shader("fragment")]
Kept fragment_cut(CutVertex input)
{
    // Most fragments are well clear of the cut, one way or the other, and
    // the middle of the pixel answers for all of it. Where the cut runs
    // through the pixel, each drawn point is looked at on its own. So the
    // edge the cut makes is as smooth as the edge of a triangle, and the
    // front and the back of a solid thing are cut at the very same points,
    // which counting them depends on.
    //
    // Where the triangle is at a point of the pixel is worked out, not
    // asked for. A fragment's position carries one over how far away it is,
    // and across a flat triangle both that and the place divided by how far
    // away it is change evenly over the screen. So both are known exactly
    // anywhere in the pixel from how they change from pixel to pixel, even
    // where the middle of the pixel is off the triangle's edge.
    float near = input.position.w;
    float3 scaled = input.world * near;
    float2 near_slope = float2(ddx(near), ddy(near));
    float3 scaled_across = ddx(scaled);
    float3 scaled_down = ddy(scaled);
    float clear = beyond(input.world);
    float changes = fwidth(clear);
    // Left out only once every pixel round about has worked out how what
    // it needs changes from pixel to pixel.
    if (left_out(input.position.xy, input.shown))
    {
        discard;
    }

    Kept kept;
    kept.points = 0;
    if (abs(clear) > 2.0 * changes)
    {
        if (clear <= 0.0)
        {
            discard;
        }
        kept.points = (1u << uint(kSamples)) - 1u;
    }
    else
    {
        for (int i = 0; i < kSamples; ++i)
        {
            float2 at = kPoints[i];
            float3 place = (scaled + (scaled_across * at.x) + (scaled_down * at.y)) /
                           (near + dot(near_slope, at));
            if (beyond(place) > 0.0)
            {
                kept.points |= 1u << uint(i);
            }
        }
        if (kept.points == 0)
        {
            discard;
        }
    }
    kept.color = shade(input.normal, input.color, input.world);
    return kept;
}

// A doorway: what is seen through it, at the same pixel. In a view that is
// cut into, it is cut like the world, though only as the middle of each
// pixel has it.
[shader("fragment")]
float4 fragment_window(VertexOutput input) : SV_Target
{
    if (left_out(input.position.xy, input.shown) ||
        ((globals.eye.w > 0.5 || any(globals.beyond.xyz != 0.0)) && beyond(input.world) <= 0.0))
    {
        discard;
    }
    return through.Load(int3(int2(input.position.xy), 0));
}
