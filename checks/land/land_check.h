#pragma once

#include "world/level.h"
#include "world/position.h"

#include <optional>

namespace landcheck {

// Checks that the edges of the land's triangles match: inside a tile, between
// tiles, and between block sizes. Prints a line for each size.
bool check_land_surface(const world::Land& land);

// Checks the map's land with a first player's places in it, and that a character
// put at the start does not fall through. False without a map.
bool check_world_land(const char* map_path, std::optional<world::Cell> start, int block,
                      int levels);

} // namespace landcheck
