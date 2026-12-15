#pragma once

#include "world/position.h"

#include <cstddef>
#include <vector>

// The roofed places of the world: the rooms and passages that pieces enclose.
//
// Pieces say where the world is solid. A space says where it is hollow under a
// roof, and which of that hollow belongs together as one place to be in.
// Nothing collides with a space; it is there to answer "where am I?", which
// is what decides how much of the world a player is shown. Whatever is in no
// space is under the open sky.
namespace world {

// A space that a view may be cut into is made of no more boxes than this:
// it is as many as the drawing of a place takes.
constexpr std::size_t kMostSpaceBoxes = 16;

struct Space {
    // The air of the space: whatever is in any of these.
    std::vector<Box> boxes;
    // A space that is everywhere, whatever its boxes say: the open air over
    // land that has no edge, which goes on further than a box can say.
    bool everywhere = false;
};

// Whether a point is in the space, or within `margin` metres of it.
[[nodiscard]] bool inside(const Space& space, const Position& point, float margin = 0.0F);

// The air above a level top, as a box: from the top of `ground` upwards and
// outwards, far further than anything is ever seen from. It stands for all
// the air there is over the ground.
[[nodiscard]] Box air_above(const Box& ground);

// Adds to `boxes` the parts of `box` that are outside `hollow`. What is below
// and above the hollow comes off first, as whole slabs.
void add_without(std::vector<Box>& boxes, const Box& box, const Box& hollow);

} // namespace world
