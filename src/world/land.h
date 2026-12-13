#pragma once

#include "world/dungeon.h"
#include "world/map.h"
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
// rolling ground with two mounds in it, a cave into each and two arches of
// stone, and is the same every time and on every machine: it is all whole
// numbers. The second mound is in the next sector east and south of the
// first, and the second arch stands on the line between two sectors.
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

// The same for any land: the made-up land centred on `land.centre`, or the
// land of `land.map`, which is how high the map says the ground is at the
// middle of each of its squares and smoothly between them. A map's heights
// are above the sea whatever the land's centre.
[[nodiscard]] std::int32_t land_height(const Land& land, std::int32_t x, std::int32_t z,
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
    // As high as its top can be anywhere, in steps: the floor of a hollow
    // that is over it. `kHigh` if nothing is.
    std::int32_t lid = kHigh;
    Surface surface = Surface::Grass;

    static constexpr std::int32_t kHigh = 1'000'000'000;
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

// The same for any land. The land of a map has no hollows in it. Where it is
// under the sea its column is water, level with the sea, to be looked at and
// for now to be stood on: there is nothing yet that is swum in.
[[nodiscard]] Column land_column(const Land& land, std::int32_t x, std::int32_t z,
                                 std::int32_t block);

// The most sizes of block a land is drawn in: the last reaches 786 km, which
// is well inside the open air that world::air_above declares.
constexpr std::int32_t kMostLandLevels = 14;

// The square of a land that is drawn at one size of block, when the land is
// drawn round the cell `round`: its north-west corner, how many blocks it is
// across each way, and how many cells a block is. Level 0 is the nearest and
// finest, and each level after it has blocks twice the size and reaches
// twice as far. Each sits on the corners of the blocks of the next, and
// moves eight of its own blocks at a time as `round` moves. A land drawn at
// one size of block does not move: it is drawn round its own centre.
struct LandLevel {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t blocks = 0;
    std::int32_t block = 0;

    friend constexpr bool operator==(const LandLevel&, const LandLevel&) = default;
};
[[nodiscard]] LandLevel land_level(const Land& land, std::int32_t level, Cell round);

// The pieces of a land's ground on a rectangle of cells, as blocks of the
// land's own size: from the corner of cell (x, anything, z), which is a
// corner of blocks, for whole numbers of blocks each way. They go down to a
// few metres under the lowest place in the rectangle.
[[nodiscard]] std::vector<Piece> land_ground(const Land& land, std::int32_t x, std::int32_t z,
                                             std::int32_t across_x, std::int32_t across_z);

// A level in the made-up land, with its caves as spaces, its arches as
// pieces, and somewhere to start. Its ground is blocks `block` cells on a
// side, which goes into 4 m, and the centre is on a corner of blocks four
// times that size. It is drawn as the land's surface, `levels` sizes of block
// deep and no more than kMostLandLevels, the first reaching `reach` cells
// each way.
//
// With more than one level, the level has no ground among its pieces: the
// ground is made where it is wanted, with land_ground. With one, it is a
// stretch of land with nothing round it, `reach` cells each way from the
// centre, and its ground is the first of its pieces.
[[nodiscard]] Dungeon trial_land(Cell centre, std::int32_t reach, std::int32_t block,
                                 std::int32_t levels);

// A level in the land of a map, with nothing in it but the ground and
// somewhere to start: on the ground at the cell (start.x, anything, start.z).
// Its ground is blocks `block` cells on a side, made where it is wanted with
// land_ground, and it is drawn `levels` sizes of block deep, the first
// reaching `reach` cells each way. The map has to outlast the level.
[[nodiscard]] Dungeon mapped_land(const Map& map, Cell start, std::int32_t reach,
                                  std::int32_t block, std::int32_t levels);

// Whether a point is in the solid ground of the land that a level is part
// of, as that ground is drawn round the cell `round`: in the blocks of
// whichever size it is drawn in there. Where nothing of the land is drawn,
// there is no ground.
[[nodiscard]] bool in_ground(const Land& land, Cell round, const Position& point);

} // namespace world
