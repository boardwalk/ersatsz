#pragma once

#include "mapgen/grid.h"

#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// How much rain falls on each square in a year, in metres.
//
// Rain comes off the sea on the wind. The winds blow along the lines of
// latitude, as the great winds of a turning world do: from the east near the
// warm middle, from the west half way to the cold edge, from the east again
// beyond. Air that has crossed the sea is wet. Over land it rains itself
// dry, slowly on the level and fast where it is pushed up over high ground,
// and the far side of the high ground gets little. Besides that, some
// latitudes are wetter than others whatever the land: wet along the middle
// of the world, dry a third of the way out, wet again beyond.
//
// It is worked out on squares some tens of kilometres across whatever the
// grid, since rain does not know about anything finer.
[[nodiscard]] std::vector<float> rainfall(const Grid& grid, std::span<const float> ground);

} // namespace mapgen
