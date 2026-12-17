#pragma once

#include "text/face.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace text {

// Glyphs are drawn from distance fields: for each texel of a little picture
// round a glyph, how far its centre is from the glyph's outline, inside or
// out. One field serves every size the glyph is drawn at, and its edge stays
// one screen pixel soft at any of them (render/overlay.slang).
//
// Fields are made at this many texels to the em: enough that text drawn at
// the interface's sizes shrinks its field, and looks no different from the
// outline drawn exactly (src/textcheck measures how near).
constexpr float kTexelsPerEm = 48.0F;
// Text drawn larger than a field made so would round its sharp corners
// off, so from this many pixels to the em it is drawn from fields made at
// kDisplayTexelsPerEm, display text.
constexpr float kDisplayFrom = 40.0F;
constexpr float kDisplayTexelsPerEm = 96.0F;

// How finely a glyph's field is made: at kTexelsPerEm or, for display text,
// kDisplayTexelsPerEm to the em.
enum class Detail : std::uint8_t { Text, Display };
[[nodiscard]] constexpr float texels_per_em(Detail detail) {
    return detail == Detail::Display ? kDisplayTexelsPerEm : kTexelsPerEm;
}
// Which fields text drawn at `per_em` pixels to the em is drawn from.
[[nodiscard]] constexpr Detail detail_at(float per_em) {
    return per_em >= kDisplayFrom ? Detail::Display : Detail::Text;
}
// The distance is kept this many texels either way of the outline, which is
// as far as anything drawn from it can reach; the field reaches this far
// round the glyph's outline. Further than that is as far as it goes. The
// same at either detail, so that every field keeps its distances alike:
// display text's reach as far in texels, half as far in ems.
constexpr int kRange = 12;
// How a distance is kept in a byte: the outline at this value, inside above
// it and outside below, each texel of distance this many steps. So the
// field keeps 12 texels outside the outline and 4 inside, where only the
// edge itself and text drawn thinner reach.
constexpr int kOnEdge = 192;
constexpr float kStepsPerTexel = 16.0F;

// A glyph's distance field, `width` by `height` texels, a row at a time from
// the top; and where its top left corner is from the pen on the baseline, in
// texels.
struct Field {
    std::vector<std::uint8_t> texels;
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
};

// Makes a glyph's field at a detail: each texel the exact distance from its
// centre to the outline, inside where the outline winds round it (the
// non-zero rule). Nothing for a glyph with no outline.
[[nodiscard]] std::optional<Field> make_field(const Face& face, std::uint32_t glyph,
                                              Detail detail = Detail::Text);

} // namespace text
