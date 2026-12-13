#include "client/png.h"

#include "image/png.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace client {

bool save_png(const render::Image& image, const char* path) {
    const std::size_t pixels = static_cast<std::size_t>(image.size.width) * image.size.height;
    if (image.rgba.size() != pixels * 4) {
        return false;
    }
    std::vector<std::uint8_t> rgb;
    rgb.reserve(pixels * 3);
    for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
        const auto colour = image.rgba.begin() + static_cast<std::ptrdiff_t>(pixel * 4);
        rgb.insert(rgb.end(), colour, colour + 3);
    }
    return image::save_png(image.size.width, image.size.height, rgb, path);
}

} // namespace client
