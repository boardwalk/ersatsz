#pragma once

#include "grid.h"

#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// In metres a year. Winds bring it from the sea and lose it over land: see
// docs/terrain-generation.md.
[[nodiscard]] std::vector<float> compute_rain(const Grid& grid, std::span<const float> ground);

} // namespace mapgen
