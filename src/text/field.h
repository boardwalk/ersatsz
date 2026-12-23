#pragma once

#include "text/face.h"

#include <cstdint>
#include <optional>
#include <vector>

// A distance field stores how far each texel is from the outline of a glyph.
// One field can be drawn at many sizes and keeps a sharp edge.
namespace text {

constexpr float kTexelsPerEm = 48.0F;
// Larger text uses finer fields, to keep corners sharp. In pixels per em.
constexpr float kMinDisplaySize = 40.0F;
constexpr float kDisplayTexelsPerEm = 96.0F;

enum class Detail : std::uint8_t { Text, Display };
[[nodiscard]] constexpr float get_texels_per_em(Detail detail) {
    return detail == Detail::Display ? kDisplayTexelsPerEm : kTexelsPerEm;
}
[[nodiscard]] constexpr Detail choose_detail(float per_em) {
    return per_em >= kMinDisplaySize ? Detail::Display : Detail::Text;
}
// The largest distance that is stored, in texels, and the border around the
// glyph.
constexpr int kRange = 12;
// The value at the outline. Higher is inside. This leaves 12 texels outside
// and 4 inside, which is all that drawing uses.
constexpr int kEdgeValue = 192;
constexpr float kStepsPerTexel = 16.0F;

// `left` and `top` are relative to the pen on the baseline. All in texels.
struct Field {
    std::vector<std::uint8_t> texels;
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
};

// Returns nothing for empty glyphs.
[[nodiscard]] std::optional<Field> make_field(const Face& face, std::uint32_t glyph,
                                              Detail detail = Detail::Text);

} // namespace text
