#pragma once

#include "render/renderer.h"

namespace client {

// Saves the image as a PNG. The file is not compressed, which keeps this
// small; it is meant for screenshots that tests and people look at.
bool save_png(const render::Image& image, const char* path);

} // namespace client
