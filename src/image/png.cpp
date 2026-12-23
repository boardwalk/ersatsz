#include "image/png.h"

#include <cstddef>
#include <limits>
#include <vector>

// Compiles the library here.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace image {

bool save_png(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels,
              Layout layout, const char* path) {
    const auto channels = static_cast<std::size_t>(layout);
    const std::size_t count = static_cast<std::size_t>(width) * height;
    if (width == 0 || height == 0 || pixels.size() != count * channels ||
        width > std::numeric_limits<int>::max() / 3 || height > std::numeric_limits<int>::max()) {
        return false;
    }
    std::vector<std::uint8_t> rgb;
    if (layout == Layout::Rgba) {
        rgb.reserve(count * 3);
        for (std::size_t pixel = 0; pixel < count; ++pixel) {
            const std::span<const std::uint8_t> colour = pixels.subspan(pixel * 4, 3);
            rgb.insert(rgb.end(), colour.begin(), colour.end());
        }
        pixels = rgb;
    }
    const int signed_width = static_cast<int>(width);
    const int stride = signed_width * 3;
    return stbi_write_png(path, signed_width, static_cast<int>(height), 3, pixels.data(), stride) !=
           0;
}

} // namespace image
