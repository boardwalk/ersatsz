// Checks that the land of the world scene is drawn as one surface with no
// gaps in it, at every size of block, and that a character stands where a
// new player comes in: see land_check.h. Draws nothing, and needs no
// graphics card.
//
//   ersatsz-landcheck [--map FILE] [--start E,S] [--block N] [--levels N]
//
//   --map FILE    the map the world is made from: assets/world.map unless
//                 told otherwise, looked for from where it is run
//   --start E,S   where a new player comes in, E km east and S km south of
//                 the middle of the world; where the world scene starts
//                 unless told otherwise
//   --block N     make the nearest ground of blocks N cells on a side: 2, 4
//                 (the default, and the game's) or 8
//   --levels N    draw the land in N sizes of block, the first reaching 384 m
//                 and each after it twice as far: 11 unless told otherwise,
//                 as the game does, and 12 at most
//
// Exits 0 if all of it was right.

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

// Reads "E,S" in kilometres as the cell that far east and south of the
// middle of the world. Nothing if that is not what it is.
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

// The options asked for; or nothing, having said why not.
std::optional<Options> parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view name = argv[i];
        if (i + 1 == argc) {
            std::fprintf(stderr, "ersatsz-landcheck: %s wants a value\n", argv[i]);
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
                std::clamp(std::strtol(value, nullptr, 10), 1L, long{land::kMostLandLevels}));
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
