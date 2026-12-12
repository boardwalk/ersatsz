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

// The mound: where its middle is from the land's centre, how far it reaches
// and how high it is, in cells and steps.
constexpr std::int32_t kMoundEast = 60;
constexpr std::int32_t kMoundReach = 48;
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

// The mound, on top of the rolling ground.
std::int64_t mound(Cell centre, std::int32_t x, std::int32_t z) {
    const std::int64_t reach = kMoundReach;
    const std::int64_t east =
        std::max<std::int64_t>(0, reach - std::abs(short_way(centre.x + kMoundEast, x)));
    const std::int64_t south = std::max<std::int64_t>(0, reach - std::abs(short_way(centre.z, z)));
    const std::int64_t whole = reach * reach * reach;
    return (kMoundHeight * eased(east, reach) * eased(south, reach)) / (whole * whole);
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

// The cave: a passage into the mound from its western foot, level with the
// ground there, 4 m wide and 3 m high. It lies along the lines that blocks of
// 4 m meet on, so that blocks of any size that goes into 4 m can leave it
// hollow.
Box cave_of(Cell centre) {
    const std::int32_t mouth = centre.x + kMoundEast - 44;
    const std::int32_t floor =
        floor_divide(land_height(centre, mouth, centre.z + 4, 1), kStepsPerCell);
    return {.low = {mouth, floor, centre.z}, .size = {48, 6, 8}};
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

} // namespace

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
        steps += mound(centre, x, z);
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
    const Box cave = cave_of(centre);
    const bool hollow = block <= 8 && x >= cave.low.x && x + block <= cave.low.x + cave.size.x &&
                        z >= cave.low.z && z + block <= cave.low.z + cave.size.z;
    if (!hollow) {
        column.layers.push_back({.bottom = kDeep, .tops = ground, .surface = Surface::Grass});
        return column;
    }
    // Under the cave, up to its floor; and over it, from its roof, wherever
    // the ground is higher than that.
    const std::int32_t floor = cave.low.y * kStepsPerCell;
    const std::int32_t roof = (cave.low.y + cave.size.y) * kStepsPerCell;
    Layer under{.bottom = kDeep, .tops = ground, .surface = Surface::Stone};
    Layer over{.bottom = cave.low.y + cave.size.y, .tops = ground, .surface = Surface::Grass};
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

LandLevel land_level(const Land& land, std::int32_t level) {
    const auto scale = static_cast<std::int32_t>(two_to(static_cast<unsigned>(level)));
    const std::int32_t block = land.block * scale;
    const std::int32_t reach = land.reach * scale;
    const auto snapped = [block](std::int32_t cell) {
        return floor_divide(cell, 2 * block) * 2 * block;
    };
    return {
        .x = snapped(land.centre.x) - reach,
        .z = snapped(land.centre.z) - reach,
        .blocks = (2 * reach) / block,
        .block = block,
    };
}

Dungeon trial_land(Cell centre, std::int32_t reach, std::int32_t block, std::int32_t levels) {
    Dungeon land;
    land.land = Land{
        .centre = centre,
        .reach = reach,
        .block = block,
        .levels = std::clamp(levels, 1, kMostLandLevels),
    };
    const auto height = [centre](std::int32_t x, std::int32_t z) {
        return land_height(centre, x, z, 1);
    };
    const auto cell_below = [](std::int32_t steps) { return floor_divide(steps, kStepsPerCell); };

    // The pieces go down to a few metres under the lowest place there is to
    // stand.
    std::vector<Column> columns;
    std::int32_t lowest = height(centre.x, centre.z);
    for (std::int32_t x = centre.x - reach; x < centre.x + reach; x += block) {
        for (std::int32_t z = centre.z - reach; z < centre.z + reach; z += block) {
            columns.push_back(land_column(centre, x, z, block));
            lowest =
                std::min(lowest, *std::ranges::min_element(columns.back().layers.front().tops));
        }
    }
    const std::int32_t bottom = cell_below(lowest) - 8;
    for (const Column& column : columns) {
        for (const Layer& layer : column.layers) {
            land.pieces.push_back(piece_of(column, layer, bottom));
        }
    }
    land.land->ground_pieces = land.pieces.size();
    land.land->bottom = bottom;
    land.spaces.push_back({.boxes = {cave_of(centre)}});

    // The arch: two pillars west of the centre and a span across them that
    // rises to its middle. Placed pieces, standing on the ground.
    const std::int32_t arch = centre.x - 50;
    const std::int32_t top = cell_below(height(arch, centre.z)) + 10;
    for (const std::int32_t x : {arch - 14, arch + 10}) {
        land.pieces.push_back({.low = {x, bottom, centre.z - 2}, .size = {4, top - bottom, 4}});
    }
    const auto span = [&](std::int32_t from, std::int32_t length, std::uint16_t west,
                          std::uint16_t east) {
        land.pieces.push_back({
            .shape = Shape::Ground,
            .surface = Surface::Stone,
            .low = {arch + from, top, centre.z - 2},
            .size = {length, 3, 4},
            .tops = {west, east, west, east},
        });
    };
    span(-16, 10, 64, 192);
    span(-6, 12, 192, 192);
    span(6, 10, 192, 64);

    // The open air here is all there is from the bottom of the ground up,
    // solid or not: over rolling ground it is not a few boxes, as it is over
    // a level field. A camera in the ground is in the place it looks into,
    // and what it sees from there is for whoever draws the ground to say.
    land.sky.boxes.push_back(air_above({
        .low = {centre.x - reach, bottom, centre.z - reach},
        .size = {2 * reach, 0, 2 * reach},
    }));
    land.start = position_of({centre.x, cell_below(height(centre.x, centre.z)) + 1, centre.z});
    return land;
}

bool in_ground(const Land& land, const Position& point) {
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
        const LandLevel drawn = land_level(land, level);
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
    const Column column = land_column(land.centre, corner.x, corner.z, block);
    const Vec3 within = from_to(position_of(corner), point);
    return std::ranges::any_of(column.layers, [&](const Layer& layer) {
        if (layer.bottom != kDeep && within.y < static_cast<float>(layer.bottom) * kCellSize) {
            return false;
        }
        // The top is measured from a level a little under its lowest corner,
        // so that its heights fit a piece's steps however deep the layer
        // goes.
        const std::int32_t lowest = *std::ranges::min_element(layer.tops);
        const std::int32_t from = std::max(layer.bottom, floor_divide(lowest, kStepsPerCell) - 4);
        const Piece piece = piece_of(column, layer, from);
        return within.y - (static_cast<float>(from) * kCellSize) <
               top_at(piece, within.x, within.z);
    });
}

} // namespace world
