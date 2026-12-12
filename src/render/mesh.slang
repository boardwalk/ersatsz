// Draws every mesh: the mesh's own colours times one colour for each instance,
// lit by one sun and the sky.
//
// Nothing is bound for each draw. A frame binds one set holding every
// instance's data, and a draw says only where its instances start.

struct Globals
{
    float4x4 view_projection;
    float4 light_direction; // the way the light travels
};

struct Instance
{
    float4x4 model;
    float4 color;
};

struct Draw
{
    uint first_instance;
};

[[vk::binding(0, 0)]] ConstantBuffer<Globals> globals;
[[vk::binding(1, 0)]] StructuredBuffer<Instance> instances;
[[vk::push_constant]] ConstantBuffer<Draw> draw;

struct VertexInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float3 color : COLOR;
    uint instance : SV_InstanceID;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float3 normal;
    float3 color;
};

[shader("vertex")]
VertexOutput vertex_main(VertexInput input)
{
    Instance instance = instances[draw.first_instance + input.instance];
    float4 world = mul(instance.model, float4(input.position, 1.0));

    VertexOutput output;
    output.position = mul(globals.view_projection, world);
    // Good while a shape is scaled the same amount on every axis.
    output.normal = mul(instance.model, float4(input.normal, 0.0)).xyz;
    output.color = instance.color.rgb * input.color;
    return output;
}

[shader("fragment")]
float4 fragment_main(VertexOutput input) : SV_Target
{
    float3 normal = normalize(input.normal);
    float sun = max(dot(normal, -normalize(globals.light_direction.xyz)), 0.0);
    // Light from the sky above and, weaker, bounced from the ground below.
    float sky = lerp(0.10, 0.34, (normal.y * 0.5) + 0.5);
    return float4(input.color * (sky + (sun * 0.72)), 1.0);
}
