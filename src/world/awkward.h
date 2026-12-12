#pragma once

#include "world/dungeon.h"
#include "world/position.h"

#include <string>
#include <vector>

// Small dungeons made to be awkward to draw. Nobody plays them: they are
// there so that the way dungeons are shown can be checked against shapes that
// would break a way of showing them that only suited tidy ones. Rooms lie on
// top of one another, wrap round one another, and have doorways that face
// each other; ceilings change height; things stand in doorways; ramps lie
// against walls and against one another; pieces are pushed through the
// floor, the walls and each other.
namespace world {

struct Awkward {
    std::string name;
    Dungeon dungeon;
};

[[nodiscard]] std::vector<Awkward> awkward_dungeons(Cell base);

} // namespace world
