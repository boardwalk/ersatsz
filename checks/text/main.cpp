// Checks the distance fields text is drawn from: each glyph's field drawn as
// render/overlay.slang draws it (sampled between texels at each pixel's
// centre, its distance turned into pixels by how many texels a pixel spans,
// covering the pixel as far as the edge reaches past its middle), against the
// same outline covered exactly (stb_truetype's rasterizer at 8 by 8 samples a
// pixel), at the sizes the interface draws text at. Says, for each size, the
// mean difference in coverage over a glyph's pixels and the worst single
// pixel, and fails if either is more than a field that is made right gives.
//
// The weight added to small text (text::weight_at) and the adjustment for
// the text's colour are left out: what is checked is that the field and the
// outline agree.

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

// Pixels to the em: the interface's text from its smallest at scale 1 to
// headings at scale 2, and display text, drawn from finer fields
// (text::detail_at).
constexpr std::array kSizes = {
    10.0F, 12.0F, 14.0F, 16.0F, 20.0F, 26.0F, 32.0F, 39.0F, 40.0F, 64.0F, 96.0F,
};
constexpr std::string_view kCharacters =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
// Samples a pixel each way for the exact coverage.
constexpr int kSamples = 8;
// What a field made right gives on Noto Sans, with a little room. Measured
// on 2026-12-17: a mean of 0.030 at 10 px to the em falling to 0.010 at 48,
// and worst pixels of 0.20 to 0.40, at the sharp corners of M, V, W and w,
// which a single distance rounds off a little. A broken field is far off
// everywhere.
constexpr double kMostMean = 0.04;
constexpr float kMostWorst = 0.5F;

struct Result {
    double mean = 0.0;
    float worst = 0.0F;
    char worst_in = ' ';
};

// The field at a point, in its texels, between the four texels round it.
float sample(const text::Field& field, float fx, float fy) {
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

// The mean difference over one glyph's pixels at `per_em`, and its worst
// pixel; nothing for a glyph with no outline.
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
            // The field at the pixel's centre, in its texels.
            const float fx =
                ((static_cast<float>(px) + 0.5F) * texels) - static_cast<float>(field->left) - 0.5F;
            const float fy =
                ((static_cast<float>(py) + 0.5F) * texels) - static_cast<float>(field->top) - 0.5F;
            const float distance = (sample(*field, fx, fy) - static_cast<float>(text::kEdgeValue)) /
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
        std::fprintf(stderr, "textcheck: the fields do not draw the outlines as they should\n");
        return 1;
    }
    std::printf("textcheck: the fields draw the outlines\n");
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
