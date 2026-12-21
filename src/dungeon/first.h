#pragma once

#include "world/level.h"
#include "world/position.h"

// The first place to explore, placed by hand: a field with a dungeon under it.
//
// On the surface a trench with a ramp leads down into the start room, and a
// shaft with a kerb round it drops straight into the pit room: a quick way in
// and no way out. Below, a corridor with a hurdle leads from the start room to
// the pit room, which is crossed on stepping stones or through the pit by its
// ramps. Three ways go on down from there to the lower room, where three
// pillars lead up to the gold: a passage of big steps, a passage with a long
// ramp, and a low tunnel from the floor of the pit that runs under the pit
// room's far bank.
//
// It is all solid rock except for those hollows, so everything below has
// walls and a roof.
namespace dungeon {

// Where the dungeon is in the world: `base` is level with sea level in the
// dungeon's own terms, near the north-west corner of its start room. This
// base puts the pit across the line between two sectors and the way down
// across sea level, a few sectors from home, so that walking through it
// crosses sectors east and down.
constexpr world::Cell kFirstDungeonBase(1992, 0, -824);

[[nodiscard]] world::Level first_dungeon(world::Cell base);

} // namespace dungeon
