#pragma once

#include "world/level.h"
#include "world/position.h"

// A small dungeon placed by hand, with a field over it. Tests use it a lot.
namespace dungeon {

// Crosses sectors to the east and down, so that tests cover that.
constexpr world::Cell kFirstDungeonBase(1992, 0, -824);

[[nodiscard]] world::Level make_first_dungeon(world::Cell base);

} // namespace dungeon
