#pragma once

#include "flow.h"
#include "grid.h"
#include "land/map.h"
#include "land/map_land.h"
#include "sketch.h"

#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// The square part of the world that a picture shows, north up.
struct Frame {
    // The middle, in metres from the middle of the world.
    double east = 0;
    double south = 0;
    // The width in metres.
    double span = kWorldMetres;
    // The width in pixels.
    std::int32_t pixels = 2048;
};

struct Picture {
    std::int32_t across = 0;
    // Three bytes a pixel, row by row from the top.
    std::vector<std::uint8_t> rgb;
};

// Coloured by height and rain, and lit from the north-west, with the sea, lakes
// and larger rivers. `rain` is in metres a year.
[[nodiscard]] Picture draw_relief(const Grid& grid, std::span<const float> ground, const Flow& flow,
                                  std::span<const float> rain, const Frame& frame);

// Brighter where more land drains through.
[[nodiscard]] Picture draw_drainage(const Grid& grid, std::span<const float> ground,
                                    const Flow& flow, const Frame& frame);

// The plates, lighter for land. Red is rising and blue is sinking.
[[nodiscard]] Picture draw_sketch(const Grid& grid, const Sketch& sketch, const Frame& frame);

// The ground that the game makes from a map, in blocks of one pixel.
[[nodiscard]] Picture draw_ground(const land::MapLand& land, const Frame& frame);

// Green for water, pale blue for ice and sand for sediment. Brighter is higher
// ridges.
[[nodiscard]] Picture draw_shaping(const Grid& grid, const land::Map& map, const Frame& frame);

// Yellow for sediment, tan for soft beds, dark brown for hard ones, and grey
// for the rock below the beds.
[[nodiscard]] Picture draw_rocks(const Grid& grid, const land::Map& map, const Frame& frame);

[[nodiscard]] bool save(const Picture& picture, const char* path);

} // namespace mapgen
