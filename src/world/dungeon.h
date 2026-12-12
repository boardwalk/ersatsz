#pragma once

#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <cstddef>
#include <vector>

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
namespace world {

struct Dungeon {
    std::vector<Piece> pieces;
    // The rooms and passages: every hollow with a roof over it. The trench
    // and the shaft are not among them. Like the field, they are under the
    // open sky.
    std::vector<Space> spaces;
    // The open air: all the air over the field, and the hollows that are
    // open to it, which are the trench and the shaft. It is one more place
    // to be in, with the sky for a roof.
    Space sky;
    // Where a player's feet start.
    Position start;
    // Places to stand, in order, that lead from the start to the gold and back
    // to the start by another way. Tests walk it to prove that the way is
    // open.
    std::vector<Position> circuit;
    // How many of the circuit's places it takes to reach the gold.
    std::size_t places_to_gold = 0;
};

// Where the dungeon is in the world: `base` is level with sea level in the
// dungeon's own terms, near the north-west corner of its start room. This
// base puts the pit across the line between two sectors and the way down
// across sea level, a few sectors from home, so that walking through it
// crosses sectors east and down.
constexpr Cell kFirstDungeonBase(1992, 0, -824);

[[nodiscard]] Dungeon first_dungeon(Cell base);

} // namespace world
