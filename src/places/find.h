#pragma once

#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <vector>

// Finding room on the land for something to be put.
//
// Looking for room, seeing whether it will do, and putting something there
// are apart. This knows nothing of what the room is for: only how big it is
// to be, how level, and how far off. Whether something there would be
// noticed is asked of places/trail.h, and whether it can be walked to of
// land/walk.h, by whoever chooses among the rooms found; and what is chosen
// is then made to fit that room and put there.
//
// Everything here is in whole numbers and goes by the land alone, so the
// same land gives the same rooms on every machine.
namespace places {

// Things are kept this far apart, in cells: 8 m.
constexpr std::int32_t kApart = 16;

struct Wanted {
    // Where it is looked for from, and how far off the middle of the room
    // is to be, seen from above, in cells.
    world::Cell from;
    std::int32_t nearest = 0;
    std::int32_t furthest = 0;
    // How big the room is, east and south, in cells.
    world::Cell size;
    // How much the ground over it may rise and fall, in steps.
    std::int32_t uneven = 0;
};

// Somewhere there is room: a rectangle of the land, seen from above, its
// corner on the corners of blocks of up to 4 m, and the lowest and highest
// the ground is over it, in steps, as looked at every 16 m.
struct Room {
    world::Box over;
    std::int32_t low = 0;
    std::int32_t high = 0;
};

// Rooms on the land of a map, each at least kApart clear of everything in
// `taken`, seen from above: the levelest first, and of those as level as
// each other, as on level land, as chance has it, by where they are. They
// are found at places on rings, 64 in all, and one may lie over another.
[[nodiscard]] std::vector<Room> find(const world::Land& land, const Wanted& wanted,
                                     const std::vector<world::Box>& taken);

} // namespace places
