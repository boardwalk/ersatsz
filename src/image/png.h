#pragma once

#include <cstdint>
#include <span>

namespace image {

// Saves a picture as a PNG: red, green and blue for each pixel, row by row
// from the top. The file is not compressed, which keeps this small; it is
// meant for pictures that tests and people look at.
bool save_png(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgb,
              const char* path);

} // namespace image
