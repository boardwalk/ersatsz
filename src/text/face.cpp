#include "text/face.h"

#include <stb_truetype.h>

#include <cstddef>
#include <utility>

namespace text {

namespace {

// Enough for errors far smaller than a texel.
constexpr int kQuadraticSegments = 12;
constexpr int kCubicSegments = 16;

} // namespace

struct Face::Font {
    stbtt_fontinfo info{};
    float units_per_em = 1.0F;
};

Face::Face(std::unique_ptr<Font> font) : font_(std::move(font)) {}
Face::~Face() = default;

std::unique_ptr<Face> Face::read(std::span<const std::uint8_t> file) {
    auto font = std::make_unique<Font>();
    const int offset = stbtt_GetFontOffsetForIndex(file.data(), 0);
    if (offset < 0 || stbtt_InitFont(&font->info, file.data(), offset) == 0) {
        return nullptr;
    }
    font->units_per_em = 1.0F / stbtt_ScaleForMappingEmToPixels(&font->info, 1.0F);
    return std::unique_ptr<Face>(new Face(std::move(font)));
}

std::uint32_t Face::find_glyph(char32_t character) const {
    return static_cast<std::uint32_t>(
        stbtt_FindGlyphIndex(&font_->info, static_cast<int>(character)));
}

float Face::get_advance(std::uint32_t glyph) const {
    int advance = 0;
    int bearing = 0;
    stbtt_GetGlyphHMetrics(&font_->info, static_cast<int>(glyph), &advance, &bearing);
    return static_cast<float>(advance) / font_->units_per_em;
}

float Face::get_kerning(std::uint32_t left, std::uint32_t right) const {
    return static_cast<float>(stbtt_GetGlyphKernAdvance(&font_->info, static_cast<int>(left),
                                                        static_cast<int>(right))) /
           font_->units_per_em;
}

float Face::get_ascent() const {
    int ascent = 0;
    int descent = 0;
    int gap = 0;
    stbtt_GetFontVMetrics(&font_->info, &ascent, &descent, &gap);
    return static_cast<float>(ascent) / font_->units_per_em;
}

float Face::get_descent() const {
    int ascent = 0;
    int descent = 0;
    int gap = 0;
    stbtt_GetFontVMetrics(&font_->info, &ascent, &descent, &gap);
    return static_cast<float>(descent) / font_->units_per_em;
}

float Face::get_line_gap() const {
    int ascent = 0;
    int descent = 0;
    int gap = 0;
    stbtt_GetFontVMetrics(&font_->info, &ascent, &descent, &gap);
    return static_cast<float>(gap) / font_->units_per_em;
}

std::optional<Outline> Face::make_outline(std::uint32_t glyph, float per_em) const {
    const float scale = per_em / font_->units_per_em;
    const auto index = static_cast<int>(glyph);
    Outline outline;
    stbtt_GetGlyphBitmapBox(&font_->info, index, scale, scale, &outline.left, &outline.top,
                            &outline.right, &outline.bottom);
    if (outline.right <= outline.left || outline.bottom <= outline.top) {
        return std::nullopt;
    }
    stbtt_vertex* shape = nullptr;
    const int count = stbtt_GetGlyphShape(&font_->info, index, &shape);
    if (count <= 0 || shape == nullptr) {
        return std::nullopt;
    }
    // Font files have y up.
    const auto x_of = [scale](stbtt_vertex_type x) { return static_cast<float>(x) * scale; };
    const auto y_of = [scale](stbtt_vertex_type y) { return -static_cast<float>(y) * scale; };
    std::vector<Segment>& segments = outline.segments;
    float px = 0.0F;
    float py = 0.0F;
    for (const stbtt_vertex& v : std::span(shape, static_cast<std::size_t>(count))) {
        const float x = x_of(v.x);
        const float y = y_of(v.y);
        if (v.type == STBTT_vline) {
            segments.push_back({.ax = px, .ay = py, .bx = x, .by = y});
        } else if (v.type == STBTT_vcurve) {
            const float cx = x_of(v.cx);
            const float cy = y_of(v.cy);
            float lx = px;
            float ly = py;
            for (int k = 1; k <= kQuadraticSegments; ++k) {
                const float t = static_cast<float>(k) / kQuadraticSegments;
                const float u = 1.0F - t;
                const float qx = (u * u * px) + (2.0F * u * t * cx) + (t * t * x);
                const float qy = (u * u * py) + (2.0F * u * t * cy) + (t * t * y);
                segments.push_back({.ax = lx, .ay = ly, .bx = qx, .by = qy});
                lx = qx;
                ly = qy;
            }
        } else if (v.type == STBTT_vcubic) {
            const float cx = x_of(v.cx);
            const float cy = y_of(v.cy);
            const float dx = x_of(v.cx1);
            const float dy = y_of(v.cy1);
            float lx = px;
            float ly = py;
            for (int k = 1; k <= kCubicSegments; ++k) {
                const float t = static_cast<float>(k) / kCubicSegments;
                const float u = 1.0F - t;
                const float qx = (u * u * u * px) + (3.0F * u * u * t * cx) +
                                 (3.0F * u * t * t * dx) + (t * t * t * x);
                const float qy = (u * u * u * py) + (3.0F * u * u * t * cy) +
                                 (3.0F * u * t * t * dy) + (t * t * t * y);
                segments.push_back({.ax = lx, .ay = ly, .bx = qx, .by = qy});
                lx = qx;
                ly = qy;
            }
        }
        // Also for moves, which start a new contour.
        px = x;
        py = y;
    }
    stbtt_FreeShape(&font_->info, shape);
    return outline;
}

} // namespace text
