#pragma once

#include "text/fonts.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace text {

// A glyph placed to be drawn: the square of the screen its field covers, in
// pixels from the top left, and that field's corners on its page, in texels.
struct Placed {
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

// A line of text laid out: its glyphs, how far it reaches from where it
// starts, and how much heavier it is drawn than its outlines, in pixels (see
// weight_at); and how far out from its outlines its fields reach, in pixels,
// as far as anything drawn from them can.
struct Line {
    std::vector<Placed> glyphs;
    float width = 0.0F;
    float weight = 0.0F;
    float reach = 0.0F;
};

// Lays out a line of text, given as UTF-8, in a face at `per_em` pixels to
// the em, from the pen at `x` on the baseline at `y`, drawn from the fields
// detail_at gives for that size. The glyphs go where the
// face's advances and kerning put them, to a fraction of a pixel across,
// but the baseline is put on a whole pixel, which keeps it, the tops of
// small letters and what else lines up with them sharp.
[[nodiscard]] Line lay_out(Fonts& fonts, FaceId face, std::string_view utf8, float per_em, float x,
                           float y);

// How far a line of text would reach, in pixels, laid out as lay_out does.
[[nodiscard]] float width_of(const Face& face, std::string_view utf8, float per_em);

// How much heavier text is drawn at `per_em` pixels to the em: its edge
// moved out this many pixels. A glyph's strokes, drawn exactly, are thinner
// than a pixel or two when it is small, and soft at their edges, and read as
// grey; a little weight is added at small sizes, and none from a size where
// strokes are wide enough to read as they are.
[[nodiscard]] float weight_at(float per_em);

// The characters of a UTF-8 string. A byte that does not begin or continue
// a character as UTF-8 has it is a U+FFFD.
[[nodiscard]] std::u32string characters_of(std::string_view utf8);

} // namespace text
