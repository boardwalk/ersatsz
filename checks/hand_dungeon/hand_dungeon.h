#pragma once

#include "world/level.h"
#include "world/position.h"

namespace check {

// Makes a small dungeon that was placed by hand, with a field over it. It has ramps, steps,
// a pit and a tunnel for the simulation's checks, and spaces for those of dungeons.
[[nodiscard]] world::Level make_hand_dungeon(world::Cell base);

} // namespace check
