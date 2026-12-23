#pragma once

#include "text/fonts.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace text {

// Screen positions in pixels, and the corners on the page in texels.
struct PlacedGlyph {
    std::uint32_t page = 0;
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 0.0F;
    float v1 = 0.0F;
};

// `weight` is how much bolder it is drawn, and `reach` how far the fields go
// beyond the outlines. All in pixels.
struct Line {
    std::vector<PlacedGlyph> glyphs;
    float width = 0.0F;
    float weight = 0.0F;
    float reach = 0.0F;
};

// Puts the baseline on a whole pixel, which keeps text sharp.
[[nodiscard]] Line make_line(Fonts& fonts, FaceId face, std::string_view utf8, float per_em,
                             float x, float y);

// Same as the width from make_line().
[[nodiscard]] float measure_width(const Face& face, std::string_view utf8, float per_em);

// Small text is drawn slightly bolder, as thin strokes look grey.
[[nodiscard]] float choose_weight(float per_em);

// Replaces invalid bytes with U+FFFD.
[[nodiscard]] std::u32string decode_utf8(std::string_view utf8);

} // namespace text
