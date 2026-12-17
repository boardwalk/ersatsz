#include "text/face.h"

#include <stb_truetype.h>

#include <cstddef>
#include <utility>

namespace text {

namespace {

// How many straight pieces a curve of the outline is cut into: enough that
// at the size fields are made at, a piece strays from the curve by far less
// than a texel.
constexpr int kQuadraticPieces = 12;
constexpr int kCubicPieces = 16;

} // namespace

struct Face::Font {
    stbtt_fontinfo info{};
    // The font's own units in an em.
    float units = 1.0F;
};

Face::Face(std::unique_ptr<Font> font) : font_(std::move(font)) {}
Face::~Face() = default;

std::unique_ptr<Face> Face::read(std::span<const std::uint8_t> file) {
    auto font = std::make_unique<Font>();
    const int offset = stbtt_GetFontOffsetForIndex(file.data(), 0);
    if (offset < 0 || stbtt_InitFont(&font->info, file.data(), offset) == 0) {
        return nullptr;
    }
    font->units = 1.0F / stbtt_ScaleForMappingEmToPixels(&font->info, 1.0F);
    return std::unique_ptr<Face>(new Face(std::move(font)));
}

std::uint32_t Face::glyph(char32_t character) const {
    return static_cast<std::uint32_t>(
        stbtt_FindGlyphIndex(&font_->info, static_cast<int>(character)));
}

float Face::advance(std::uint32_t glyph) const {
    int advance = 0;
    int bearing = 0;
    stbtt_GetGlyphHMetrics(&font_->info, static_cast<int>(glyph), &advance, &bearing);
    return static_cast<float>(advance) / font_->units;
}

float Face::kerning(std::uint32_t left, std::uint32_t right) const {
    return static_cast<float>(stbtt_GetGlyphKernAdvance(&font_->info, static_cast<int>(left),
                                                        static_cast<int>(right))) /
           font_->units;
}

float Face::ascent() const {
    int ascent = 0;
    int descent = 0;
    int gap = 0;
    stbtt_GetFontVMetrics(&font_->info, &ascent, &descent, &gap);
    return static_cast<float>(ascent) / font_->units;
}

float Face::descent() const {
    int ascent = 0;
    int descent = 0;
    int gap = 0;
    stbtt_GetFontVMetrics(&font_->info, &ascent, &descent, &gap);
    return static_cast<float>(descent) / font_->units;
}

float Face::line_gap() const {
    int ascent = 0;
    int descent = 0;
    int gap = 0;
    stbtt_GetFontVMetrics(&font_->info, &ascent, &descent, &gap);
    return static_cast<float>(gap) / font_->units;
}

std::optional<Outline> Face::outline(std::uint32_t glyph, float per_em) const {
    const float scale = per_em / font_->units;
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
    // The font's y is up; ours is down.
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
            for (int k = 1; k <= kQuadraticPieces; ++k) {
                const float t = static_cast<float>(k) / kQuadraticPieces;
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
            for (int k = 1; k <= kCubicPieces; ++k) {
                const float t = static_cast<float>(k) / kCubicPieces;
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
        // A move starts a new contour, and draws nothing.
        px = x;
        py = y;
    }
    stbtt_FreeShape(&font_->info, shape);
    return outline;
}

} // namespace text
