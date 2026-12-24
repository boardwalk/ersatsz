// Makes the lists of draws for each view and group of instances, from the instances the
// renderer keeps. An instance is left out if its box is outside the camera's view. See
// "Culling" in docs/render.md.

// These match the renderer.
static const uint kGroups = 5;
static const uint kViews = 8;
static const uint kLists = kGroups * kViews;
static const uint kWide = 64;
// A draw is Vulkan's five words, then the slot of its instance.
static const uint kCommandWords = 6;
static const uint kMaxRings = 12;

struct View
{
    // The four sides of the camera's view, and the plane of a doorway. A point is inside if
    // dot(xyz, point) + w is at least 0.
    float4 planes[5];
    // xyz: the view's origin, in whole metres.
    int4 origin;
    // xyz: the camera; w: the radius of the curved world, or 0 for flat.
    float4 eye;
    // x: the distance from the camera at which the curve starts.
    float4 curve;
    // For each ring, the longest sideways shift of a corner's far form.
    float4 shifts[kMaxRings / 4];
};

struct Params
{
    // x: the number of slots; y: the number of workgroups.
    uint4 sizes;
    // For each view, its bit in an instance's views, or 0 if it is not drawn.
    uint4 seen[kViews / 4];
    // For each list, its start among the draws, and its size.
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
struct Mesh
{
    // x: its first index; y: the number of indices; z: its first vertex.
    uint4 where;
    // A box around both forms.
    float4 low;
    float4 high;
};

[[vk::binding(2, 0)]] StructuredBuffer<Mesh> meshes;
[[vk::binding(3, 0)]] RWStructuredBuffer<uint> draws;
// The number of draws in each list, then of triangles. Then for each workgroup its count for
// each list, which `scan` replaces with where its part starts.
[[vk::binding(4, 0)]] RWStructuredBuffer<uint> work;
static const uint kTallies = 2 * kLists;

// Metres outside the view that still count as inside.
static const float kMargin = 0.1;

uint get_word(uint4 words[kLists / 4], uint i)
{
    return words[i / 4][i % 4];
}

bool is_in_sight(uint view, Instance instance, Mesh mesh)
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
    // The box is turned with the instance, and a new box is put around it.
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

uint find_views(uint slot, out uint group)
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
            is_in_sight(view, instance, mesh))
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
    uint lists = find_views(slot.x, group);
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

// One workgroup, with a list for each thread.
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
    work[list] = min(so_far, get_word(params.room, list));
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
    uint lists = find_views(slot.x, group);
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
        // The draws from earlier threads of this workgroup come first.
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
        if (index >= get_word(params.room, list))
        {
            continue;
        }
        uint draw = (get_word(params.first, list) + index) * kCommandWords;
        draws[draw] = mesh.y;
        draws[draw + 1] = 1;
        draws[draw + 2] = mesh.x;
        draws[draw + 3] = mesh.z;
        draws[draw + 4] = 0;
        draws[draw + 5] = slot.x;
        InterlockedAdd(work[kLists + list], mesh.y / 3);
    }
}
