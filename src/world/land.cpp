#include "world/land.h"

#include "world/pieces.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>

namespace world {

namespace {

constexpr std::int32_t kWorldCells = kWorldSectors * kSectorCells;

// Somewhere in the land, from its centre: cells east and cells south.
struct Spot {
    std::int32_t east;
    std::int32_t south;
};

// The mounds: where their middles are, how far each reaches and how high it
// is, in cells and steps. The second is in the next sector east and south.
constexpr std::array kMounds = {
    Spot{.east = 60, .south = 0},
    Spot{.east = 300, .south = 80},
};
constexpr std::int32_t kMoundReach = 48;
// The arches: the first near the first mound, the second on the line between
// two sectors, a little south of the centre.
constexpr std::array kArches = {
    Spot{.east = -50, .south = 0},
    Spot{.east = 0, .south = 48},
};
constexpr std::int64_t kMoundHeight = std::int64_t{10} * kStepsPerMetre;

// A number that looks random for each crossing of a lattice, and is the same
// every time: at least 0 and less than 65,536.
std::int64_t scrambled(std::uint32_t x, std::uint32_t z, std::uint32_t which) {
    std::uint32_t bits = (x * 0x9E3779B1U) ^ (z * 0x85EBCA77U) ^ (which * 0xC2B2AE3DU);
    bits ^= bits >> 15U;
    bits *= 0x2C1B3C6DU;
    bits ^= bits >> 12U;
    bits *= 0x297A2D39U;
    bits ^= bits >> 15U;
    return bits & 0xFFFFU;
}

// How far a change has got when it is `at` of `whole` of the way through,
// starting and ending gently: as a part of whole * whole * whole.
std::int64_t eased(std::int64_t at, std::int64_t whole) {
    return at * at * ((3 * whole) - (2 * at));
}

// Two to the power of `bits`.
constexpr std::int64_t two_to(unsigned bits) {
    return static_cast<std::int64_t>(std::uint64_t{1} << bits);
}

// Ground that rolls: a random height at every crossing of a lattice
// `two_to(bits)` cells apart, and smoothly between them. From nothing up to
// `height` steps.
std::int64_t rolling(std::int32_t x, std::int32_t z, unsigned bits, std::int64_t height,
                     std::uint32_t which) {
    // Counted from the furthest west and north, so that it goes round the
    // world without a seam.
    const auto round = static_cast<std::uint32_t>(kWorldCells);
    const std::uint32_t east = static_cast<std::uint32_t>(x) & (round - 1U);
    const std::uint32_t south = static_cast<std::uint32_t>(z) & (round - 1U);
    const std::uint32_t crossings = round >> bits;
    const std::uint32_t within = (std::uint32_t{1} << bits) - 1U;
    const std::int64_t apart = two_to(bits);
    const std::uint32_t i = east >> bits;
    const std::uint32_t j = south >> bits;
    // Everything from here on is in parts of this, which is as fine as the
    // sums below have room for.
    constexpr unsigned kFine = 30;
    const std::int64_t whole = two_to(kFine);
    const auto share = [&](std::uint32_t at) {
        const std::int64_t cubed = eased(at, apart);
        return 3 * bits >= kFine ? cubed / two_to((3 * bits) - kFine)
                                 : cubed * two_to(kFine - (3 * bits));
    };
    const std::int64_t across = share(east & within);
    const std::int64_t down = share(south & within);
    const auto at = [&](std::uint32_t di, std::uint32_t dj) {
        return scrambled((i + di) & (crossings - 1U), (j + dj) & (crossings - 1U), which) *
               two_to(kFine - 16U);
    };
    const std::int64_t north = at(0, 0) + (((at(1, 0) - at(0, 0)) * across) / whole);
    const std::int64_t further = at(0, 1) + (((at(1, 1) - at(0, 1)) * across) / whole);
    const std::int64_t value = north + (((further - north) * down) / whole);
    return (value * height) / whole;
}

// How many cells it is from one place to another along one axis, the short
// way round the world.
std::int64_t short_way(std::int32_t from, std::int32_t to) {
    const std::uint32_t round = kWorldCells;
    const std::uint32_t east =
        (static_cast<std::uint32_t>(to) - static_cast<std::uint32_t>(from) + (round / 2)) &
        (round - 1);
    return std::int64_t{east} - (round / 2);
}

// The mounds, on top of the rolling ground.
std::int64_t mounds(Cell centre, std::int32_t x, std::int32_t z) {
    const std::int64_t reach = kMoundReach;
    const std::int64_t whole = reach * reach * reach;
    std::int64_t height = 0;
    for (const Spot& spot : kMounds) {
        const std::int64_t east =
            std::max<std::int64_t>(0, reach - std::abs(short_way(centre.x + spot.east, x)));
        const std::int64_t south =
            std::max<std::int64_t>(0, reach - std::abs(short_way(centre.z + spot.south, z)));
        height += (kMoundHeight * eased(east, reach) * eased(south, reach)) / (whole * whole);
    }
    return height;
}

// The rise and fall of the land, biggest first: how far apart the crossings
// of its lattice are, as a power of two of cells, and how high it goes, in
// metres. Highlands 128 km across and mountains 16 km across, down to bumps
// 8 m across.
struct Swell {
    unsigned bits;
    std::int64_t height;
};
constexpr std::array kSwells = {
    Swell{.bits = 18, .height = 5000}, Swell{.bits = 15, .height = 3000},
    Swell{.bits = 13, .height = 1200}, Swell{.bits = 11, .height = 150},
    Swell{.bits = 8, .height = 14},    Swell{.bits = 6, .height = 4},
    Swell{.bits = 4, .height = 1},
};

// The cave of a mound: a passage into it from its western foot, level with
// the ground there, 4 m wide and 3 m high. It lies along the lines that
// blocks of 4 m meet on, so that blocks of any size that goes into 4 m can
// leave it hollow.
Box cave_of(Cell centre, Spot mound) {
    const std::int32_t mouth = centre.x + mound.east - 44;
    const std::int32_t north = centre.z + mound.south;
    const std::int32_t floor =
        floor_divide(land_height(centre, mouth, north + 4, 1), kStepsPerCell);
    return {.low = {mouth, floor, north}, .size = {48, 6, 8}};
}

// An arch: two pillars and a span across them that rises to its middle.
// Placed pieces, standing in the ground.
void add_arch(std::vector<Piece>& pieces, Cell centre, Spot arch) {
    const std::int32_t x = centre.x + arch.east;
    const std::int32_t z = centre.z + arch.south;
    const auto cell_at = [centre](std::int32_t at_x, std::int32_t at_z) {
        return floor_divide(land_height(centre, at_x, at_z, 1), kStepsPerCell);
    };
    const std::int32_t top = cell_at(x, z) + 10;
    for (const std::int32_t pillar : {x - 14, x + 10}) {
        const std::int32_t bottom = std::min(cell_at(pillar, z), cell_at(pillar + 4, z)) - 6;
        pieces.push_back({.low = {pillar, bottom, z - 2}, .size = {4, top - bottom, 4}});
    }
    const auto span = [&](std::int32_t from, std::int32_t length, std::uint16_t west,
                          std::uint16_t east) {
        pieces.push_back({
            .shape = Shape::Ground,
            .surface = Surface::Stone,
            .low = {x + from, top, z - 2},
            .size = {length, 3, 4},
            .tops = {west, east, west, east},
        });
    };
    span(-16, 10, 64, 192);
    span(-6, 12, 192, 192);
    span(6, 10, 192, 64);
}

// A piece for a layer of a column, from `bottom`, in cells, if the layer
// goes deeper than that.
Piece piece_of(const Column& column, const Layer& layer, std::int32_t bottom) {
    const std::int32_t from = std::max(layer.bottom, bottom);
    Piece piece{
        .shape = Shape::Ground,
        .surface = layer.surface,
        .low = {column.x, from, column.z},
        .size = {column.across, 1, column.across},
    };
    std::int32_t highest = 1;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const std::int32_t above = layer.tops.at(corner) - (from * kStepsPerCell);
        piece.tops.at(corner) = static_cast<std::uint16_t>(std::clamp(above, 0, 65535));
        highest = std::max(highest, above);
    }
    piece.size.y = (highest + kStepsPerCell - 1) / kStepsPerCell;
    return piece;
}

// How much each of four heights in a row counts for at a place between the
// middle two, `at` of the way from the second to the third out of `whole`:
// in parts of kShare, which they add up to. The curve through the heights
// that this makes passes through every one of them, and leaves each as it
// arrives, so ground made this way has no creases at the lines between a
// map's squares.
constexpr unsigned kShareBits = 20;
std::array<std::int64_t, 4> shares(std::int64_t at, std::int64_t whole) {
    // In fifteen bits, so that its cube fits with room to spare.
    constexpr std::int64_t kOne = 32768;
    const std::int64_t t = (at * kOne) / whole;
    const std::int64_t squared = t * t * kOne;
    const std::int64_t cubed = t * t * t;
    const std::int64_t one = kOne * kOne * kOne;
    const std::int64_t down = one / two_to(kShareBits);
    std::array<std::int64_t, 4> share = {
        (-cubed + (2 * squared) - (t * kOne * kOne)) / (2 * down),
        0,
        ((-3 * cubed) + (4 * squared) + (t * kOne * kOne)) / (2 * down),
        (cubed - squared) / (2 * down),
    };
    share[1] = two_to(kShareBits) - share[0] - share[2] - share[3];
    return share;
}

// How high a map says the ground is at the corner of cell (x, anything, z),
// in steps above the sea: under the sea, how deep.
std::int32_t map_height(const Map& map, std::int32_t x, std::int32_t z) {
    const std::int64_t square = square_cells(map);
    const auto round = static_cast<std::uint32_t>(kWorldCells);
    // Counted from the middle of the square furthest west and north, since
    // that is where a square's height is.
    const auto from_first = [&](std::int32_t cell) {
        const std::uint32_t from_west =
            static_cast<std::uint32_t>(cell) + (round / 2) - static_cast<std::uint32_t>(square / 2);
        return static_cast<std::int64_t>(from_west & (round - 1U));
    };
    const std::int64_t east = from_first(x);
    const std::int64_t south = from_first(z);
    const std::array<std::int64_t, 4> across = shares(east % square, square);
    const std::array<std::int64_t, 4> down = shares(south % square, square);
    const std::int64_t squares = map.across;
    const auto height = [&](std::int64_t column, std::int64_t row) {
        const std::int64_t at = ((((row % squares) + squares) % squares) * squares) +
                                (((column % squares) + squares) % squares);
        return static_cast<std::int64_t>(map.heights[static_cast<std::size_t>(at)]);
    };
    std::int64_t metres = 0;
    for (std::size_t j = 0; j < 4; ++j) {
        std::int64_t along = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            along += across.at(i) * height((east / square) + static_cast<std::int64_t>(i) - 1,
                                           (south / square) + static_cast<std::int64_t>(j) - 1);
        }
        metres += down.at(j) * along;
    }
    // Rounded down, under the sea as above it.
    const std::int64_t whole = two_to(2 * kShareBits);
    const std::int64_t steps = metres * kStepsPerMetre;
    return static_cast<std::int32_t>((steps - (steps < 0 ? whole - 1 : 0)) / whole);
}

// What the top of a map's ground is made of, from how high it is, in steps.
Surface surface_at(std::int32_t steps) {
    if (steps <= 0) {
        return Surface::Water;
    }
    if (steps > 4500 * kStepsPerMetre) {
        return Surface::Snow;
    }
    return steps > 3000 * kStepsPerMetre ? Surface::Stone : Surface::Grass;
}

} // namespace

std::int32_t land_height(const Land& land, std::int32_t x, std::int32_t z, std::int32_t block) {
    return land.map != nullptr ? map_height(*land.map, x, z)
                               : land_height(land.centre, x, z, block);
}

Column land_column(const Land& land, std::int32_t x, std::int32_t z, std::int32_t block) {
    if (land.map == nullptr) {
        return land_column(land.centre, x, z, block);
    }
    std::array<std::int32_t, 4> tops = {
        map_height(*land.map, x, z),
        map_height(*land.map, x + block, z),
        map_height(*land.map, x, z + block),
        map_height(*land.map, x + block, z + block),
    };
    const std::int32_t highest = *std::ranges::max_element(tops);
    // The sea is level, and the land comes down to it.
    for (std::int32_t& top : tops) {
        top = std::max(top, 0);
    }
    return {
        .x = x,
        .z = z,
        .across = block,
        .layers =
            {
                {
                    .bottom = kDeep,
                    .tops = tops,
                    .lid = Layer::kHigh,
                    .surface = surface_at(highest),
                },
            },
    };
}

std::int32_t land_height(Cell centre, std::int32_t x, std::int32_t z, std::int32_t block) {
    std::int64_t steps = std::int64_t{centre.y} * kStepsPerCell;
    std::uint32_t which = 1;
    for (const Swell& swell : kSwells) {
        const std::int64_t height = swell.height * kStepsPerMetre;
        steps += two_to(swell.bits) >= 2 * std::int64_t{block}
                     ? rolling(x, z, swell.bits, height, which)
                     : height / 2;
        which += 1;
    }
    if (kMoundReach >= 2 * block) {
        steps += mounds(centre, x, z);
    }
    return static_cast<std::int32_t>(steps);
}

Column land_column(Cell centre, std::int32_t x, std::int32_t z, std::int32_t block) {
    Column column{.x = x, .z = z, .across = block, .layers = {}};
    const std::array<std::int32_t, 4> ground = {
        land_height(centre, x, z, block),
        land_height(centre, x + block, z, block),
        land_height(centre, x, z + block, block),
        land_height(centre, x + block, z + block, block),
    };
    // The cave that the whole of the column is in, if any.
    Box cave;
    bool hollow = false;
    for (const Spot& mound : kMounds) {
        const Box box = cave_of(centre, mound);
        if (block <= 8 && x >= box.low.x && x + block <= box.low.x + box.size.x && z >= box.low.z &&
            z + block <= box.low.z + box.size.z) {
            cave = box;
            hollow = true;
        }
    }
    if (!hollow) {
        column.layers.push_back(
            {.bottom = kDeep, .tops = ground, .lid = Layer::kHigh, .surface = Surface::Grass});
        return column;
    }
    // Under the cave, up to its floor; and over it, from its roof, wherever
    // the ground is higher than that.
    const std::int32_t floor = cave.low.y * kStepsPerCell;
    const std::int32_t roof = (cave.low.y + cave.size.y) * kStepsPerCell;
    Layer under{.bottom = kDeep, .tops = ground, .lid = floor, .surface = Surface::Stone};
    Layer over{
        .bottom = cave.low.y + cave.size.y,
        .tops = ground,
        .lid = Layer::kHigh,
        .surface = Surface::Grass,
    };
    for (std::size_t corner = 0; corner < 4; ++corner) {
        under.tops.at(corner) = std::min(ground.at(corner), floor);
        over.tops.at(corner) = std::max(ground.at(corner), roof);
    }
    column.layers.push_back(under);
    if (*std::ranges::max_element(ground) > roof) {
        column.layers.push_back(over);
    }
    return column;
}

LandLevel land_level(const Land& land, std::int32_t level, Cell round) {
    const auto scale = static_cast<std::int32_t>(two_to(static_cast<unsigned>(level)));
    const std::int32_t block = land.block * scale;
    const std::int32_t reach = land.reach * scale;
    // A stretch of land on its own stays where it is: round the land's
    // centre, where its pieces are.
    const bool alone = land.levels == 1;
    const auto snapped = [block, alone](std::int32_t cell) {
        return alone ? cell : floor_divide(cell, 8 * block) * 8 * block;
    };
    const Cell middle = alone ? land.centre : round;
    return {
        .x = snapped(middle.x) - reach,
        .z = snapped(middle.z) - reach,
        .blocks = (2 * reach) / block,
        .block = block,
    };
}

std::vector<Piece> land_ground(const Land& land, std::int32_t x, std::int32_t z,
                               std::int32_t across_x, std::int32_t across_z) {
    std::vector<Column> columns;
    std::int32_t lowest =
        std::max(land_height(land, x, z, land.block), land.map != nullptr ? 0 : kDeep);
    for (std::int32_t at_x = x; at_x < x + across_x; at_x += land.block) {
        for (std::int32_t at_z = z; at_z < z + across_z; at_z += land.block) {
            columns.push_back(land_column(land, at_x, at_z, land.block));
            lowest =
                std::min(lowest, *std::ranges::min_element(columns.back().layers.front().tops));
        }
    }
    const std::int32_t bottom = floor_divide(lowest, kStepsPerCell) - 8;
    std::vector<Piece> pieces;
    for (const Column& column : columns) {
        for (const Layer& layer : column.layers) {
            pieces.push_back(piece_of(column, layer, bottom));
        }
    }
    return pieces;
}

Dungeon trial_land(Cell centre, std::int32_t reach, std::int32_t block, std::int32_t levels) {
    Dungeon land;
    land.land = Land{
        .centre = centre,
        .reach = reach,
        .block = block,
        .levels = std::clamp(levels, 1, kMostLandLevels),
    };
    const bool alone = land.land->levels == 1;
    // As far as anything is ever seen from: two thousand kilometres.
    constexpr std::int32_t kFar = 4'194'304;
    if (alone) {
        // A stretch of land with nothing round it. The open air is all there
        // is from its bottom up.
        land.pieces =
            land_ground(*land.land, centre.x - reach, centre.z - reach, 2 * reach, 2 * reach);
        land.land->ground_pieces = land.pieces.size();
        land.land->bottom = land.pieces.front().low.y;
        land.sky.boxes.push_back(air_above({
            .low = {centre.x - reach, land.land->bottom, centre.z - reach},
            .size = {2 * reach, 0, 2 * reach},
        }));
    } else {
        land.sky.boxes.push_back({
            .low = {centre.x - kFar, centre.y - kFar, centre.z - kFar},
            .size = {2 * kFar, 2 * kFar, 2 * kFar},
        });
    }
    // The open air over rolling ground is not a few boxes, as it is over a
    // level field: so it is declared as everything, solid or not. A camera
    // in the ground is in the place it looks into, and what it sees from
    // there is for whoever draws the ground to say.

    // What is in the land: the caves, as spaces, and the arches. A stretch
    // of land on its own has only those that are on it.
    const auto there = [&](std::int32_t x, std::int32_t z) {
        return !alone ||
               (std::abs(x - centre.x) < reach - 16 && std::abs(z - centre.z) < reach - 16);
    };
    for (const Spot& mound : kMounds) {
        const Box cave = cave_of(centre, mound);
        if (there(cave.low.x, cave.low.z) && there(cave.low.x + cave.size.x, cave.low.z)) {
            land.spaces.push_back({.boxes = {cave}});
        }
    }
    for (const Spot& arch : kArches) {
        if (there(centre.x + arch.east, centre.z + arch.south)) {
            add_arch(land.pieces, centre, arch);
        }
    }
    land.start = position_of(
        {centre.x, floor_divide(land_height(centre, centre.x, centre.z, 1), kStepsPerCell) + 1,
         centre.z});
    return land;
}

Dungeon mapped_land(const Map& map, Cell start, std::int32_t reach, std::int32_t block,
                    std::int32_t levels) {
    Dungeon land;
    land.land = Land{
        .centre = {start.x, 0, start.z},
        .map = &map,
        .reach = reach,
        .block = block,
        // Always more than one size of block: the land of a map has no edge
        // to stop at, so its ground is made where it is wanted.
        .levels = std::clamp(levels, 2, kMostLandLevels),
    };
    // The open air is everything, as it is over the made-up land: as far as
    // anything is ever seen from, two thousand kilometres.
    constexpr std::int32_t kFar = 4'194'304;
    land.sky.boxes.push_back({
        .low = {start.x - kFar, -kFar, start.z - kFar},
        .size = {2 * kFar, 2 * kFar, 2 * kFar},
    });
    const std::int32_t ground = std::max(map_height(map, start.x, start.z), 0);
    land.start = position_of({start.x, floor_divide(ground, kStepsPerCell) + 1, start.z});
    return land;
}

bool in_ground(const Land& land, Cell round, const Position& point) {
    const Cell cell = cell_of(point);
    // A level that is drawn at one size of block is all the land there is,
    // and it has a bottom.
    if (land.levels == 1 && cell.y < land.bottom) {
        return false;
    }
    // The size of block the ground is drawn in here: the finest that reaches
    // this far. At the very edge of each size the drawn ground takes the
    // heights of the next, which this leaves out: it can be wrong there by
    // what the two sizes differ by, within one block of the edge.
    std::int32_t block = 0;
    for (std::int32_t level = 0; level < land.levels && block == 0; ++level) {
        const LandLevel drawn = land_level(land, level, round);
        const std::int32_t across = drawn.blocks * drawn.block;
        if (cell.x >= drawn.x && cell.x < drawn.x + across && cell.z >= drawn.z &&
            cell.z < drawn.z + across) {
            block = drawn.block;
        }
    }
    if (block == 0) {
        return false;
    }
    const Cell corner(floor_divide(cell.x, block) * block, 0, floor_divide(cell.z, block) * block);
    const Column column = land_column(land, corner.x, corner.z, block);
    const Vec3 within = from_to(position_of(corner), point);
    const float across = static_cast<float>(block) * kCellSize;
    return std::ranges::any_of(column.layers, [&](const Layer& layer) {
        if (layer.bottom != kDeep && within.y < static_cast<float>(layer.bottom) * kCellSize) {
            return false;
        }
        // The layer's own heights, which can be far apart in a big block.
        std::array<float, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) =
                static_cast<float>(layer.tops.at(corner)) / static_cast<float>(kStepsPerMetre);
        }
        return within.y < ridged_top(tops, within.x / across, within.z / across);
    });
}

} // namespace world
