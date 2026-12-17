#pragma once

#include "render/renderer.h"
#include "text/fonts.h"

namespace client {

// The faces the client draws text in, and their fields.
struct Type {
    text::Fonts fonts;
    // Noto Sans, the interface's face.
    text::FaceId sans = 0;
};

// Reads the client's faces and starts making the glyphs most text is made
// of. False if a face cannot be read, which would mean a broken build.
bool start_type(Type& type);

// Gives the renderer the texels of fields made since this was last done.
void put_fields(render::Renderer& renderer, text::Fonts& fonts);

} // namespace client
