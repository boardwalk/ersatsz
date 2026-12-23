#pragma once

#include "render/renderer.h"
#include "text/fonts.h"

namespace client {

struct ClientFonts {
    text::Fonts fonts;
    text::FaceId sans = 0;
};

// Returns false if a font cannot be read, which means the build is broken.
bool load_fonts(ClientFonts& type);

// Uploads glyphs made since the last call.
void upload_glyphs(render::Renderer& renderer, text::Fonts& fonts);

} // namespace client
