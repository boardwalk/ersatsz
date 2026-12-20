// Checks how dungeons are shown against the rule for it, from cameras put
// anywhere: see view_check.h. Draws off screen, with no window.
//
//   ersatsz-viewcheck N [--size WxH] [--validate]
//
//   N            how many pictures of each dungeon to check
//   --size WxH   the size of the pictures: 1280x720 unless told otherwise
//   --validate   have Vulkan's validation layers check every call, and fail
//                if they report anything
//
// Exits 0 if every picture was right. Wrong pictures are saved in the
// system's temporary folder, under ersatsz-viewcheck/, with the wrong pixels
// marked, and each is named as it is found.

#include "render/renderer.h"
#include "viewcheck/view_check.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

struct Options {
    std::uint64_t cases = 0;
    render::Options render;
};

// Reads a size written like 1280x720. False if it is not one.
bool parse_size(const std::string& text, render::Extent& size) {
    constexpr unsigned long kLargest = 16384;
    const std::size_t separator = text.find('x');
    if (separator == std::string::npos) {
        return false;
    }
    const unsigned long width = std::strtoul(text.substr(0, separator).c_str(), nullptr, 10);
    const unsigned long height = std::strtoul(text.substr(separator + 1).c_str(), nullptr, 10);
    if (width == 0 || height == 0 || width > kLargest || height > kLargest) {
        return false;
    }
    size = {
        .width = static_cast<std::uint32_t>(width),
        .height = static_cast<std::uint32_t>(height),
    };
    return true;
}

// The options asked for; or nothing, having said why not.
std::optional<Options> parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view name = argv[i];
        if (name == "--validate") {
            options.render.validation = true;
        } else if (name == "--size" && i + 1 < argc) {
            if (!parse_size(argv[++i], options.render.size)) {
                std::fprintf(stderr, "ersatsz-viewcheck: --size takes WxH\n");
                return std::nullopt;
            }
        } else if (options.cases == 0 && !name.starts_with('-')) {
            options.cases = std::strtoull(argv[i], nullptr, 10);
        } else {
            std::fprintf(stderr, "ersatsz-viewcheck: unknown option %s\n", argv[i]);
            return std::nullopt;
        }
    }
    if (options.cases == 0) {
        std::fprintf(stderr, "ersatsz-viewcheck: say how many pictures of each dungeon\n");
        return std::nullopt;
    }
    return options;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::optional<Options> options = parse_options(argc, argv);
        if (!options) {
            return 2;
        }
        std::string error;
        const std::unique_ptr<render::Renderer> renderer =
            render::Renderer::create(options->render, error);
        if (renderer == nullptr) {
            std::fprintf(stderr, "ersatsz-viewcheck: %s\n", error.c_str());
            return 1;
        }
        const bool right = viewcheck::check_views(*renderer, options->cases);
        const bool clean = !options->render.validation || renderer->validation_messages() == 0;
        return right && clean ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-viewcheck: %s\n", error.what());
        return 1;
    }
}
