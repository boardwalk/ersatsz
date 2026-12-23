#include "text/layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace text {

namespace {

// The largest weight at the first size, falling to none at the second.
constexpr float kMaxWeight = 0.1F;
constexpr float kMaxWeightSize = 10.0F;
constexpr float kNoWeightSize = 24.0F;

constexpr char32_t kReplacement = U'�';

// Returns -1 if the byte cannot start a character.
int count_continuation_bytes(unsigned char lead) {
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

std::u32string decode_utf8(std::string_view utf8) {
    std::u32string characters;
    characters.reserve(utf8.size());
    std::size_t i = 0;
    while (i < utf8.size()) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        const int more = count_continuation_bytes(lead);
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

float choose_weight(float per_em) {
    const float along = (kNoWeightSize - per_em) / (kNoWeightSize - kMaxWeightSize);
    return kMaxWeight * std::clamp(along, 0.0F, 1.0F);
}

Line make_line(Fonts& fonts, FaceId face_id, std::string_view utf8, float per_em, float x,
               float y) {
    const Face& face = fonts.get_face(face_id);
    const float baseline = std::round(y);
    const Detail detail = choose_detail(per_em);
    const float scale = per_em / get_texels_per_em(detail);
    Line line;
    line.weight = choose_weight(per_em);
    line.reach = static_cast<float>(kRange) * scale;
    float pen = 0.0F;
    std::uint32_t before = 0;
    bool first = true;
    for (const char32_t character : decode_utf8(utf8)) {
        const std::uint32_t glyph = face.find_glyph(character);
        if (!first) {
            pen += face.get_kerning(before, glyph) * per_em;
        }
        const Cell& cell = fonts.get_cell(face_id, glyph, detail);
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
        pen += face.get_advance(glyph) * per_em;
        before = glyph;
        first = false;
    }
    line.width = pen;
    return line;
}

float measure_width(const Face& face, std::string_view utf8, float per_em) {
    float pen = 0.0F;
    std::uint32_t before = 0;
    bool first = true;
    for (const char32_t character : decode_utf8(utf8)) {
        const std::uint32_t glyph = face.find_glyph(character);
        if (!first) {
            pen += face.get_kerning(before, glyph) * per_em;
        }
        pen += face.get_advance(glyph) * per_em;
        before = glyph;
        first = false;
    }
    return pen;
}

} // namespace text
