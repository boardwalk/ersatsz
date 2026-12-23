#pragma once

#include "world/level.h"
#include "world/position.h"

#include <optional>

namespace landcheck {

// Checks that what is drawn of a land is one surface with no gaps in it.
//
// It makes every tile of the land as the game does, drawn round the land's
// centre, and looks at the edges of the triangles. Inside a tile every edge
// has to have its opposite, both as the tile is near and in its far form:
// see render::FarForm. Where two tiles of one size meet, the edges of the
// one along the line between them have to be the edges of the other, near
// and far. And where one size of block gives way to the next, the far form
// of the one has to come to the same ground along the line as the next size
// has there.
//
// For the land of a map it also checks that what is stood on is what is
// drawn: that the surface the world gives for the ground, land::make_ground_faces,
// is triangle for triangle the nearest blocks' tiles.
//
// Round the land's holes the surface is meant to have an edge: edges along
// the sides of a hole are counted apart, and allowed.
//
// Says what it found for each size of block, and returns whether all of it
// was right.
bool check_land_surface(const world::Land& land);

// The same for the land of the map at `map_path`, as the world scene has it
// for a first player in a world where nothing has been placed yet, who
// comes in at `start`, or where that scene starts if `start` is nothing:
// with the sites that are placed ahead of them and the holes over their
// ways in: the land as the map makes it, not made level. And that a
// character put at the start is held up by that ground, and does not fall
// through it. False if there is no such map.
bool check_world_land(const char* map_path, std::optional<world::Cell> start, int block,
                      int levels);

} // namespace landcheck
