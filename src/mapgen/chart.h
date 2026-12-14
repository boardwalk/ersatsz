#pragma once

#include "mapgen/flow.h"
#include "mapgen/grid.h"
#include "mapgen/ice.h"
#include "world/map.h"

#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// What gave each square its shape. Where at least `least_laid` metres of
// what water laid down lie on the rock, or water stands in a lake, or it is
// the sea, the ground is what was laid down; where the ice lay, and no such
// depth has been laid since, it is as the ice left it; and everywhere else
// running water cut it. `rock` is how high the surface of the rock is under
// each square.
[[nodiscard]] std::vector<world::Map::Shaped>
shaped_by(const Grid& grid, std::span<const float> ground, const Flow& flow, const IceSettings& ice,
          std::span<const float> rock, float least_laid);

struct Charting {
    std::uint64_t seed = 1;
    // A river is put on the map from where at least this many square metres
    // of land drain through it, counted as `Flow::area` counts it.
    float least_area = 5.0e9F;
    // How high the ridges inside a square stand over its water, against how
    // far the squares round it stand above or below it. The grid has one
    // height for a square, the height of the stream that runs through it:
    // the land between that stream and the next is higher, and by more the
    // steeper the country.
    float relief = 3.0F;
    // What gave each square its shape.
    std::span<const world::Map::Shaped> shaped;
    // The rock under each square, in metres: how high the top of the old
    // rock would stand, how high the rock's surface is, and how far down
    // from the old top the rock is in beds.
    std::span<const float> top;
    std::span<const float> rock;
    std::span<const float> cover;
    // How much rain falls on each square in a year, in metres.
    std::span<const float> rain;
    // How many true metres a metre of the beds' own measure is.
    float bed_scale = 1.0F;
};

// The map that is kept, from the land as it ended up and where its water
// goes.
[[nodiscard]] world::Map chart(const Grid& grid, std::span<const float> ground, const Flow& flow,
                               const Charting& charting);

} // namespace mapgen
