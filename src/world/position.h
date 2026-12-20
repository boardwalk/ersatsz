#pragma once

#include <bit>
#include <cmath>
#include <compare>
#include <cstdint>

// Where things are.
//
// The world is far larger than one floating-point number per axis can cover
// with any precision, so a position has two parts: which sector, as integers,
// and how far into that sector, as floats. A sector is a cube 256 m on a side.
// Inside one, a float is never coarser than 0.015 mm, wherever in the world
// the sector is.
//
// One unit is one metre. x runs east, y runs up and z runs south. The home
// sector is (0, 0, 0), in the middle of the world, and the world grows from
// there in every direction. Sea level is y = 0, the floor of the home sector.
//
// The world goes round: far enough east is the same place as far enough
// west, and likewise south and north. Up and down it does not. A position
// always names a place by the sector nearest home that is that place, and the
// way from one position to another is always the short way round.
//
// The world also has a grid, of cells half a metre on a side. Cell (x, y, z)
// is the space from its own corner up to the corner of cell
// (x + 1, y + 1, z + 1), so whole numbers name corners, not centres. The grid
// says where things go: whatever is placed in the world takes up a whole
// number of cells each way. It does not say what things look like or what
// shape they are.
//
// Nothing here rounds unless it says so, and the arithmetic is the same on
// every machine: integers, and floats that are only added, subtracted and
// floored.
namespace world {

// Sectors are this many metres on a side. A power of two, as is the size of a
// cell, so that scaling a float by either is exact.
constexpr std::int32_t kSectorSize = 256;
constexpr std::int32_t kCellsPerMetre = 2;
constexpr float kCellSize = 0.5F; // metres
constexpr std::int32_t kSectorCells = kSectorSize * kCellsPerMetre;

// A sector fits in a SectorId when each of its coordinates is at least
// -kSectorReach and less than kSectorReach. That is 268,435 km each way.
constexpr unsigned kSectorIdBits = 21; // for each axis
constexpr std::int32_t kSectorReach = 1'048'576;
static_assert(std::uint64_t{kSectorReach} * 2 == std::uint64_t{1} << kSectorIdBits);

// How many sectors it is round the world, eastwards or southwards: 33,554 km,
// a little less than round the Earth. A power of two.
constexpr std::int32_t kWorldSectors = 131'072;
static_assert(std::has_single_bit(static_cast<std::uint32_t>(kWorldSectors)));

// A number of sectors east or south, as the same place counted the short way
// round: at least minus half the way round and less than half the way round.
constexpr std::int32_t wrapped(std::int32_t sectors) {
    const auto round = static_cast<std::uint32_t>(kWorldSectors);
    const std::uint32_t from_west =
        (static_cast<std::uint32_t>(sectors) + (round / 2)) & (round - 1);
    return static_cast<std::int32_t>(from_west) - (kWorldSectors / 2);
}

// The whole part of value / by, rounded down, not towards zero as / rounds.
constexpr std::int32_t floor_divide(std::int32_t value, std::int32_t by) {
    const std::int32_t quotient = value / by;
    return value % by < 0 ? quotient - 1 : quotient;
}

// A length or a direction, in metres.
struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
};

constexpr Vec3 operator+(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
constexpr Vec3 operator-(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
constexpr Vec3 operator*(Vec3 a, float scale) {
    return {a.x * scale, a.y * scale, a.z * scale};
}

// One cell of the grid, counted from the lowest corner of the home sector. Also
// used for a size or a step in cells.
struct Cell {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    constexpr Cell() = default;
    constexpr Cell(std::int32_t x_, std::int32_t y_, std::int32_t z_) : x(x_), y(y_), z(z_) {}

    friend constexpr auto operator<=>(const Cell&, const Cell&) = default;
};

constexpr Cell operator+(Cell a, Cell b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
constexpr Cell operator-(Cell a, Cell b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

// A box of whole cells.
struct Box {
    Cell low;  // its lowest corner
    Cell size; // how many cells it is along x, y and z

    friend constexpr bool operator==(const Box&, const Box&) = default;
};

// A size or a step in cells, as metres. Exact.
constexpr Vec3 to_metres(Cell cells) {
    return {static_cast<float>(cells.x) * kCellSize, static_cast<float>(cells.y) * kCellSize,
            static_cast<float>(cells.z) * kCellSize};
}

// One sector, counted from the home sector.
struct Sector {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    constexpr Sector() = default;
    constexpr Sector(std::int32_t x_, std::int32_t y_, std::int32_t z_) : x(x_), y(y_), z(z_) {}

    friend constexpr auto operator<=>(const Sector&, const Sector&) = default;
};

// The sector a cell is in, counted the way the cell is: a cell given as
// further than half way round the world has a sector that far round too.
constexpr Sector sector_of(Cell cell) {
    return {floor_divide(cell.x, kSectorCells), floor_divide(cell.y, kSectorCells),
            floor_divide(cell.z, kSectorCells)};
}

// The same sector, counted the short way round from home.
constexpr Sector wrapped(Sector sector) {
    return {wrapped(sector.x), sector.y, wrapped(sector.z)};
}

// The cell in the sector's lowest corner.
constexpr Cell first_cell(Sector sector) {
    return {sector.x * kSectorCells, sector.y * kSectorCells, sector.z * kSectorCells};
}

// A sector as one number, to use as a key or an address. Each coordinate takes
// 21 bits, x lowest, and is stored with kSectorReach added, so that the home
// sector is the middle value on every axis and nothing stored is negative.
struct SectorId {
    std::uint64_t value = 0;

    friend constexpr auto operator<=>(const SectorId&, const SectorId&) = default;
};

constexpr bool has_id(Sector sector) {
    const auto fits = [](std::int32_t coordinate) {
        return coordinate >= -kSectorReach && coordinate < kSectorReach;
    };
    return fits(sector.x) && fits(sector.y) && fits(sector.z);
}

// Only for a sector that has_id.
constexpr SectorId id_of(Sector sector) {
    const auto part = [](std::int32_t coordinate) {
        return static_cast<std::uint64_t>(std::int64_t{coordinate} + kSectorReach);
    };
    const std::uint64_t value = part(sector.x) | (part(sector.y) << kSectorIdBits) |
                                (part(sector.z) << (2 * kSectorIdBits));
    return {value};
}

constexpr Sector sector_of(SectorId id) {
    const auto part = [id](unsigned shift) {
        return static_cast<std::int32_t>((id.value >> shift) & 0x1fffffU) - kSectorReach;
    };
    return {part(0), part(kSectorIdBits), part(2 * kSectorIdBits)};
}

// A point in the world: a sector and how far into it, measured from its lowest
// corner. A position is normalized when every part of the offset is at least 0
// and less than kSectorSize; the functions here return normalized positions.
struct Position {
    Sector sector;
    Vec3 offset;
};

namespace detail {

// Moves the whole sectors in one axis's offset into its sector number.
inline void carry(std::int32_t& sector, float& offset) {
    const auto size = static_cast<float>(kSectorSize);
    const float sectors = std::floor(offset / size);
    sector += static_cast<std::int32_t>(sectors);
    offset -= sectors * size;
    // Just below a sector's floor, the offset rounds to a whole sector: the
    // floor of the next sector up.
    if (offset >= size) {
        sector += 1;
        offset = 0.0F;
    }
}

} // namespace detail

// The same point with its offset inside its sector, and its sector counted
// the short way round from home. Exact, except within a hair below a sector's
// floor, where the point rounds on to the floor.
inline Position normalized(Position position) {
    detail::carry(position.sector.x, position.offset.x);
    detail::carry(position.sector.y, position.offset.y);
    detail::carry(position.sector.z, position.offset.z);
    position.sector = wrapped(position.sector);
    return position;
}

// A point in a cell: `within` runs from 0 to 1 across the cell on each axis, so
// the default is the cell's lowest corner.
inline Position position_of(Cell cell, Vec3 within = {}) {
    const Sector sector = sector_of(cell);
    return normalized({
        .sector = sector,
        .offset = to_metres(cell - first_cell(sector)) + (within * kCellSize),
    });
}

// The cell a normalized position is in, counted the short way round from
// home.
inline Cell cell_of(const Position& position) {
    const auto cells = [](float metres) {
        return static_cast<std::int32_t>(std::floor(metres * static_cast<float>(kCellsPerMetre)));
    };
    return first_cell(position.sector) +
           Cell(cells(position.offset.x), cells(position.offset.y), cells(position.offset.z));
}

// The way from one position to another, the short way round the world. The
// sectors are subtracted as integers first, so this is as precise as the
// distance is short: between points in the same or neighbouring sectors,
// about 0.03 mm.
inline Vec3 from_to(const Position& from, const Position& to) {
    const auto across = [](std::int32_t sectors) {
        return static_cast<float>(sectors * kSectorSize);
    };
    return Vec3(across(wrapped(to.sector.x - from.sector.x)), across(to.sector.y - from.sector.y),
                across(wrapped(to.sector.z - from.sector.z))) +
           (to.offset - from.offset);
}

// The position this far from another.
inline Position moved(const Position& position, Vec3 by) {
    return normalized({.sector = position.sector, .offset = position.offset + by});
}

} // namespace world
