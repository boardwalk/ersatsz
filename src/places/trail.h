#pragma once

#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <vector>

// Where players have been, and what they would notice.
//
// A player's trail is where their feet were, a second at a time: each time
// they go more than twenty metres from where they last were, somewhere new
// is begun, and until then they stay there. Which way they looked is not
// kept, so they are taken to have looked all round for as long as they were
// anywhere. It is kept with the player, and shows how they went through the
// world as well.
//
// Something tall put down where a player had it in sight, near enough to
// stand out, they might notice had not been there: the more so the longer
// they had it in sight, the more lately, and most of all if they have it
// in sight as it is put down. So places are put first where they would be
// noticed least, and where they would not be noticed at all if there are
// any. Everything here is in seconds of the player's play.
namespace places {

// Somewhere a player has been: where their feet were when they came, as a
// cell; how many seconds they had played by then; and for how many seconds
// they stayed within twenty metres of it.
struct Stay {
    world::Cell at;
    std::uint32_t arrival_seconds = 0;
    std::uint32_t seconds = 0;
};

struct Trail {
    // How many seconds the player has played.
    std::uint32_t seconds_played = 0;
    std::vector<Stay> stays;
};

// How high a player's eye is over their feet, in metres.
constexpr float kEye = 1.6F;

// Nothing stands out further than this from anyone, in cells: 4 km.
constexpr std::int32_t kStandsOutWithin = 8000;

// Adds a second of play to a trail, with the feet at `feet`.
void walked(Trail& trail, const world::Position& feet);

// Whether the cell `to` can be seen from an eye over the cell `from`, `eye`
// metres high: whether the line to it is over the ground all the way, as
// looked at every 32 m.
[[nodiscard]] bool in_sight(const world::Land& land, world::Cell from, float eye, world::Cell to);

// Somewhere a player has been, or is, and how much it counts for, as
// seconds there now: a second there long ago counts for less than one, and
// being there now for a great many.
struct Seen {
    world::Cell at;
    float seconds = 0.0F;
};
using Remembered = std::vector<Seen>;

// Adds to what is remembered where a player has been within `reach` cells
// of a cell, seen from above, as long as they would remember it. Stays in
// the same 64 m of the land, at about the same height, are put together, so
// that going to and fro for an hour is no more to look through than once.
void remember(Remembered& remembered, const Trail& trail, world::Cell near, std::int32_t reach);
// Adds where a player is now.
void remember_now(Remembered& remembered, const world::Position& feet);

// How much something put down on the land of a map would be noticed, its top
// at the cell `top` and `high` cells over the ground: for how many seconds,
// as remembered, its top was in sight from near enough to stand out, and
// not from under the ground.
[[nodiscard]] float noticed(const world::Land& land, const Remembered& remembered, world::Cell top,
                            std::int32_t high);

} // namespace places
