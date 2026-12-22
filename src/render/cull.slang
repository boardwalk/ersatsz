// Makes each view's lists of what to draw, from the instances the renderer
// keeps: for each view, and each group of instances, an indexed indirect
// draw for each instance of that group that the view draws and that may be
// in sight of its camera, in the order of their slots, so that the same
// instances are drawn in the same order from frame to frame.
//
// May be in sight: its mesh's box, moved as the instance is, wider by as
// far as the ground's far form moves a corner sideways and lower by as far
// as the world's curve takes its furthest side down, is not wholly outside
// any side of what the camera sees, nor of the plane that a view seen
// through a doorway keeps what is beyond. Those four sides meet at the
// camera, so nothing behind it is drawn. Nothing is left out for being
// nearer than the nearest it sees, or further than the furthest: the
// furthest is far, and drawing finds the few nearer than the nearest.
//
// In three passes over the slots, each a workgroup of kWide at a time:
// `count` counts how many of each list each workgroup has, `scan` works out
// from those where each workgroup's part of each list starts, and `write`
// writes them there. A list's draws are counted in the first words of the
// work buffer, which the draws read their counts from.

// The same as the renderer's.
static const uint kGroups = 3;
static const uint kViews = 8;
static const uint kLists = kGroups * kViews;
static const uint kWide = 64;
// A draw: Vulkan's five words, then the slot of the instance it draws.
static const uint kCommandWords = 6;
static const uint kMostRings = 12;

// What each view is culled by.
struct View
{
    // The sides of what the camera sees, and a plane that what it sees is
    // beyond: a point is on the inside of one where the dot product of it
    // with xyz, plus w, is not less than nothing. xyz is of length one, so
    // that is in metres.
    float4 planes[5];
    // xyz: where the view is measured from, in whole metres.
    int4 origin;
    // xyz: where the camera is; w: the radius of the planet the world curves
    // like, or 0 for flat.
    float4 eye;
    // x: how far from the camera the curve starts.
    float4 curve;
    // How far a whole share of a corner's far shift is, for each ring.
    float4 shifts[kMostRings / 4];
};

struct Params
{
    // x: how many slots there are to look at; y: how many workgroups that is.
    uint4 sizes;
    // For each view, the bit of an instance's views that has it drawn there,
    // or nothing for a view that is not drawn.
    uint4 seen[kViews / 4];
    // For each list, by view and then group: where it starts among the
    // draws, and how many there is room for.
    uint4 first[kLists / 4];
    uint4 room[kLists / 4];
    View views[kViews];
};

// As in mesh.slang.
struct Instance
{
    float4x4 model;
    float4x4 before;
    int4 at;
    float4 color;
    // x: its mesh; y: its group; z: the views it is drawn in.
    uint4 what;
};

[[vk::binding(0, 0)]] ConstantBuffer<Params> params;
[[vk::binding(1, 0)]] StructuredBuffer<Instance> instances;
// A mesh: where its indices start, how many there are, and where its
// vertices start; and the box it is all in, both its forms, from its own
// corner.
struct Mesh
{
    uint4 where;
    float4 low;
    float4 high;
};

[[vk::binding(2, 0)]] StructuredBuffer<Mesh> meshes;
[[vk::binding(3, 0)]] RWStructuredBuffer<uint> draws;
// How many draws each list has, and how many triangles; then, for each
// workgroup, how many of each list it has, and later where its part of each
// starts.
[[vk::binding(4, 0)]] RWStructuredBuffer<uint> work;
static const uint kTallies = 2 * kLists;

// Whatever is within this many metres of being in sight is taken to be.
static const float kMargin = 0.1;

uint at(uint4 words[kLists / 4], uint i)
{
    return words[i / 4][i % 4];
}

// Whether the camera of `view` may see `instance` of `mesh`.
bool in_sight(uint view, Instance instance, Mesh mesh)
{
    View seen = params.views[view];
    float3 low = mesh.low.xyz;
    float3 high = mesh.high.xyz;
    if (instance.at.w >= 0)
    {
        uint ring = uint(instance.at.w);
        float shift = seen.shifts[ring / 4][ring % 4];
        low.xz -= shift;
        high.xz += shift;
    }
    // The box's corners where the view has them, and a box square to the
    // view round those.
    float3 offset = float3(instance.at.xyz - seen.origin.xyz);
    float3 least = float3(1.0e30, 1.0e30, 1.0e30);
    float3 most = float3(-1.0e30, -1.0e30, -1.0e30);
    for (uint corner = 0; corner < 8; ++corner)
    {
        float3 own = float3((corner & 1) != 0 ? high.x : low.x, (corner & 2) != 0 ? high.y : low.y,
                            (corner & 4) != 0 ? high.z : low.z);
        float3 there = mul(instance.model, float4(own, 1.0)).xyz + offset;
        least = min(least, there);
        most = max(most, there);
    }
    if (seen.eye.w > 0.0)
    {
        float2 away = max(abs(least.xz - seen.eye.xz), abs(most.xz - seen.eye.xz));
        float out = max(length(away) - seen.curve.x, 0.0);
        least.y -= (out * out) / (2.0 * seen.eye.w);
    }
    for (uint side = 0; side < 5; ++side)
    {
        float4 plane = seen.planes[side];
        float3 furthest = float3(plane.x >= 0.0 ? most.x : least.x, plane.y >= 0.0 ? most.y : least.y,
                                 plane.z >= 0.0 ? most.z : least.z);
        if (dot(plane.xyz, furthest) + plane.w < -kMargin)
        {
            return false;
        }
    }
    return true;
}

// The views, as bits, whose lists the instance in `slot` is in, and its
// group.
uint lists_of(uint slot, out uint group)
{
    group = 0;
    if (slot >= params.sizes.x)
    {
        return 0;
    }
    Instance instance = instances[slot];
    group = instance.what.y;
    if (instance.what.z == 0 || group >= kGroups)
    {
        return 0;
    }
    Mesh mesh = meshes[instance.what.x];
    if (mesh.where.y == 0)
    {
        return 0;
    }
    uint lists = 0;
    for (uint view = 0; view < kViews; ++view)
    {
        if ((instance.what.z & params.seen[view / 4][view % 4]) != 0 &&
            in_sight(view, instance, mesh))
        {
            lists |= 1u << view;
        }
    }
    return lists;
}

groupshared uint tally[kLists];

[shader("compute")]
[numthreads(kWide, 1, 1)]
void count(uint3 slot : SV_DispatchThreadID, uint3 own : SV_GroupThreadID,
           uint3 workgroup : SV_GroupID)
{
    if (own.x < kLists)
    {
        tally[own.x] = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    uint group;
    uint lists = lists_of(slot.x, group);
    for (uint view = 0; view < kViews; ++view)
    {
        if ((lists & (1u << view)) != 0)
        {
            InterlockedAdd(tally[(view * kGroups) + group], 1);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (own.x < kLists)
    {
        work[kTallies + (workgroup.x * kLists) + own.x] = tally[own.x];
    }
}

// One workgroup, a list to a thread.
[shader("compute")]
[numthreads(kWide, 1, 1)]
void scan(uint3 own : SV_GroupThreadID)
{
    uint list = own.x;
    if (list >= kLists)
    {
        return;
    }
    uint so_far = 0;
    for (uint workgroup = 0; workgroup < params.sizes.y; ++workgroup)
    {
        uint here = kTallies + (workgroup * kLists) + list;
        uint counted = work[here];
        work[here] = so_far;
        so_far += counted;
    }
    work[list] = min(so_far, at(params.room, list));
    work[kLists + list] = 0;
}

groupshared uint member[kWide];
groupshared uint grouped[kWide];

[shader("compute")]
[numthreads(kWide, 1, 1)]
void write(uint3 slot : SV_DispatchThreadID, uint3 own : SV_GroupThreadID,
           uint3 workgroup : SV_GroupID)
{
    uint group;
    uint lists = lists_of(slot.x, group);
    member[own.x] = lists;
    grouped[own.x] = group;
    GroupMemoryBarrierWithGroupSync();
    if (lists == 0)
    {
        return;
    }
    uint4 mesh = meshes[instances[slot.x].what.x].where;
    for (uint view = 0; view < kViews; ++view)
    {
        if ((lists & (1u << view)) == 0)
        {
            continue;
        }
        // After as many of the list as come before it in the workgroup.
        uint before = 0;
        for (uint other = 0; other < own.x; ++other)
        {
            if (grouped[other] == group && (member[other] & (1u << view)) != 0)
            {
                ++before;
            }
        }
        uint list = (view * kGroups) + group;
        uint index = work[kTallies + (workgroup.x * kLists) + list] + before;
        if (index >= at(params.room, list))
        {
            continue;
        }
        uint draw = (at(params.first, list) + index) * kCommandWords;
        draws[draw] = mesh.y;
        draws[draw + 1] = 1;
        draws[draw + 2] = mesh.x;
        draws[draw + 3] = mesh.z;
        draws[draw + 4] = 0;
        draws[draw + 5] = slot.x;
        InterlockedAdd(work[kLists + list], mesh.y / 3);
    }
}
