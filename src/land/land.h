#pragma once

#include "land/map_land.h"
#include "world/level.h"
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
// numbers. Where it goes on without an edge it also has a slab, a boulder and
// a ramp lying loose a little north of its centre, which are on no grid. The second mound is in the
// next sector east and south of the first, and the second arch stands on the line between two
// sectors.
namespace land {

// How high the ground is at the corner of cell (x, anything, z), in steps
// above sea level, for the land that is centred on `centre`. Once round the
// world it is the same again.
//
// `block` is how many cells apart the heights asked for are. Whatever rises
// and falls over less than twice that cannot be told from heights that far
// apart, and is left out, at its middle height.
[[nodiscard]] std::int32_t land_height(world::Cell centre, std::int32_t x, std::int32_t z,
                                       std::int32_t block);

// The same for any land: the made-up land centred on `land.centre`, or the
// land of a map, `land.map`, which has valleys where the map's water runs
// and smaller valleys between: see land/map_land.h. A map's heights are
// above the sea whatever the land's centre.
[[nodiscard]] std::int32_t land_height(const world::Land& land, std::int32_t x, std::int32_t z,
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
    world::Surface surface = world::Surface::Grass;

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
[[nodiscard]] Column land_column(world::Cell centre, std::int32_t x, std::int32_t z,
                                 std::int32_t block, bool hollows = true);

// The same for any land. Where the land of a map is under the sea its column
// is water, level with the sea, to be looked at and for now to be stood on:
// there is nothing yet that is swum in.
//
// A column of a map's land is one slope, from the ground at its corners.
// That is all there is of a square that no wall of the beds crosses. A
// square that one does cross is not a column: it is cut along the wall, see
// land/cut.h, and both what is drawn of it and what is stood on are
// made from its parts: see land_faces. Its column is only what it would be
// without the wall.
[[nodiscard]] Column land_column(const world::Land& land, std::int32_t x, std::int32_t z,
                                 std::int32_t block);

// The columns on a rectangle of a land, in blocks of one size: from the
// corner of cell (x, anything, z), which is a corner of blocks, for whole
// numbers of blocks each way. They come a line of blocks at a time from the
// west, each line from the north. This is the way to ask for many: a height
// that four columns share is worked out once.
[[nodiscard]] std::vector<Column> land_columns(const world::Land& land, std::int32_t x,
                                               std::int32_t z, std::int32_t across_x,
                                               std::int32_t across_z, std::int32_t block);

// The same, with how high the top of the ground is at every corner of the
// blocks besides: a line of corners at a time from the west, each line from
// the north, one more each way than there are blocks, in steps. That is the
// ground with nothing hollowed out of it. Without `hollows` the columns have
// nothing hollowed out of them either, whatever size the blocks are: which
// is how ground is drawn that is too far off for a hollow to be made out.
//
// For the land of a map there is also all that the map's land says of the
// ground at each corner, in the same order: which is what its walls are
// drawn from, see land/cut.h.
struct LandSheet {
    std::vector<Column> columns;
    std::vector<std::int32_t> tops;
    std::vector<MapLand::Ground> grounds;
};
[[nodiscard]] LandSheet land_sheet(const world::Land& land, std::int32_t x, std::int32_t z,
                                   std::int32_t across_x, std::int32_t across_z, std::int32_t block,
                                   bool hollows);

// The same for the land of a map, without the columns: only what is at the
// corners.
[[nodiscard]] LandSheet land_corners(const MapLand& map, std::int32_t x, std::int32_t z,
                                     std::int32_t across_x, std::int32_t across_z,
                                     std::int32_t block);

// The most sizes of block a land is drawn in: with the first reaching 384 m,
// the last reaches 786 km.
constexpr std::int32_t kMostLandLevels = 12;
// How the game draws its land unless told otherwise: in 11 sizes of block,
// reaching 393 km; and the nearest blocks, which are what is stood on, 4
// cells on a side.
constexpr std::int32_t kLandLevels = 11;
constexpr std::int32_t kLandBlock = 4;

// The land of one size of block is drawn in square tiles this many blocks
// across, each made once and kept for as long as it is wanted: so when the
// land is brought round somewhere new, only the tiles that come into it have
// to be made. A step is two tiles, which is the least that keeps both the
// outside of each size's square and the hole in it, where the size below is,
// on the lines between tiles. So the first size has to reach a whole number
// of steps: a multiple of 32 blocks.
constexpr std::int32_t kLandTile = 16;
constexpr std::int32_t kLevelStep = 2 * kLandTile;

// The square of a land that is drawn at one size of block, when the land is
// drawn round the cell `round`: its north-west corner, how many blocks it is
// across each way, and how many cells a block is. Level 0 is the nearest and
// finest, and each level after it has blocks twice the size and reaches
// twice as far. Each sits on the corners of the blocks of the next, and
// moves `kLevelStep` of its own blocks at a time as `round` moves. A land
// drawn at one size of block does not move: it is drawn round its own
// centre.
struct LandLevel {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t blocks = 0;
    std::int32_t block = 0;

    friend constexpr bool operator==(const LandLevel&, const LandLevel&) = default;
};
[[nodiscard]] LandLevel land_level(const world::Land& land, std::int32_t level, world::Cell round);

// Whether a square of a land's ground, `across` cells on a side with its
// north-west corner at cell (x, anything, z), is wholly inside one of the
// land's holes, and so has no surface.
[[nodiscard]] bool in_hole(const world::Land& land, std::int32_t x, std::int32_t z,
                           std::int32_t across);

// The pieces of a land's ground on a rectangle of cells, as blocks of the
// land's own size: from the corner of cell (x, anything, z), which is a
// corner of blocks, for whole numbers of blocks each way. They go down to a
// few metres under the lowest place in the rectangle. The land of a map has
// no pieces: what is stood on of it is its surface, see land_faces.
[[nodiscard]] std::vector<world::Piece> land_ground(const world::Land& land, std::int32_t x,
                                                    std::int32_t z, std::int32_t across_x,
                                                    std::int32_t across_z);

// The surface of a map's ground on a rectangle of cells, as triangles: the
// same rectangle as for land_ground, in blocks of the land's own size, with
// what is hollowed out under the edges of its beds. These are the very
// triangles that are drawn of that ground near at hand, so what is stood on
// is what is seen: slopes, the upright walls of the beds, and the floors,
// roofs and backs of hollows. It is a surface and not a solid: there is
// nothing under it. Nothing for a land that is not a map's, and nothing of a
// square that is in one of the land's holes.
//
// Each triangle is three corners in metres east, up and south of the lowest
// corner of the cell `from`, counter-clockwise seen from the air.
struct LandFaces {
    world::Cell from;
    std::vector<std::array<world::Vec3, 3>> triangles;
};
[[nodiscard]] LandFaces land_faces(const world::Land& land, std::int32_t x, std::int32_t z,
                                   std::int32_t across_x, std::int32_t across_z);

// A level in the made-up land, with its caves as spaces, its arches as
// pieces, and somewhere to start. Its ground is blocks `block` cells on a
// side, which goes into 4 m, and the centre is on a corner of blocks four
// times that size. It is drawn as the land's surface, `levels` sizes of block
// deep and no more than kMostLandLevels, the first reaching `reach` cells
// each way, or as little further as makes that a whole number of the steps
// the land moves by: see kLandTile.
//
// With more than one level, the level has no ground among its pieces: the
// ground is made where it is wanted, with land_ground. With one, it is a
// stretch of land with nothing round it, `reach` cells each way from the
// centre, and its ground is the first of its pieces.
[[nodiscard]] world::Level trial_land(world::Cell centre, std::int32_t reach, std::int32_t block,
                                      std::int32_t levels);

// A level in the land of a map, with nothing in it but the ground and
// somewhere to start: on the ground at the cell (start.x, anything, start.z).
// Its ground is blocks `block` cells on a side, made where it is wanted with
// land_ground, and it is drawn `levels` sizes of block deep, the first
// reaching `reach` cells each way. The map's land has to outlast the level.
[[nodiscard]] world::Level mapped_land(const MapLand& map, world::Cell start, std::int32_t reach,
                                       std::int32_t block, std::int32_t levels);

// How high the top of a land's ground is over or under a place, in steps
// above the sea, as the land's own blocks have it: the ground that is stood
// on. Where there is a hollow, the top of what is over it. The land's holes
// are not taken away from it: in one, it is how high the ground would be.
[[nodiscard]] std::int32_t land_top(const world::Land& land, const world::Position& point);

// Whether a point is in the solid ground of the land that a level is part
// of, as that ground is drawn round the cell `round`: in the blocks of
// whichever size it is drawn in there. Where nothing of the land is drawn,
// there is no ground, and nor is there in a block that is in a hole.
[[nodiscard]] bool in_ground(const world::Land& land, world::Cell round,
                             const world::Position& point);

} // namespace land
