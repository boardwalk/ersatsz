// Draws what goes flat over the finished picture of the world, each quad
// over those before it: rectangles in one colour, and glyphs of text from
// their distance fields. See Quad in scene.h.
//
// A frame binds one set holding its quads and the pages of fields; each quad
// is drawn as an instance of six corners, which the vertex shader makes.
//
// Like everything drawn, the quads are blended in linear light. Text is
// thinned and thickened a little by its colour so that it looks as heavy as
// text blended the usual way does, which fonts are made to look right with:
// see as_usual. A soft glyph, such as a shadow or a glow, is not: it is drawn
// as it is.

// The same as the renderer's and the text module's.
static const uint kMostPages = 8;
static const float kPageTexels = 2048.0;
// How a field keeps a distance (text/field.h): the outline at this value of
// the byte's 0 to 255, each texel of distance this many steps.
static const float kOnEdge = 192.0;
static const float kStepsPerTexel = 16.0;

struct Quad
{
    // Left, top, right and bottom, in pixels from the picture's top left.
    float4 box;
    // A glyph's field: its corners on its page, in texels.
    float4 field;
    // Linear, and how much it covers, not multiplied in.
    float4 color;
    // 0 for a rectangle in its colour; 1 for a glyph.
    uint kind;
    uint page;
    // A glyph's edge moved out this many pixels, and how many more pixels
    // than one it fades over.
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
    // Two triangles: top left, top right, bottom left; then bottom left, top
    // right, bottom right.
    static const float2 kCorners[6] = {
        float2(0.0, 0.0), float2(1.0, 0.0), float2(0.0, 1.0),
        float2(0.0, 1.0), float2(1.0, 0.0), float2(1.0, 1.0),
    };
    const Quad q = quads[quad];
    const float2 along = kCorners[corner];
    const float2 at = lerp(q.box.xy, q.box.zw, along);
    Corner output;
    // Vulkan's screen runs from -1 at the top to 1 at the bottom, as pixels do.
    output.position = float4((at / picture.size) * 2.0 - 1.0, 0.0, 1.0);
    output.field = lerp(q.field.xy, q.field.zw, along) / kPageTexels;
    output.quad = quad;
    return output;
}

float encoded(float linear)
{
    return linear <= 0.0031308 ? linear * 12.92 : (1.055 * pow(linear, 1.0 / 2.4)) - 0.055;
}

float decoded(float encoded)
{
    return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4);
}

// How much of a pixel text of brightness `text` covers, in linear light, so
// that it looks as text covering `covered` of it would blended the usual way,
// in gamma-encoded values, which is what fonts are made to look right with.
// Blended in linear light, light text on dark comes out heavier than that,
// and dark text on light thinner. The text is taken to be on a background
// as far from it in brightness as can be, which is where the difference
// shows: a line of text on its own colour shows no edge to weigh.
float as_usual(float covered, float text)
{
    const float under = 1.0 - text;
    if (abs(text - under) < 0.02)
    {
        return covered;
    }
    const float seen = decoded(lerp(encoded(under), encoded(text), covered));
    return saturate((seen - under) / (text - under));
}

[[shader("fragment")]]
float4 fragment_overlay(Corner input) : SV_Target
{
    const Quad q = quads[input.quad];
    // How many texels of the field a pixel spans, from how far apart
    // neighbouring pixels read it, so that a glyph's edge is one pixel soft at
    // any size it is drawn at. Worked out before anything is decided, so that
    // every pixel works it out.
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
        // Eased in and out, so that a shadow or a glow has no hard line
        // where it starts or ends.
        return float4(q.color.rgb, q.color.a * smoothstep(0.0, 1.0, covered));
    }
    const float brightness = dot(q.color.rgb, float3(0.2126, 0.7152, 0.0722));
    return float4(q.color.rgb, q.color.a * as_usual(covered, brightness));
}
