#pragma once

#include "world/dungeon.h"

namespace client {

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
// drawn: that the surface the world gives for the ground, world::land_faces,
// is triangle for triangle the nearest blocks' tiles.
//
// Round the land's holes the surface is meant to have an edge: edges along
// the sides of a hole are counted apart, and allowed.
//
// Says what it found for each size of block, and returns whether all of it
// was right.
bool check_land_surface(const world::Land& land);

// The same for the land of the map at `map_path`, as the world scene has it
// from `start`: or from where that scene starts, if `start` is nothing, with
// the site that is put near there and the hole over its way in. And that a
// character put at the start is held up by that ground, and does not fall
// through it; and that a bot can go down into the site's dungeon from the
// ground, round it and out by its way out. False if there is no such map, or
// no site.
bool check_world_land(const char* map_path, std::optional<world::Cell> start, int block,
                      int levels);

} // namespace client
