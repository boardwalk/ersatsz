#pragma once

#include "mapgen/grid.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

// Where the water goes.
//
// Rain that falls on a square of land runs to whichever of the squares round
// it is most steeply downhill, and so on down to the sea. A square with
// nothing lower round it is the bottom of a hollow. A hollow fills until it
// spills over the lowest way out, and its water goes on from there: so every
// square of land drains to the sea in the end, and a hollow that is deep
// enough holds a lake.
//
// The water of a hollow is taken from its bottom up to the way out along the
// squares it would have run down, and over: so the whole of it crosses the
// brim, and can cut the brim down.
struct Flow {
    // Whether each square is under the sea: at or below its level, and joined
    // to open sea by squares that are. Ground that has sunk below the sea
    // with land all round it is not sea but a hollow like any other, and
    // fills with fresh water to its brim.
    std::vector<std::uint8_t> sea;
    // The square each square's water goes to next, always one of the eight
    // round it. From the bottom of a hollow that is uphill, towards the way
    // out. For the sea, itself.
    std::vector<Index> to;
    // Every square, each one after the square its water goes to.
    std::vector<Index> order;
    // How much water runs through each square: the land that drains through
    // it, itself included, in square metres, each square of it counted for
    // more or less as it has more or less than a metre of rain a year.
    std::vector<float> area;
    // How high the water stands on each square, in metres above the sea: the
    // surface of the lake for a square under a lake, the surface of the sea
    // for one under the sea, and the ground for any other.
    std::vector<float> level;
    // Which hollow each square drains into first: nothing for those that
    // run down to the sea without meeting one.
    std::vector<Index> hollow;
    // The bottom of each hollow, by its number. The first is not a hollow
    // and has no bottom.
    std::vector<Index> bottoms;
    // The lake each hollow is part of, by the number of one of the hollows
    // in it. Where a hollow spills into another whose water already stands
    // as high as the way between them, the two are one lake.
    std::vector<Index> lake;
};

// `ground` is how high each square is, in metres above the sea. Some of it
// has to be at or below the sea.
// `rain` is how much rain falls on each square in a year, in metres.
[[nodiscard]] Flow route(const Grid& grid, std::span<const float> ground,
                         std::span<const float> rain);

} // namespace mapgen
