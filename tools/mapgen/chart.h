#pragma once

#include "flow.h"
#include "grid.h"
#include "ice.h"
#include "land/map.h"

#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// Finds what shaped each square: water, ice, or at least `least_laid` metres of
// sediment. `rock` is the height of the rock's surface.
[[nodiscard]] std::vector<land::Map::ShapedBy>
find_shaping(const Grid& grid, std::span<const float> ground, const Flow& flow,
             const IceSettings& ice, std::span<const float> rock, float least_laid);

struct MapSettings {
    std::uint64_t seed = 1;
    // Rivers on the map have at least this much `Flow::area`.
    float least_area = 5.0e9F;
    // The height of a square's ridges, relative to the height differences
    // around it.
    float relief = 3.0F;
    std::span<const land::Map::ShapedBy> shaped;
    // The height the old rock would have without erosion, the height of the
    // rock now, and the depth of its beds below `top`, in metres.
    std::span<const float> top;
    std::span<const float> rock;
    std::span<const float> cover;
    // Metres a year.
    std::span<const float> rain;
    // True metres in a metre of the beds: see `compute_height_scale`.
    float bed_scale = 1.0F;
};

[[nodiscard]] land::Map make_map(const Grid& grid, std::span<const float> ground, const Flow& flow,
                                 const MapSettings& charting);

} // namespace mapgen
