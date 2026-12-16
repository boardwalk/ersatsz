#pragma once

#include "world/dungeon.h"
#include "world/made_dungeon.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <vector>

// Sites: places in the land of a map where something is put.
//
// There is one kind so far: a dungeon under the ground, come into down a
// cutting (see world/made_dungeon.h), with a tower beside the cutting that
// can be seen from far off. It is found by looking at places on rings round
// a cell, and is put where the ground is level enough for the cutting, with
// no wall of the beds across it, and where the top of the tower can be seen
// from the cell. The dungeon's envelope is put far enough down that there
// is ground over all of it, hollows of the beds and all; the cutting goes
// down to it from the ground at its west end, as far as that takes.
//
// Everything about a site is in whole numbers and goes by the land alone, so
// the same land gives the same site on every machine.
namespace world {

struct Site {
    // The dungeon's envelope, and how it is come into.
    Box envelope;
    Cutting cutting;
    // The tower: boxes of stone, from the lowest up.
    std::vector<Box> tower;
};

// A site for a dungeon of the usual size near a cell of the land of a map,
// a few hundred metres off. Nothing if no place that was looked at would do.
[[nodiscard]] std::optional<Site> site_near(const Land& land, Cell near);

// Puts a site into a level in the land of a map: the dungeon made from
// `seed` under it, with its spaces, portal and locks; the tower; and a hole
// in the land's surface over the cutting. The level's own start is kept;
// its circuit becomes the dungeon's, which begins on the ground at the top
// of the cutting. Gives back the dungeon as it was made.
MadeDungeon add_site(Dungeon& level, const Site& site, std::uint64_t seed);

// The seed of the dungeon of a site: from where it is.
[[nodiscard]] std::uint64_t site_seed(const Site& site);

} // namespace world
