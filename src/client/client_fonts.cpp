#include "client/client_fonts.h"

#include "text/noto_sans.h"

#include <optional>
#include <string>

namespace client {

namespace {

static_assert(text::kPageTexels == render::kFieldPageTexels);
static_assert(text::kMaxPages == render::kFieldPages);

// Printable ASCII and Latin-1.
std::u32string get_common_characters() {
    std::u32string characters;
    for (char32_t c = U' '; c <= U'~'; ++c) {
        characters.push_back(c);
    }
    for (char32_t c = U' '; c <= U'ÿ'; ++c) {
        characters.push_back(c);
    }
    return characters;
}

} // namespace

bool load_fonts(ClientFonts& type) {
    const std::optional<text::FaceId> sans = type.fonts.add(fonts::kNotoSans);
    if (!sans) {
        return false;
    }
    type.sans = *sans;
    type.fonts.prepare_glyphs(type.sans, get_common_characters());
    return true;
}

void upload_glyphs(render::Renderer& renderer, text::Fonts& fonts) {
    for (const text::PageChange& change : fonts.take_changes()) {
        renderer.write_field_texels(change.page, change.x, change.y, change.width, change.height,
                                    change.texels);
    }
}

} // namespace client
