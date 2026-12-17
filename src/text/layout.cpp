#include "text/layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace text {

namespace {

// The weight added to small text: this many pixels at this size and under,
// and none from this size up, falling evenly between.
constexpr float kMostWeight = 0.1F;
constexpr float kMostWeightUnder = 10.0F;
constexpr float kNoWeightFrom = 24.0F;

constexpr char32_t kReplacement = U'�';

// How many bytes follow a lead byte, or -1 for a byte that leads nothing.
int continuing(unsigned char lead) {
    if (lead < 0x80U) {
        return 0;
    }
    if ((lead & 0xE0U) == 0xC0U) {
        return 1;
    }
    if ((lead & 0xF0U) == 0xE0U) {
        return 2;
    }
    if ((lead & 0xF8U) == 0xF0U) {
        return 3;
    }
    return -1;
}

} // namespace

std::u32string characters_of(std::string_view utf8) {
    std::u32string characters;
    characters.reserve(utf8.size());
    std::size_t i = 0;
    while (i < utf8.size()) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        const int more = continuing(lead);
        if (more < 0 || i + 1 + static_cast<std::size_t>(more) > utf8.size()) {
            characters.push_back(kReplacement);
            ++i;
            continue;
        }
        char32_t character = more == 0 ? lead : (lead & (0x3FU >> static_cast<unsigned>(more)));
        bool whole = true;
        for (int k = 1; k <= more; ++k) {
            const auto next = static_cast<unsigned char>(utf8[i + static_cast<std::size_t>(k)]);
            if ((next & 0xC0U) != 0x80U) {
                whole = false;
                break;
            }
            character = (character << 6U) | (next & 0x3FU);
        }
        if (!whole) {
            characters.push_back(kReplacement);
            ++i;
            continue;
        }
        characters.push_back(character);
        i += static_cast<std::size_t>(more) + 1;
    }
    return characters;
}

float weight_at(float per_em) {
    const float along = (kNoWeightFrom - per_em) / (kNoWeightFrom - kMostWeightUnder);
    return kMostWeight * std::clamp(along, 0.0F, 1.0F);
}

Line lay_out(Fonts& fonts, FaceId face_id, std::string_view utf8, float per_em, float x, float y) {
    const Face& face = fonts.face(face_id);
    const float baseline = std::round(y);
    const Detail detail = detail_at(per_em);
    // Pixels on the screen to texels of a field.
    const float scale = per_em / texels_per_em(detail);
    Line line;
    line.weight = weight_at(per_em);
    line.reach = static_cast<float>(kRange) * scale;
    float pen = 0.0F;
    std::uint32_t before = 0;
    bool first = true;
    for (const char32_t character : characters_of(utf8)) {
        const std::uint32_t glyph = face.glyph(character);
        if (!first) {
            pen += face.kerning(before, glyph) * per_em;
        }
        const Cell& cell = fonts.cell(face_id, glyph, detail);
        if (cell.width != 0) {
            const float left = x + pen + (static_cast<float>(cell.left) * scale);
            const float top = baseline + (static_cast<float>(cell.top) * scale);
            line.glyphs.push_back({
                .page = cell.page,
                .left = left,
                .top = top,
                .right = left + (static_cast<float>(cell.width) * scale),
                .bottom = top + (static_cast<float>(cell.height) * scale),
                .u0 = static_cast<float>(cell.x),
                .v0 = static_cast<float>(cell.y),
                .u1 = static_cast<float>(cell.x + cell.width),
                .v1 = static_cast<float>(cell.y + cell.height),
            });
        }
        pen += face.advance(glyph) * per_em;
        before = glyph;
        first = false;
    }
    line.width = pen;
    return line;
}

float width_of(const Face& face, std::string_view utf8, float per_em) {
    float pen = 0.0F;
    std::uint32_t before = 0;
    bool first = true;
    for (const char32_t character : characters_of(utf8)) {
        const std::uint32_t glyph = face.glyph(character);
        if (!first) {
            pen += face.kerning(before, glyph) * per_em;
        }
        pen += face.advance(glyph) * per_em;
        before = glyph;
        first = false;
    }
    return pen;
}

} // namespace text
