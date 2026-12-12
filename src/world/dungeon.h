#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <cstddef>
#include <vector>

// The first place to run and jump around in, placed by hand: a start room, a
// corridor with a hurdle and a ramp down, a pit crossed on stepping stones or
// by its ramps, a descent by big steps or by a long ramp, and a lower room
// with three pillars, the last topped with gold. It is open to the sky, so
// nothing hides the view from above.
namespace world {

struct Dungeon {
    std::vector<Piece> pieces;
    // Where a player's feet start.
    Position start;
    // Places to stand, in order, that lead from the start to the gold and back
    // to the start by another way. Tests walk it to prove that every jump can
    // be made and every ramp walked.
    std::vector<Position> circuit;
    // How many of the circuit's places it takes to reach the gold.
    std::size_t places_to_gold = 0;
};

// Where the dungeon is in the world: `base` is its north-west corner at the
// height of sea level in its own terms. This base puts the pit across the
// line between two sectors and the descent across sea level, a few sectors
// from home, so that walking through it crosses sectors east and down.
constexpr Cell kFirstDungeonBase(1992, 0, -824);

[[nodiscard]] Dungeon first_dungeon(Cell base);

} // namespace world
