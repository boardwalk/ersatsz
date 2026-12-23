#pragma once

#include "grid.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// Water takes the steepest way down, fills hollows until they spill, and always
// reaches the sea. Hollows that hold water are lakes.
struct Flow {
    // 1 for squares under the open sea. Low ground that is cut off from it is a
    // hollow.
    std::vector<std::uint8_t> sea;
    // The next square, one of the eight neighbours, or the square itself in the
    // sea. In a hollow it leads to the way out, even uphill.
    std::vector<Index> to;
    // Every square, after the one its water goes to.
    std::vector<Index> order;
    // The square metres that drain through a square, multiplied by their rain
    // in metres a year.
    std::vector<float> area;
    // The height of the lake or the sea over a square, or of the ground.
    std::vector<float> level;
    // The first hollow that a square drains into, or 0 for none.
    std::vector<Index> hollow;
    // The lowest square of each hollow. Number 0 is not a hollow.
    std::vector<Index> bottoms;
    // For each hollow, the first hollow of its lake. Hollows that are full to
    // the pass between them are one lake.
    std::vector<Index> lake;
};

// `ground` is in metres above the sea, and some of it has to be sea. `rain` is
// in metres a year.
[[nodiscard]] Flow compute_flow(const Grid& grid, std::span<const float> ground,
                                std::span<const float> rain);

} // namespace mapgen
