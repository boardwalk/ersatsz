#pragma once

#include "mapgen/flow.h"
#include "mapgen/grid.h"
#include "mapgen/sketch.h"
#include "world/map.h"
#include "world/map_land.h"

#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// The part of the world a picture shows: a square, north at the top.
struct Frame {
    // Its middle, in metres east and south of the middle of the world.
    double east = 0;
    double south = 0;
    // How many metres it is across.
    double span = kWorldMetres;
    // How many pixels the picture is across.
    std::int32_t pixels = 2048;
};

struct Picture {
    std::int32_t across = 0;
    // Red, green and blue for each pixel, row by row from the top.
    std::vector<std::uint8_t> rgb;
};

// The land as it would look from above: coloured by height, paler and
// yellower where little rain falls, shaded as if lit from the north-west,
// with the sea, the lakes, and the rivers that are big enough to see at this
// size. `rain` is how much falls on each square in a year, in metres.
[[nodiscard]] Picture relief(const Grid& grid, std::span<const float> ground, const Flow& flow,
                             std::span<const float> rain, const Frame& frame);

// How much land drains through each place: brighter is more.
[[nodiscard]] Picture drainage(const Grid& grid, std::span<const float> ground, const Flow& flow,
                               const Frame& frame);

// What the land was made from: the plates, with land lighter than sea, and
// how fast the land rises in red and sinks in blue.
[[nodiscard]] Picture sketched(const Grid& grid, const Sketch& sketch, const Frame& frame);

// The ground the game makes from a map, as it would look from above: lit and
// coloured as `relief` is, with the sea, and nothing else. Each pixel is the
// ground as it is in blocks the size of the pixel.
[[nodiscard]] Picture ground(const world::MapLand& land, const Frame& frame);

// What a map says of each square besides its height: what shaped it, green
// for running water, pale blue for ice and sand for what was laid down, and
// brighter the higher its ridges stand over its water.
[[nodiscard]] Picture shaping(const Grid& grid, const world::Map& map, const Frame& frame);

// What a map says is at the surface of each square: what water laid down in
// yellow, a soft bed in tan and a hard one in dark brown, and the rock under
// the beds in grey.
[[nodiscard]] Picture rocks(const Grid& grid, const world::Map& map, const Frame& frame);

[[nodiscard]] bool save(const Picture& picture, const char* path);

} // namespace mapgen
