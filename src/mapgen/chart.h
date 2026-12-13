#pragma once

#include "mapgen/flow.h"
#include "mapgen/grid.h"
#include "world/map.h"

#include <cstdint>
#include <span>

namespace mapgen {

// The map that is kept, from the land as it ended up and where its water
// goes. A river is put on the map from where at least `least_area` square
// metres of land drain through it, counted as `Flow::area` counts it.
[[nodiscard]] world::Map chart(const Grid& grid, std::span<const float> ground, const Flow& flow,
                               std::uint64_t seed, float least_area);

} // namespace mapgen
