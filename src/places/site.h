#pragma once

#include "dungeon/made.h"
#include "places/find.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <vector>

// Sites: places in the land of a map where something is put.
//
// There is one kind so far: a dungeon under the ground, come into down a
// cutting (see dungeon/made.h), with a tower beside the cutting that
// can be seen from far off. It is made to fit room that has been found for
// it (places/find.h), and only where the ground is level enough for the
// cutting, with no wall of the beds across it. The dungeon's envelope is put
// far enough down that there is ground over all of it, hollows of the beds
// and all; the cutting goes down to it from the ground at its west end, as
// far as that takes.
//
// Everything about a site is in whole numbers and goes by the land alone, so
// the same land gives the same site on every machine.
namespace places {

struct Site {
    // The dungeon's envelope, and how it is come into.
    world::Box envelope;
    dungeon::Cutting cutting;
    // The tower: boxes of stone, from the lowest up.
    std::vector<world::Box> tower;

    bool operator==(const Site&) const = default;
};

// Whether a site is one that could have been found: somewhere in the
// world, its envelope no bigger than a dungeon is made in, its cutting no
// longer than one is dug, and its tower a few boxes of a size to be a
// tower's. What is told of a site by another machine, or read back, is
// not made into anything until it is.
[[nodiscard]] bool sound(const Site& site);

// What of a site stands over the ground, seen from above: the cutting and
// its walls, and the tower. Only how far they reach east and south counts.
// Nobody walks through them. The block of stone the way out leads to is low
// enough to step off, and is not among them.
[[nodiscard]] std::vector<world::Box> site_marks(const Site& site);

// All that a site takes up, seen from above, dungeon and all; only how far
// it reaches east and south counts.
[[nodiscard]] world::Box site_extent(const Site& site);

// How high the tower stands over the highest ground under it, in cells.
constexpr std::int32_t kTowerHigh = 84;

// How much room to find for a site of the usual size, in cells: enough for
// its cutting on ground that rises a little.
[[nodiscard]] world::Cell room_for_site();

// The site that fits in a room on the land of a map, all that it takes up
// within it: nothing if the ground there will not do.
[[nodiscard]] std::optional<Site> site_in(const world::Land& land, const Room& room);

// The way on foot to the top of a site's cutting from a cell, round the
// marks of every site in `marks` and of this one: nothing if there is none
// that keeps within 150 m of either end.
[[nodiscard]] std::optional<std::vector<world::Position>>
way_to(const world::Land& land, world::Cell from, const Site& site,
       const std::vector<world::Box>& marks);

// The dungeon of a site, made from `seed`: as made_dungeon makes it, with
// the tower among its pieces.
[[nodiscard]] dungeon::MadeDungeon made_site(const Site& site, std::uint64_t seed);

// What of a site is seen from outside it: its cutting, the block its way
// out leads to and its tower, as made_site has them, and nothing of what
// is under the ground.
[[nodiscard]] world::Level site_outside(const Site& site);

// Puts the spaces of a dungeon among those of a level: those with a roof
// over them after the level's own that have, and those open to the sky
// last, the level's and then the dungeon's.
void add_spaces(world::Level& level, const world::Level& dungeon);

// The seed of the dungeon of a site: from where it is.
[[nodiscard]] std::uint64_t site_seed(const Site& site);

} // namespace places
