#include "client/text_sample.h"

#include "fonts/noto_sans.h"
#include "text/layout.h"

#include <array>
#include <optional>
#include <string_view>

namespace client {

namespace {

static_assert(text::kPageTexels == render::kFieldPageTexels);
static_assert(text::kMostPages == render::kFieldPages);

// Printable ASCII and Latin-1: what most text is made of.
std::u32string common_characters() {
    std::u32string characters;
    for (char32_t c = U' '; c <= U'~'; ++c) {
        characters.push_back(c);
    }
    for (char32_t c = U' '; c <= U'ÿ'; ++c) {
        characters.push_back(c);
    }
    return characters;
}

// Lays out a line, and adds its glyphs to the overlay in `color`.
void add_line(Type& type, std::string_view words, float per_em, float x, float y,
              render::Rgba color, std::vector<render::Quad>& overlay) {
    const text::Line line = text::lay_out(type.fonts, type.sans, words, per_em, x, y);
    for (const text::Placed& glyph : line.glyphs) {
        overlay.push_back({
            .kind = render::Quad::Kind::Glyph,
            .left = glyph.left,
            .top = glyph.top,
            .right = glyph.right,
            .bottom = glyph.bottom,
            .color = color,
            .page = glyph.page,
            .u0 = glyph.u0,
            .v0 = glyph.v0,
            .u1 = glyph.u1,
            .v1 = glyph.v1,
            .weight = line.weight,
        });
    }
}

} // namespace

bool start_type(Type& type) {
    const std::optional<text::FaceId> sans = type.fonts.add(fonts::kNotoSans);
    if (!sans) {
        return false;
    }
    type.sans = *sans;
    type.fonts.make_ahead(type.sans, common_characters());
    return true;
}

void put_fields(render::Renderer& renderer, text::Fonts& fonts) {
    for (const text::PageChange& change : fonts.changes()) {
        renderer.put_field_texels(change.page, change.x, change.y, change.width, change.height,
                                  change.texels);
    }
}

void add_text_sample(Type& type, render::Extent picture, std::vector<render::Quad>& overlay) {
    constexpr float kMargin = 8.0F;
    constexpr std::array kSizes = {10.0F, 12.0F, 14.0F, 16.0F, 20.0F, 26.0F};
    constexpr std::string_view kWords = "Sphinx of black quartz, judge my vow. 0123456789";
    constexpr float kLineSpacing = 1.3F;
    const auto width = static_cast<float>(picture.width);
    const auto height = static_cast<float>(picture.height);
    const float panel = (height - (3.0F * kMargin)) / 2.0F;
    struct Panel {
        render::Rgba ground;
        render::Rgba ink;
    };
    const std::array panels = {
        Panel{
            .ground = {.r = 0.01F, .g = 0.012F, .b = 0.016F, .a = 0.85F},
            .ink = {.r = 0.9F, .g = 0.9F, .b = 0.88F, .a = 1.0F},
        },
        Panel{
            .ground = {.r = 0.8F, .g = 0.79F, .b = 0.75F, .a = 0.9F},
            .ink = {.r = 0.01F, .g = 0.01F, .b = 0.012F, .a = 1.0F},
        },
    };
    float top = kMargin;
    for (const Panel& each : panels) {
        overlay.push_back({
            .kind = render::Quad::Kind::Fill,
            .left = kMargin,
            .top = top,
            .right = width - kMargin,
            .bottom = top + panel,
            .color = each.ground,
            .page = 0,
            .u0 = 0.0F,
            .v0 = 0.0F,
            .u1 = 0.0F,
            .v1 = 0.0F,
            .weight = 0.0F,
        });
        float baseline = top + kMargin;
        for (const float per_em : kSizes) {
            baseline += per_em * kLineSpacing;
            add_line(type, kWords, per_em, 2.0F * kMargin, baseline, each.ink, overlay);
        }
        top += panel + kMargin;
    }
}

} // namespace client
