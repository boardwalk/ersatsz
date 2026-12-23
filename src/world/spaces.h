#pragma once

#include "world/position.h"

#include <cstddef>
#include <vector>

namespace world {

// Air that belongs together as one place, such as a room.
struct Space {
    std::vector<Box> boxes;
    // For open air without an edge.
    bool is_everywhere = false;
};

// Also true within `margin` metres of the space.
[[nodiscard]] bool is_inside(const Space& space, const Position& point, float margin = 0.0F);

// Goes much further than anyone can see.
[[nodiscard]] Box get_air_above(const Box& ground);

// Adds the parts of `box` that are outside `hollow`.
void add_parts_outside(std::vector<Box>& boxes, const Box& box, const Box& hollow);

} // namespace world
