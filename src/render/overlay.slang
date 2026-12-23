// Draws the interface: rectangles, and glyphs from distance fields, in the order of the quads.
// See Quad in scene.h. Each quad is an instance of six vertices.

// These match the renderer and the text module.
static const uint kMostPages = 8;
static const float kPageTexels = 2048.0;
// The value of a field on the outline, and its steps per texel of distance: see text/field.h.
static const float kOnEdge = 192.0;
static const float kStepsPerTexel = 16.0;

struct Quad
{
    // Left, top, right and bottom, in pixels.
    float4 box;
    // The glyph's corners on its page, in texels.
    float4 field;
    // Linear, and not multiplied by alpha.
    float4 color;
    // 0 for a rectangle, 1 for a glyph.
    uint kind;
    uint page;
    // Pixels to move a glyph's edge out by, and to widen its fade by.
    float weight;
    float softness;
};

struct Picture
{
    float2 size; // in pixels
    float2 unused;
};

[[vk::binding(0, 0)]] StructuredBuffer<Quad> quads;
[[vk::binding(1, 0)]] SamplerState between_texels;
[[vk::binding(2, 0)]] Texture2D<float> pages[kMostPages];
[[vk::push_constant]] ConstantBuffer<Picture> picture;

struct Corner
{
    float4 position : SV_Position;
    float2 field : TEXCOORD0;
    nointerpolation uint quad : TEXCOORD1;
};

[[shader("vertex")]]
Corner vertex_overlay(uint corner : SV_VertexID, uint quad : SV_InstanceID)
{
    // Two triangles.
    static const float2 kCorners[6] = {
        float2(0.0, 0.0), float2(1.0, 0.0), float2(0.0, 1.0),
        float2(0.0, 1.0), float2(1.0, 0.0), float2(1.0, 1.0),
    };
    const Quad q = quads[quad];
    const float2 along = kCorners[corner];
    const float2 at = lerp(q.box.xy, q.box.zw, along);
    Corner output;
    output.position = float4((at / picture.size) * 2.0 - 1.0, 0.0, 1.0);
    output.field = lerp(q.field.xy, q.field.zw, along) / kPageTexels;
    output.quad = quad;
    return output;
}

float encode_srgb(float linear)
{
    return linear <= 0.0031308 ? linear * 12.92 : (1.055 * pow(linear, 1.0 / 2.4)) - 0.055;
}

float decode_srgb(float encoded)
{
    return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4);
}

// Makes text look as heavy as if it were blended in sRGB, as fonts expect. See "Text" in
// docs/render.md.
float adjust_coverage(float covered, float text)
{
    const float under = 1.0 - text;
    if (abs(text - under) < 0.02)
    {
        return covered;
    }
    const float seen = decode_srgb(lerp(encode_srgb(under), encode_srgb(text), covered));
    return saturate((seen - under) / (text - under));
}

[[shader("fragment")]]
float4 fragment_overlay(Corner input) : SV_Target
{
    const Quad q = quads[input.quad];
    // Texels per pixel. Derivatives have to be taken before any branch.
    const float2 span = float2(length(ddx(input.field)), length(ddy(input.field))) * kPageTexels;
    const float texels = max(0.5 * (span.x + span.y), 1.0e-4);
    if (q.kind == 0)
    {
        return q.color;
    }
    const float value = pages[NonUniformResourceIndex(q.page)].Sample(between_texels, input.field);
    const float distance = ((value * 255.0) - kOnEdge) / kStepsPerTexel;
    const float covered = saturate((((distance / texels) + q.weight) / (1.0 + q.softness)) + 0.5);
    if (q.softness > 0.0)
    {
        // Smooth, so that shadows and glows have no hard edges.
        return float4(q.color.rgb, q.color.a * smoothstep(0.0, 1.0, covered));
    }
    const float brightness = dot(q.color.rgb, float3(0.2126, 0.7152, 0.0722));
    return float4(q.color.rgb, q.color.a * adjust_coverage(covered, brightness));
}
