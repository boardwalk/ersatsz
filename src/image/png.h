#pragma once

#include <cstdint>
#include <span>

namespace image {

// How many bytes each pixel of a picture is given in: red, green and blue,
// or those and alpha.
enum class Layout : std::uint8_t { Rgb = 3, Rgba = 4 };

// Saves a picture as a PNG of red, green and blue, row by row from the top;
// alpha, if it is given, is not kept. Pictures are for people and checks to
// look at. False if `pixels` is not the size the picture says, or it could
// not be written.
bool save_png(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels,
              Layout layout, const char* path);

} // namespace image
