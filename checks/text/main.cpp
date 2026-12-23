// Checks the distance fields for text. Each glyph is drawn from its field as
// render/overlay.slang does it, and compared with exact coverage from
// stb_truetype. Prints the mean and worst difference for each size. Leaves out
// text::weight_at and the adjustment for the text's colour, which change the
// shape on purpose.

#include "text/face.h"
#include "text/field.h"
#include "text/noto_sans.h"

#include <stb_truetype.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {

// In pixels to the em: interface text at scale 1 up to headings at scale 2,
// then display text, which has finer fields (text::detail_at).
constexpr std::array kSizes = {
    10.0F, 12.0F, 14.0F, 16.0F, 20.0F, 26.0F, 32.0F, 39.0F, 40.0F, 64.0F, 96.0F,
};
constexpr std::string_view kCharacters =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
// Samples a pixel each way for the exact coverage.
constexpr int kSamples = 8;
// Measured on Noto Sans: a mean of 0.030 at 10 px and 0.010 at 48, and worst
// pixels of 0.20 to 0.40 at the sharp corners of M, V and W.
constexpr double kMostMean = 0.04;
constexpr float kMostWorst = 0.5F;

struct Result {
    double mean = 0.0;
    float worst = 0.0F;
    char worst_in = ' ';
};

// Interpolates between the four nearest texels.
float get_field_value(const text::Field& field, float fx, float fy) {
    const auto texel = [&](int i, int j) -> float {
        if (i < 0 || j < 0 || i >= field.width || j >= field.height) {
            return 0.0F;
        }
        return field.texels[(static_cast<std::size_t>(j) * static_cast<std::size_t>(field.width)) +
                            static_cast<std::size_t>(i)];
    };
    const auto i0 = static_cast<int>(std::floor(fx));
    const auto j0 = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(i0);
    const float ty = fy - static_cast<float>(j0);
    return (((texel(i0, j0) * (1.0F - tx)) + (texel(i0 + 1, j0) * tx)) * (1.0F - ty)) +
           (((texel(i0, j0 + 1) * (1.0F - tx)) + (texel(i0 + 1, j0 + 1) * tx)) * ty);
}

// Returns nothing for a glyph with no outline.
std::optional<Result> compare(const stbtt_fontinfo& info, const text::Face& face, char character,
                              float per_em) {
    const std::uint32_t glyph = face.find_glyph(static_cast<char32_t>(character));
    const text::Detail detail = text::choose_detail(per_em);
    const std::optional<text::Field> field = text::make_field(face, glyph, detail);
    if (!field) {
        return std::nullopt;
    }
    const float scale = stbtt_ScaleForMappingEmToPixels(&info, per_em);
    const float texels = text::get_texels_per_em(detail) / per_em; // texels a pixel spans
    const auto index = static_cast<int>(glyph);
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    const float fine = scale * kSamples;
    stbtt_GetGlyphBitmapBox(&info, index, fine, fine, &x0, &y0, &x1, &y1);
    const int px0 = static_cast<int>(std::floor(static_cast<float>(x0) / kSamples)) - 1;
    const int py0 = static_cast<int>(std::floor(static_cast<float>(y0) / kSamples)) - 1;
    const int px1 = static_cast<int>(std::ceil(static_cast<float>(x1) / kSamples)) + 1;
    const int py1 = static_cast<int>(std::ceil(static_cast<float>(y1) / kSamples)) + 1;
    const int width = (px1 - px0) * kSamples;
    const int height = (py1 - py0) * kSamples;
    std::vector<unsigned char> exact(
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    const auto start =
        (static_cast<std::size_t>(y0 - (py0 * kSamples)) * static_cast<std::size_t>(width)) +
        static_cast<std::size_t>(x0 - (px0 * kSamples));
    stbtt_MakeGlyphBitmap(&info, std::span(exact).subspan(start).data(), x1 - x0, y1 - y0, width,
                          fine, fine, index);

    Result result;
    double sum = 0.0;
    int pixels = 0;
    for (int py = py0; py < py1; ++py) {
        for (int px = px0; px < px1; ++px) {
            double covered = 0.0;
            for (int sy = 0; sy < kSamples; ++sy) {
                for (int sx = 0; sx < kSamples; ++sx) {
                    const auto row = (static_cast<std::size_t>(py - py0) * kSamples) +
                                     static_cast<std::size_t>(sy);
                    const auto column = (static_cast<std::size_t>(px - px0) * kSamples) +
                                        static_cast<std::size_t>(sx);
                    covered += exact[(row * static_cast<std::size_t>(width)) + column];
                }
            }
            covered /= 255.0 * kSamples * kSamples;
            const float fx =
                ((static_cast<float>(px) + 0.5F) * texels) - static_cast<float>(field->left) - 0.5F;
            const float fy =
                ((static_cast<float>(py) + 0.5F) * texels) - static_cast<float>(field->top) - 0.5F;
            const float distance =
                (get_field_value(*field, fx, fy) - static_cast<float>(text::kEdgeValue)) /
                text::kStepsPerTexel;
            const float cover = std::clamp((distance / texels) + 0.5F, 0.0F, 1.0F);
            if (covered <= 0.0 && cover <= 0.0F) {
                continue;
            }
            const double off = std::fabs(static_cast<double>(cover) - covered);
            sum += off;
            ++pixels;
            if (off > static_cast<double>(result.worst)) {
                result.worst = static_cast<float>(off);
                result.worst_in = character;
            }
        }
    }
    result.mean = pixels > 0 ? sum / pixels : 0.0;
    return result;
}

int run() {
    const std::span<const std::uint8_t> file(fonts::kNotoSans);
    const std::unique_ptr<text::Face> face = text::Face::read(file);
    stbtt_fontinfo info{};
    if (face == nullptr || stbtt_InitFont(&info, file.data(), 0) == 0) {
        std::fprintf(stderr, "textcheck: Noto Sans could not be read\n");
        return 1;
    }
    bool right = true;
    for (const float per_em : kSizes) {
        double sum = 0.0;
        int glyphs = 0;
        Result worst;
        for (const char character : kCharacters) {
            const std::optional<Result> result = compare(info, *face, character, per_em);
            if (!result) {
                continue;
            }
            sum += result->mean;
            ++glyphs;
            if (result->worst > worst.worst) {
                worst = *result;
            }
        }
        const double mean = glyphs > 0 ? sum / glyphs : 1.0;
        std::printf(
            "textcheck: %4.1f px to the em: mean difference %.3f over %d glyphs, worst pixel "
            "%.2f in '%c'\n",
            static_cast<double>(per_em), mean, glyphs, static_cast<double>(worst.worst),
            worst.worst_in);
        if (std::cmp_not_equal(glyphs, kCharacters.size()) || mean > kMostMean ||
            worst.worst > kMostWorst) {
            right = false;
        }
    }
    if (!right) {
        std::fprintf(stderr, "textcheck: the distance fields do not match the outlines\n");
        return 1;
    }
    std::printf("textcheck: the distance fields match the outlines\n");
    return 0;
}

} // namespace

int main() {
    try {
        return run();
    } catch (const std::exception& failure) {
        std::fprintf(stderr, "textcheck: %s\n", failure.what());
        return 1;
    }
}
