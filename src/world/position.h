#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>

// Positions in the world: sectors, cells and offsets. docs/world.md explains
// them.
namespace world {

// In metres. A power of two, like the cell size, so that scaling a float by it
// is exact.
constexpr std::int32_t kSectorSize = 256;
constexpr std::int32_t kCellsPerMetre = 2;
constexpr float kCellSize = 0.5F; // metres
constexpr std::int32_t kSectorCells = kSectorSize * kCellsPerMetre;

// Bits for each axis of a SectorId. Sector numbers go from -kSectorReach up
// to, but not including, kSectorReach.
constexpr unsigned kSectorIdBits = 21;
constexpr std::int32_t kSectorReach = 1'048'576;
static_assert(std::uint64_t{kSectorReach} * 2 == std::uint64_t{1} << kSectorIdBits);

// The distance around the world, in sectors. Must be a power of two.
constexpr std::int32_t kWorldSectors = 131'072;
static_assert(std::has_single_bit(static_cast<std::uint32_t>(kWorldSectors)));

// Returns the number for the same sector that is closest to zero.
constexpr std::int32_t wrap(std::int32_t sectors) {
    const auto round = static_cast<std::uint32_t>(kWorldSectors);
    const std::uint32_t from_west =
        (static_cast<std::uint32_t>(sectors) + (round / 2)) & (round - 1);
    return static_cast<std::int32_t>(from_west) - (kWorldSectors / 2);
}

// Rounds down, while / rounds towards zero.
constexpr std::int32_t divide_down(std::int32_t value, std::int32_t by) {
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

// A cell of the grid, or a size in cells.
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

struct Box {
    Cell low;
    Cell size;

    friend constexpr bool operator==(const Box&, const Box&) = default;
};

// A cell of the ground as seen from above, east and south, without a height.
struct FlatCell {
    std::int32_t x = 0;
    std::int32_t z = 0;

    constexpr FlatCell() = default;
    constexpr FlatCell(std::int32_t x_, std::int32_t z_) : x(x_), z(z_) {}

    friend constexpr auto operator<=>(const FlatCell&, const FlatCell&) = default;
};

constexpr FlatCell operator+(FlatCell a, FlatCell b) {
    return {a.x + b.x, a.z + b.z};
}
constexpr FlatCell operator-(FlatCell a, FlatCell b) {
    return {a.x - b.x, a.z - b.z};
}

// A rectangle of ground as seen from above. It says nothing of what is over or under it.
struct Area {
    FlatCell low;
    FlatCell size;

    friend constexpr bool operator==(const Area&, const Area&) = default;
};

// The ground under a cell or a box.
constexpr FlatCell get_flat(Cell cell) {
    return {cell.x, cell.z};
}
constexpr Area get_area(const Box& box) {
    return {.low = get_flat(box.low), .size = get_flat(box.size)};
}

// The cell at a height over a cell of the ground.
constexpr Cell make_cell(FlatCell flat, std::int32_t height = 0) {
    return {flat.x, height, flat.z};
}

// The distance around the world, in cells.
constexpr std::int32_t kCellsAround = kWorldSectors * kSectorCells;

// Returns true if they share ground, also across the line where the world closes. Both
// must be smaller than half of the world.
constexpr bool is_overlapping(const Area& a, const Area& b) {
    const auto is_shared = [](std::int32_t from, std::int32_t size, std::int32_t other_from,
                              std::int32_t other_size) {
        const auto apart = static_cast<std::int32_t>(
            (static_cast<std::uint32_t>(other_from) - static_cast<std::uint32_t>(from)) &
            (static_cast<std::uint32_t>(kCellsAround) - 1));
        return apart < size || kCellsAround - apart < other_size;
    };
    return is_shared(a.low.x, a.size.x, b.low.x, b.size.x) &&
           is_shared(a.low.z, a.size.z, b.low.z, b.size.z);
}

constexpr Vec3 convert_to_metres(Cell cells) {
    return {static_cast<float>(cells.x) * kCellSize, static_cast<float>(cells.y) * kCellSize,
            static_cast<float>(cells.z) * kCellSize};
}

struct Sector {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    constexpr Sector() = default;
    constexpr Sector(std::int32_t x_, std::int32_t y_, std::int32_t z_) : x(x_), y(y_), z(z_) {}

    friend constexpr auto operator<=>(const Sector&, const Sector&) = default;
};

// Does not wrap.
constexpr Sector get_sector(Cell cell) {
    return {divide_down(cell.x, kSectorCells), divide_down(cell.y, kSectorCells),
            divide_down(cell.z, kSectorCells)};
}

constexpr Sector wrap(Sector sector) {
    return {wrap(sector.x), sector.y, wrap(sector.z)};
}

// The column of sectors that a sector is in. One tick reaches from a column to those
// beside it, and no further.
constexpr Sector get_column(Sector sector) {
    return {sector.x, 0, sector.z};
}

constexpr bool is_same_or_beside(Sector column, Sector other) {
    const std::int32_t east = wrap(other.x - column.x);
    const std::int32_t south = wrap(other.z - column.z);
    return east >= -1 && east <= 1 && south >= -1 && south <= 1;
}

// The column itself and the eight beside it, sorted except where the world closes.
constexpr std::array<Sector, 9> get_columns_around(Sector column) {
    std::array<Sector, 9> around;
    std::size_t next = 0;
    for (std::int32_t east = -1; east <= 1; ++east) {
        for (std::int32_t south = -1; south <= 1; ++south) {
            around.at(next) = wrap(Sector(column.x + east, 0, column.z + south));
            next += 1;
        }
    }
    return around;
}

constexpr Cell get_first_cell(Sector sector) {
    return {sector.x * kSectorCells, sector.y * kSectorCells, sector.z * kSectorCells};
}

// A sector as one number, with x in the lowest bits. Adding kSectorReach keeps
// the parts from being negative.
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

// Only for sectors that has_id() accepts.
constexpr SectorId make_sector_id(Sector sector) {
    const auto part = [](std::int32_t coordinate) {
        return static_cast<std::uint64_t>(std::int64_t{coordinate} + kSectorReach);
    };
    const std::uint64_t value = part(sector.x) | (part(sector.y) << kSectorIdBits) |
                                (part(sector.z) << (2 * kSectorIdBits));
    return {value};
}

constexpr Sector get_sector(SectorId id) {
    const auto part = [id](unsigned shift) {
        return static_cast<std::int32_t>((id.value >> shift) & 0x1fffffU) - kSectorReach;
    };
    return {part(0), part(kSectorIdBits), part(2 * kSectorIdBits)};
}

// Normalized if each part of the offset is at least 0 and less than
// kSectorSize. The functions here return normalized positions.
struct Position {
    Sector sector;
    Vec3 offset;

    bool operator==(const Position&) const = default;
};

// Only for normalized positions.
constexpr Sector get_column(const Position& position) {
    return get_column(position.sector);
}

// Longer ones do not occur in this world, and could overflow the number of a sector.
constexpr float kLongestOffset = 1.0e8F; // metres

// Also returns false for a NaN.
inline bool is_usable(Vec3 offset) {
    return std::abs(offset.x) <= kLongestOffset && std::abs(offset.y) <= kLongestOffset &&
           std::abs(offset.z) <= kLongestOffset;
}

namespace detail {

inline void move_whole_sectors(std::int32_t& sector, float& offset) {
    const auto size = static_cast<float>(kSectorSize);
    const float sectors = std::floor(offset / size);
    sector += static_cast<std::int32_t>(sectors);
    offset -= sectors * size;
    // Just below zero, the offset can round up to a whole sector.
    if (offset >= size) {
        sector += 1;
        offset = 0.0F;
    }
}

} // namespace detail

inline Position normalize(Position position) {
    detail::move_whole_sectors(position.sector.x, position.offset.x);
    detail::move_whole_sectors(position.sector.y, position.offset.y);
    detail::move_whole_sectors(position.sector.z, position.offset.z);
    position.sector = wrap(position.sector);
    return position;
}

// `within` goes from 0 to 1 across the cell. The default is its lowest corner.
inline Position make_position(Cell cell, Vec3 within = {}) {
    const Sector sector = get_sector(cell);
    return normalize({
        .sector = sector,
        .offset = convert_to_metres(cell - get_first_cell(sector)) + (within * kCellSize),
    });
}

// Only for normalized positions.
inline Cell get_cell(const Position& position) {
    const auto cells = [](float metres) {
        return static_cast<std::int32_t>(std::floor(metres * static_cast<float>(kCellsPerMetre)));
    };
    return get_first_cell(position.sector) +
           Cell(cells(position.offset.x), cells(position.offset.y), cells(position.offset.z));
}

// Goes the short way round the world. Subtracts sectors as integers first, so
// short distances stay precise.
inline Vec3 get_offset(const Position& from, const Position& to) {
    const auto across = [](std::int32_t sectors) {
        return static_cast<float>(sectors * kSectorSize);
    };
    return Vec3(across(wrap(to.sector.x - from.sector.x)), across(to.sector.y - from.sector.y),
                across(wrap(to.sector.z - from.sector.z))) +
           (to.offset - from.offset);
}

inline Position add_offset(const Position& position, Vec3 by) {
    return normalize({.sector = position.sector, .offset = position.offset + by});
}

} // namespace world
