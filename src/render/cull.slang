// Makes each view's lists of what to draw, from the instances the renderer
// keeps: for each view, and each group of instances, an indexed indirect
// draw for each instance of that group that the view draws, in the order of
// their slots, so that the same instances are drawn in the same order from
// frame to frame.
//
// In three passes over the slots, each a workgroup of kWide at a time:
// `count` counts how many of each list each workgroup has, `scan` works out
// from those where each workgroup's part of each list starts, and `write`
// writes them there. A list's draws are counted in the first words of the
// work buffer, which the draws read their counts from.

// The same as the renderer's.
static const uint kGroups = 6;
static const uint kViews = 8;
static const uint kLists = kGroups * kViews;
static const uint kWide = 64;
// A draw: Vulkan's five words, then the slot of the instance it draws.
static const uint kCommandWords = 6;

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
// Each mesh: where its indices start, how many there are, and where its
// vertices start.
[[vk::binding(2, 0)]] StructuredBuffer<uint4> meshes;
[[vk::binding(3, 0)]] RWStructuredBuffer<uint> draws;
// How many draws each list has; then, for each workgroup, how many of each
// list it has, and later where its part of each starts.
[[vk::binding(4, 0)]] RWStructuredBuffer<uint> work;

uint at(uint4 words[kLists / 4], uint i)
{
    return words[i / 4][i % 4];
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
    if (instance.what.z == 0 || group >= kGroups || meshes[instance.what.x].y == 0)
    {
        return 0;
    }
    uint lists = 0;
    for (uint view = 0; view < kViews; ++view)
    {
        if ((instance.what.z & params.seen[view / 4][view % 4]) != 0)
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
        work[kLists + (workgroup.x * kLists) + own.x] = tally[own.x];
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
        uint here = kLists + (workgroup * kLists) + list;
        uint counted = work[here];
        work[here] = so_far;
        so_far += counted;
    }
    work[list] = min(so_far, at(params.room, list));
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
    uint4 mesh = meshes[instances[slot.x].what.x];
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
        uint index = work[kLists + (workgroup.x * kLists) + list] + before;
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
    }
}
