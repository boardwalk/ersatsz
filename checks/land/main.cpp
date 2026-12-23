// Checks the land of the world scene: that it is drawn as one surface with no
// gaps, and that a character can stand where a new player starts. Draws
// nothing. See land_check.h, and docs/running.md for the options.

#include "assets/assets.h"
#include "land/land.h"
#include "land_check.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <string>
#include <string_view>

namespace {

struct Options {
    std::string map = assets::find("world.map").string();
    std::optional<world::Cell> start;
    int block = land::kLandBlock;
    int levels = land::kLandLevels;
};

// Reads "E,S", in km from the middle of the world.
std::optional<world::Cell> parse_start(const char* text) {
    char* end = nullptr;
    const double east = std::strtod(text, &end);
    if (end == text || *end != ',') {
        return std::nullopt;
    }
    const char* south_text = end + 1;
    const double south = std::strtod(south_text, &end);
    if (end == south_text || *end != '\0') {
        return std::nullopt;
    }
    const auto cells = [](double kilometres) {
        return static_cast<std::int32_t>(std::lround(kilometres * 1000.0 * world::kCellsPerMetre));
    };
    return world::Cell(cells(east), 0, cells(south));
}

// Prints the reason if it returns nothing.
std::optional<Options> parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view name = argv[i];
        if (i + 1 == argc) {
            std::fprintf(stderr, "ersatsz-landcheck: %s needs a value\n", argv[i]);
            return std::nullopt;
        }
        const char* value = argv[i + 1];
        if (name == "--map") {
            options.map = value;
        } else if (name == "--start") {
            options.start = parse_start(value);
            if (!options.start) {
                std::fprintf(stderr, "ersatsz-landcheck: --start takes E,S in km\n");
                return std::nullopt;
            }
        } else if (name == "--block") {
            const long cells = std::strtol(value, nullptr, 10);
            if (cells != 2 && cells != 4 && cells != 8) {
                std::fprintf(stderr, "ersatsz-landcheck: --block takes 2, 4 or 8\n");
                return std::nullopt;
            }
            options.block = static_cast<int>(cells);
        } else if (name == "--levels") {
            options.levels = static_cast<int>(
                std::clamp(std::strtol(value, nullptr, 10), 1L, long{land::kMaxLandLevels}));
        } else {
            std::fprintf(stderr, "ersatsz-landcheck: unknown option %s\n", argv[i]);
            return std::nullopt;
        }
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
        const bool right = landcheck::check_world_land(options->map.c_str(), options->start,
                                                       options->block, options->levels);
        return right ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-landcheck: %s\n", error.what());
        return 1;
    }
}
