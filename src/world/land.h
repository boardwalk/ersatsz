#pragma once

#include "world/dungeon.h"
#include "world/pieces.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <vector>

// A made-up land, to try the shapes of ground on and to look a long way
// across.
//
// The land has a definition: how high the ground is at every corner of the
// grid, and what is hollowed out of it or built on to it after that. Whatever
// is wanted of the land is made from the definition: the pieces that are
// stood on, for the part of the world where someone is, and the surface that
// is drawn, for as far as can be seen, in blocks that are bigger the further
// off they are. The definition here is invented, mountains and hills and
// rolling ground with a mound in it, a cave into the mound and an arch of
// stone standing near by, and is the same every time and on every machine:
// it is all whole numbers.
namespace world {

// How high the ground is at the corner of cell (x, anything, z), in steps
// above sea level, for the land that is centred on `centre`. Once round the
// world it is the same again.
//
// `block` is how many cells apart the heights asked for are. Whatever rises
// and falls over less than twice that cannot be told from heights that far
// apart, and is left out, at its middle height.
[[nodiscard]] std::int32_t land_height(Cell centre, std::int32_t x, std::int32_t z,
                                       std::int32_t block);

// One solid stretch of a column of ground.
struct Layer {
    // Where it starts, in cells: level. The lowest layer of a column goes
    // down for ever, and its bottom says so with `kDeep`.
    std::int32_t bottom = 0;
    // How high its top is at each corner, in steps above sea level:
    // north-west, north-east, south-west, south-east. Nowhere below its
    // bottom.
    std::array<std::int32_t, 4> tops{};
    Surface surface = Surface::Grass;
};
constexpr std::int32_t kDeep = -1'000'000'000;

// The ground that stands on one square of the grid: layers of solid, lowest
// first, with air between and above them.
struct Column {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t across = 0;
    std::vector<Layer> layers;
};

// The column on the square `block` cells across whose north-west corner is
// at cell (x, anything, z). Both are multiples of `block`. What is hollowed
// out of the land only shows in blocks of 4 m or less.
[[nodiscard]] Column land_column(Cell centre, std::int32_t x, std::int32_t z, std::int32_t block);

// The most sizes of block a land is drawn in: the last reaches 786 km, which
// is well inside the open air that world::air_above declares.
constexpr std::int32_t kMostLandLevels = 14;

// The square of a land that is drawn at one size of block: its north-west
// corner, how many blocks it is across each way, and how many cells a block
// is. Level 0 is the nearest and finest, and each level after it has blocks
// twice the size and reaches twice as far. Each sits on the corners of the
// blocks of the next.
struct LandLevel {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t blocks = 0;
    std::int32_t block = 0;
};
[[nodiscard]] LandLevel land_level(const Land& land, std::int32_t level);

// A level in the made-up land: what there is to stand on for `reach` cells
// each way from its centre, as blocks of ground `block` cells on a side, with
// its cave as a space and somewhere to start. Both `reach` and `block` are
// whole numbers of metres, `block` goes into 4 m, and the centre is on a
// corner of blocks twice that size. It is drawn as the land's surface,
// `levels` sizes of block deep, and no more than kMostLandLevels.
[[nodiscard]] Dungeon trial_land(Cell centre, std::int32_t reach, std::int32_t block,
                                 std::int32_t levels);

// Whether a point is in the solid ground of the land that a level is part
// of, as that ground is drawn: in the blocks of whichever size it is drawn in
// there. Where nothing of the land is drawn, there is no ground.
[[nodiscard]] bool in_ground(const Land& land, const Position& point);

} // namespace world
