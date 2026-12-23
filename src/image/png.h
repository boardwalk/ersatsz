#pragma once

#include <cstdint>
#include <span>

namespace image {

// The value is the number of bytes in a pixel.
enum class Layout : std::uint8_t { Rgb = 3, Rgba = 4 };

// Drops the alpha. Returns false if the size is wrong or writing fails.
bool save_png(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels,
              Layout layout, const char* path);

} // namespace image
