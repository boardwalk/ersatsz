#pragma once

#include "places/find.h"
#include "places/trail.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <string_view>
#include <vector>

// Spots: where on the land something of a kind could be put, and what
// putting it there would cost.
//
// What is to be put says what it needs: how much room, how level, and how
// high it stands, which is what it is noticed by. All the kinds that are
// asked for are looked for at once, and everywhere there is room for one is
// given, with each cost by itself. Which is best is for whoever asked to
// say (assets/planner.luau). Whether one can be walked to takes long to
// work out, and is asked of a spot by itself (places/site.h).
namespace places {

// A kind of thing that is put on the land, and what it needs.
struct Kind {
    std::string_view name;
    // How big a room it is put in, east and south, in cells.
    world::Cell room;
    // How much the ground over the room may rise and fall, in steps.
    std::int32_t uneven = 0;
    // How high it stands over the highest ground there, in cells.
    std::int32_t high = 0;
    // Whether the way into it comes from the west.
    bool from_west = false;
};

// The kind of a name, if there is one: "dungeon" is the only one so far.
[[nodiscard]] const Kind* kind_of(std::string_view name);

struct Spot {
    const Kind* kind = nullptr;
    Room room;
    // For how many seconds it would be noticed not to have been there: see
    // noticed.
    float noticed = 0.0F;
    // Whether its top is in sight from where it was looked for, and
    // whether the way into it is on that side.
    bool seen = false;
    bool faces = false;
};

// What to look for spots with, which is all that looking needs: it can be
// done wherever the caller likes, since it takes a while.
struct Search {
    world::Land land;
    std::vector<const Kind*> kinds;
    // Where they are looked for from, and how far off, in cells.
    world::Cell from;
    std::int32_t nearest = 0;
    std::int32_t furthest = 0;
    // What there is already, which they are to be clear of; and where
    // players have been and are.
    std::vector<world::Box> taken;
    Remembered remembered;

    // A kind at a time, each in the order find gives them.
    [[nodiscard]] std::vector<Spot> look() const;
};

} // namespace places
