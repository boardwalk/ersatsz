#include "client/type.h"

#include "fonts/noto_sans.h"

#include <optional>
#include <string>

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

} // namespace client
