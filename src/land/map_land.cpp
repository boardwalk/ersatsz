#include "land/map_land.h"

#include "chance/chance.h"
#include "land/beds.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace land {

namespace {

constexpr unsigned kWorldBits = 26;
constexpr std::int64_t kWorldCells = std::int64_t{world::kWorldSectors} * world::kSectorCells;
static_assert(static_cast<std::uint64_t>(kWorldCells) == std::uint64_t{1} << kWorldBits);

// The smallest valleys are 32 m apart.
constexpr unsigned kFinestBits = 6;
constexpr std::int32_t kMaxSmallerSizes = 10;
// Places use units that make a lattice's spacing at most two to this, so that
// the sums have room.
constexpr unsigned kWorkedBits = 14;
// Distances are in this many parts of a unit.
constexpr std::int64_t kParts = 256;
// 1.1 spacings, in parts of a spacing of 2^22. Every line that is not looked
// at is further off.
constexpr std::int64_t kMaxReach = 4'613'734;
constexpr auto kWeight = static_cast<std::int64_t>(std::uint64_t{1} << 42U);
// Keeps weights small enough for the sums.
constexpr std::int64_t kNearest = 64;
constexpr auto kNoLine = static_cast<std::int64_t>(std::uint64_t{1} << 60U);

// In cells of a lattice, with a margin of the cells round them.
constexpr std::int32_t kTileSize = 32;
constexpr std::int32_t kTileMargin = 2;
constexpr std::size_t kMaxTiles = 1024;

// In 256ths, the map's own valleys first.
constexpr std::array<std::int64_t, kMaxSmallerSizes + 1> kSteepness = {
    256, 384, 448, 384, 256, 180, 128, 90, 64, 45, 32,
};
// Rounded ground stops rising this far towards the next line, in 256ths, and
// starts out steeper so that it reaches the same height half way.
constexpr std::int64_t kLevelsOff = 154;
constexpr std::int64_t kRoundSteeper = 439;
// Ridges are full height from here up, and lower towards the sea.
constexpr std::int64_t kDryAt = std::int64_t{40} * world::kStepsPerMetre;
// Ridges below the first are all rounded, and above the second all sharp.
constexpr std::int64_t kRoundBelow = std::int64_t{600} * world::kStepsPerMetre;
constexpr std::int64_t kSharpAbove = std::int64_t{1500} * world::kStepsPerMetre;

// Directions besides the eight of Map::kDirections: to the nearest bigger
// valley, or nowhere.
constexpr std::uint8_t kToValley = 8;
constexpr std::uint8_t kNowhere = 9;

struct Spot {
    std::int64_t x = 0;
    std::int64_t z = 0;
};

constexpr std::int64_t get_power_of_two(unsigned bits) {
    return static_cast<std::int64_t>(std::uint64_t{1} << bits);
}

// Exact on every machine: the floating-point root is only a first guess.
std::int64_t compute_root(std::int64_t square) {
    auto result = static_cast<std::int64_t>(std::sqrt(static_cast<double>(square)));
    while (result * result > square) {
        result -= 1;
    }
    while ((result + 1) * (result + 1) <= square) {
        result += 1;
    }
    return result;
}

std::int64_t divide_down(std::int64_t value, std::int64_t by) {
    const std::int64_t whole = value / by;
    return (value % by != 0 && (value < 0) != (by < 0)) ? whole - 1 : whole;
}

constexpr std::int64_t kAlong = 1'048'576;
// The distance to a stretch of line, and how far along it the nearest place
// is, in parts of kAlong.
struct Reach {
    std::int64_t distance = 0;
    std::int64_t along = 0;
};
Reach measure_reach(Spot from, Spot start, Spot stretch, std::int64_t length) {
    const Spot out = {.x = from.x - start.x, .z = from.z - start.z};
    const std::int64_t whole = (stretch.x * stretch.x) + (stretch.z * stretch.z);
    const std::int64_t along = (out.x * stretch.x) + (out.z * stretch.z);
    if (whole == 0 || along <= 0) {
        return {
            .distance = compute_root(((out.x * out.x) + (out.z * out.z)) * kParts * kParts),
            .along = 0,
        };
    }
    if (along >= whole) {
        const Spot past = {.x = out.x - stretch.x, .z = out.z - stretch.z};
        return {
            .distance = compute_root(((past.x * past.x) + (past.z * past.z)) * kParts * kParts),
            .along = kAlong,
        };
    }
    const std::int64_t aside = std::abs((out.x * stretch.z) - (out.z * stretch.x));
    return {.distance = (aside * kParts * kParts) / length, .along = (along * kAlong) / whole};
}

std::int64_t get_length(Spot stretch) {
    return compute_root(((stretch.x * stretch.x) + (stretch.z * stretch.z)) * kParts * kParts);
}

// Sharp ground rises evenly to a crest. Rounded ground rises steeply, then
// levels off as soil does.
std::int64_t compute_round_rise(std::int64_t far, std::int64_t spacing, std::int64_t sharpness) {
    const std::int64_t level_distance = (spacing * kParts * kLevelsOff) / 256;
    const std::int64_t curved = std::min(far, level_distance);
    const std::int64_t rise =
        ((curved - ((curved * curved) / (2 * level_distance))) * kRoundSteeper) / 256;
    return rise + (((far - rise) * sharpness) / 65536);
}

// One, for shares.
constexpr std::int64_t kOne = 65536;
std::int64_t ease_between(std::int64_t from, std::int64_t to, std::int64_t at) {
    const std::int64_t part = std::clamp(((at - from) * kOne) / (to - from), std::int64_t{0}, kOne);
    return (((part * part) / kOne) * ((3 * kOne) - (2 * part))) / kOne;
}

// A nearly level floor, steep walls, then slopes up to a crest. Distance and
// rise are shares of the values half way to the next line.
std::int64_t compute_ice_rise(std::int64_t distance) {
    const std::int64_t walls = (40632 * ease_between(1311, 27525, distance)) / kOne;
    const std::int64_t above =
        (((39322 * distance) / kOne) * ease_between(0, 32768, distance)) / kOne;
    return walls + above;
}

std::int64_t compute_sediment_rise(std::int64_t distance) {
    return (distance * ease_between(19661, 58982, distance)) / kOne;
}

constexpr std::size_t kStretches = 3;
// A valley line as a few straight stretches, starting at the place of a cell.
struct Line {
    std::int32_t x = 0;
    std::int32_t z = 0;
    struct Stretch {
        std::int32_t east = 0;
        std::int32_t south = 0;
        std::int64_t length = 0;
    };
    std::array<Stretch, kStretches> stretches;
    // Only for the map's own valleys.
    std::array<std::int32_t, kStretches + 1> heights{};
    std::uint8_t direction = kNowhere;
};

struct Neighbour {
    std::int32_t east = 0;
    std::int32_t south = 0;
};
// Nearest first, so that the closest line is found early and most others can
// be skipped.
constexpr std::array<Neighbour, 25> kNeighbours = [] {
    std::array<Neighbour, 25> beside{};
    std::size_t next = 0;
    for (std::int32_t ring = 0; ring <= 2; ++ring) {
        for (std::int32_t south = -2; south <= 2; ++south) {
            for (std::int32_t east = -2; east <= 2; ++east) {
                const std::int32_t out =
                    std::max(east < 0 ? -east : east, south < 0 ? -south : south);
                if (out == ring) {
                    beside.at(next) = {.east = east, .south = south};
                    next += 1;
                }
            }
        }
    }
    return beside;
}();

// From a tenth to nine tenths of the way across its cell.
MapPlace get_smaller_place(std::uint64_t seed, std::int32_t cells, std::int32_t column,
                           std::int32_t row) {
    const auto mask = static_cast<std::uint32_t>(cells - 1);
    const std::uint64_t east = static_cast<std::uint32_t>(column) & mask;
    const std::uint64_t south = static_cast<std::uint32_t>(row) & mask;
    const std::uint64_t random = chance::scramble(seed ^ chance::scramble((south << 32U) | east));
    const std::int64_t spacing = kWorldCells / cells;
    const auto within = [spacing](std::uint64_t chance) {
        return (spacing / 10) +
               ((((spacing * 8) / 10) * static_cast<std::int64_t>(chance)) / 65536);
    };
    return {
        .x = static_cast<std::int32_t>((static_cast<std::int64_t>(east) * spacing) +
                                       within(random & 0xffffU)),
        .z = static_cast<std::int32_t>((static_cast<std::int64_t>(south) * spacing) +
                                       within((random >> 16U) & 0xffffU)),
    };
}

// The four squares whose middles surround a place, eased so that there is no
// crease between them.
struct Blend {
    std::array<std::size_t, 4> squares{};
    std::int64_t along = 0;
    std::int64_t down = 0;

    template <typename Of> [[nodiscard]] std::int64_t interpolate(Of&& of) const {
        const std::int64_t north = (of(squares[0]) * (kOne - along)) + (of(squares[1]) * along);
        const std::int64_t further = (of(squares[2]) * (kOne - along)) + (of(squares[3]) * along);
        return (((north / kOne) * (kOne - down)) + ((further / kOne) * down)) / kOne;
    }
};

std::size_t get_square_index(const Map& map, std::int64_t column, std::int64_t row) {
    const std::int64_t across = map.size;
    return static_cast<std::size_t>(((((row % across) + across) % across) * across) +
                                    (((column % across) + across) % across));
}

// The square whose middle is next to the north-west, and the distance on from
// there.
struct GridPlace {
    std::int64_t column = 0;
    std::int64_t row = 0;
    std::int64_t along = 0;
    std::int64_t down = 0;
};
GridPlace find_grid_place(unsigned bits, std::uint32_t east, std::uint32_t south) {
    const std::int64_t square = get_power_of_two(bits);
    const auto mask = static_cast<std::uint32_t>(kWorldCells - 1);
    const std::uint32_t from_east = (east - static_cast<std::uint32_t>(square / 2)) & mask;
    const std::uint32_t from_south = (south - static_cast<std::uint32_t>(square / 2)) & mask;
    return {
        .column = static_cast<std::int64_t>(from_east >> bits),
        .row = static_cast<std::int64_t>(from_south >> bits),
        .along = ((from_east & static_cast<std::uint32_t>(square - 1)) * kOne) / square,
        .down = ((from_south & static_cast<std::uint32_t>(square - 1)) * kOne) / square,
    };
}

Blend make_blend(const Map& map, unsigned bits, std::uint32_t east, std::uint32_t south) {
    const GridPlace place = find_grid_place(bits, east, south);
    return {
        .squares =
            {
                get_square_index(map, place.column, place.row),
                get_square_index(map, place.column + 1, place.row),
                get_square_index(map, place.column, place.row + 1),
                get_square_index(map, place.column + 1, place.row + 1),
            },
        .along = ease_between(0, kOne, place.along),
        .down = ease_between(0, kOne, place.down),
    };
}

// A smooth curve through all four values, with no corner at any.
std::array<std::int64_t, 4> compute_shares(std::int64_t at) {
    const std::int64_t squared = (at * at) / kOne;
    const std::int64_t cubed = (squared * at) / kOne;
    std::array<std::int64_t, 4> share = {
        (-cubed + (2 * squared) - at) / 2,
        0,
        ((-3 * cubed) + (4 * squared) + at) / 2,
        (cubed - squared) / 2,
    };
    share[1] = kOne - share[0] - share[2] - share[3];
    return share;
}

// Smooth everywhere, since a crease in the beds would show in every cliff.
std::int64_t get_rock_top(const Map& map, unsigned bits, std::uint32_t east, std::uint32_t south) {
    const GridPlace place = find_grid_place(bits, east, south);
    const std::array<std::int64_t, 4> across = compute_shares(place.along);
    const std::array<std::int64_t, 4> down = compute_shares(place.down);
    std::int64_t metres = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        std::int64_t in_row = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            in_row +=
                across.at(i) *
                map.raised[get_square_index(map, place.column + static_cast<std::int64_t>(i) - 1,
                                            place.row + static_cast<std::int64_t>(k) - 1)];
        }
        metres += down.at(k) * in_row;
    }
    return divide_down(metres * world::kStepsPerMetre, kOne * kOne);
}

// In cells. In bigger blocks the walls would come out as a jumble.
constexpr std::int32_t kSmallBedsShow = 16;
// Beds follow the ground with this many smaller sizes of valley.
constexpr std::int32_t kBedValleySizes = 3;
constexpr std::int32_t kGreatBedsShow = 1024;
// In fiftieths of a metre a year: bare rock up to the first, soil from the
// second.
constexpr std::int64_t kBareRain = 15;
constexpr std::int64_t kSoilRain = 40;
constexpr std::int64_t kUnderSoil = kOne / 4;
// In metres: beds show in full up to the first and not at all from the second.
constexpr std::int64_t kThinSediment = 2;
constexpr std::int64_t kDeepSediment = 12;
// In steps.
constexpr std::int64_t kBedsFade = std::int64_t{30} * world::kStepsPerMetre;
constexpr std::int64_t kLowHollow = (std::int64_t{5} * world::kStepsPerMetre) / 2;
constexpr std::int64_t kHighHollow = std::int64_t{8} * world::kStepsPerMetre;

// By size of valley, the map's own first: the reach along the wall in cells,
// and the depth in 256ths of a cell.
constexpr std::array<std::int64_t, 4> kAlcoveWidths = {96, 64, 40, 20};
constexpr std::array<std::int64_t, 4> kAlcoveDepths = {5120, 3584, 2560, 1536};

std::int64_t get_alcove_depth(std::int32_t size, std::int64_t far) {
    const auto which = static_cast<std::size_t>(size);
    if (which >= kAlcoveWidths.size() || far >= kAlcoveWidths.at(which) * 256) {
        return 0;
    }
    return (kAlcoveDepths.at(which) *
            (kOne - ease_between(0, kAlcoveWidths.at(which) * 256, far))) /
           kOne;
}

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): any thread may add to it.
std::atomic<std::uint64_t> lands_made{0};

} // namespace

// The ground at a place with valleys down to some size.
struct MapLand::Terrain {
    std::int64_t height = 0;
    std::int64_t ridges = 0;
    std::int64_t sharp = 0;
    // To the nearest valley line, in parts of a cell, at most the smallest
    // spacing so far.
    std::int64_t line_distance = 0;
    // The nearest place on that line, in cells from here.
    Spot foot;
    std::int64_t foot_distance = kNoLine;
    // Downstream along that line, of any length.
    Spot foot_direction;
};

struct MapLand::Tile {
    std::uint32_t column = 0;
    std::uint32_t row = 0;
    std::int32_t width = 0;
    std::vector<Line> lines;

    [[nodiscard]] const Line& get_line(std::uint32_t from_column, std::uint32_t from_row,
                                       std::int32_t east, std::int32_t south) const {
        const auto at_column = static_cast<std::int32_t>(from_column - column) + east + kTileMargin;
        const auto at_row = static_cast<std::int32_t>(from_row - row) + south + kTileMargin;
        return lines[(static_cast<std::size_t>(at_row) * static_cast<std::size_t>(width)) +
                     static_cast<std::size_t>(at_column)];
    }
};

struct MapLand::TileCache {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<const Tile>> tiles;
};

namespace {

struct Place {
    Spot at;
    MapLand::Terrain terrain;
    Spot stretch;
    std::uint8_t direction = kNowhere;
};

// `cell_spacing` is in cells, `spacing` in units, and `unit_size` is cells to
// a unit.
struct Lattice {
    std::int64_t cell_spacing = 0;
    std::int64_t spacing = 0;
    std::int64_t unit_size = 0;
};

Lattice make_lattice(unsigned bits) {
    const std::int64_t shrunk = get_power_of_two(bits > kWorkedBits ? bits - kWorkedBits : 0);
    return {
        .cell_spacing = get_power_of_two(bits),
        .spacing = get_power_of_two(bits) / shrunk,
        .unit_size = shrunk,
    };
}

// Sends the water to the nearest bigger valley if it is close enough.
bool join_valley(Place& from, const Lattice& lattice, std::int64_t max_distance) {
    const Spot stretch = {
        .x = from.terrain.foot.x / lattice.unit_size,
        .z = from.terrain.foot.z / lattice.unit_size,
    };
    if (from.terrain.foot_distance > max_distance || (stretch.x == 0 && stretch.z == 0)) {
        return false;
    }
    from.stretch = stretch;
    from.direction = kToValley;
    return true;
}

// Picks the steepest way down, each slope varied by up to four tenths so that
// valleys wander and join. A bigger valley within half a cell comes first.
void choose_direction(Place& from, const std::array<const Place*, 8>& neighbours,
                      const Lattice& lattice, std::uint64_t chances) {
    if (join_valley(from, lattice, lattice.cell_spacing * (kParts / 2))) {
        return;
    }
    std::int64_t steepest = 0;
    for (std::size_t way = 0; way < Map::kDirections.size(); ++way) {
        const Map::Direction step = Map::kDirections.at(way);
        const Place& to = *neighbours.at(way);
        const std::int64_t drop = from.terrain.height - to.terrain.height;
        if (drop <= 0) {
            continue;
        }
        const Spot stretch = {
            .x = (step.east * lattice.spacing) + to.at.x - from.at.x,
            .z = (step.south * lattice.spacing) + to.at.z - from.at.z,
        };
        const auto chance = static_cast<std::int64_t>((chances >> (8U * way)) & 0xffU);
        const std::int64_t slope =
            ((drop * kAlong) / get_length(stretch)) * (154 + ((chance * 205) / 256));
        if (slope > steepest) {
            steepest = slope;
            from.stretch = stretch;
            from.direction = static_cast<std::uint8_t>(way);
        }
    }
    if (from.direction == kNowhere) {
        join_valley(from, lattice, lattice.cell_spacing * kParts);
    }
}

// Bends to arrive in the direction of `onward`, so that valleys join
// alongside, as streams do.
Line make_curved_line(const Place& from, Spot onward, const Lattice& lattice) {
    Line line{
        .x = static_cast<std::int32_t>(from.at.x),
        .z = static_cast<std::int32_t>(from.at.z),
        .stretches = {},
        .heights = {},
        .direction = from.direction,
    };
    if (from.direction == kNowhere) {
        return line;
    }
    const std::int64_t length = get_length(from.stretch);
    const std::int64_t onward_length = get_length(onward);
    Spot bend = from.stretch;
    if (onward_length > 0) {
        const std::int64_t bend_length = (std::min(length, lattice.spacing * kParts) * 3) / 4;
        bend = {
            .x = (onward.x * bend_length) / onward_length,
            .z = (onward.z * bend_length) / onward_length,
        };
    }
    const std::array<Spot, kStretches + 1> points = {
        Spot{},
        Spot{
            .x = ((11 * from.stretch.x) - (2 * bend.x)) / 27,
            .z = ((11 * from.stretch.z) - (2 * bend.z)) / 27,
        },
        Spot{
            .x = ((22 * from.stretch.x) - (4 * bend.x)) / 27,
            .z = ((22 * from.stretch.z) - (4 * bend.z)) / 27,
        },
        from.stretch,
    };
    for (std::size_t part = 0; part < kStretches; ++part) {
        const Spot stretch = {
            .x = points.at(part + 1).x - points.at(part).x,
            .z = points.at(part + 1).z - points.at(part).z,
        };
        line.stretches.at(part) = {
            .east = static_cast<std::int32_t>(stretch.x),
            .south = static_cast<std::int32_t>(stretch.z),
            .length = get_length(stretch),
        };
    }
    return line;
}

// The squares of a map, as its valleys are made from them.
struct Squares {
    const Map* map = nullptr;
    std::int64_t square_size = 0;
    std::int64_t spacing = 0;
    std::int64_t unit_size = 0;

    [[nodiscard]] std::int64_t wrap(std::int64_t at) const {
        const std::int64_t across = map->size;
        return ((at % across) + across) % across;
    }
    [[nodiscard]] std::size_t get_index(std::int64_t column, std::int64_t row) const {
        return static_cast<std::size_t>((wrap(row) * map->size) + wrap(column));
    }
    [[nodiscard]] Spot get_water(std::int64_t column, std::int64_t row) const {
        const MapPlace mapped =
            get_water_place(map->seed, map->size, static_cast<std::int32_t>(wrap(column)),
                            static_cast<std::int32_t>(wrap(row)));
        return {
            .x = (mapped.x + (kWorldCells / 2) - (wrap(column) * square_size)) / unit_size,
            .z = (mapped.z + (kWorldCells / 2) - (wrap(row) * square_size)) / unit_size,
        };
    }
    // The point where a valley crosses an edge: 0.2 to 0.8 of the way along.
    [[nodiscard]] std::int64_t get_crossing(std::int64_t column, std::int64_t row,
                                            std::uint64_t south) const {
        const std::uint64_t mixed =
            chance::scramble((map->seed + 77 + south) ^
                             chance::scramble((static_cast<std::uint64_t>(wrap(row)) << 32U) |
                                              static_cast<std::uint64_t>(wrap(column))));
        return (spacing / 5) +
               ((((spacing * 3) / 5) * static_cast<std::int64_t>(mixed & 0xffffU)) / 65536);
    }

    [[nodiscard]] Line make_line(std::int64_t column, std::int64_t row) const {
        const Spot from = get_water(column, row);
        const std::int32_t height = map->heights[get_index(column, row)] * world::kStepsPerMetre;
        Line line{
            .x = static_cast<std::int32_t>(from.x),
            .z = static_cast<std::int32_t>(from.z),
            .stretches = {},
            .heights = {height, height, height, height},
            .direction = map->down[get_index(column, row)],
        };
        if (line.direction >= Map::kNoDirection) {
            return line;
        }
        const Map::Direction way = Map::kDirections.at(line.direction);
        const Spot beyond = get_water(column + way.east, row + way.south);
        const Spot to = {
            .x = (way.east * spacing) + beyond.x,
            .z = (way.south * spacing) + beyond.z,
        };
        Spot edge = {.x = way.east > 0 ? spacing : 0, .z = way.south > 0 ? spacing : 0};
        if (way.south == 0) {
            edge.z = get_crossing(way.east > 0 ? column : column - 1, row, 0);
        } else if (way.east == 0) {
            edge.x = get_crossing(column, way.south > 0 ? row : row - 1, 1);
        }
        const std::array<Spot, 2> pieces = {
            Spot{.x = edge.x - from.x, .z = edge.z - from.z},
            Spot{.x = to.x - edge.x, .z = to.z - edge.z},
        };
        for (std::size_t part = 0; part < 2; ++part) {
            line.stretches.at(part) = {
                .east = static_cast<std::int32_t>(pieces.at(part).x),
                .south = static_cast<std::int32_t>(pieces.at(part).z),
                .length = get_length(pieces.at(part)),
            };
        }
        // It falls evenly all the way.
        const std::int64_t first = line.stretches[0].length;
        const std::int64_t whole = std::max<std::int64_t>(first + line.stretches[1].length, 1);
        const std::int64_t end =
            std::int64_t{map->heights[get_index(column + way.east, row + way.south)]} *
            world::kStepsPerMetre;
        line.heights[1] = static_cast<std::int32_t>(height + (((end - height) * first) / whole));
        line.heights[2] = static_cast<std::int32_t>(end);
        line.heights[3] = line.heights[2];
        return line;
    }
};

} // namespace

bool can_make_land(const Map& map) {
    if (map.size < 2 || map.size > 32768 ||
        !std::has_single_bit(static_cast<std::uint32_t>(map.size))) {
        return false;
    }
    const std::size_t squares =
        static_cast<std::size_t>(map.size) * static_cast<std::size_t>(map.size);
    return map.heights.size() == squares && map.down.size() == squares &&
           map.relief.size() == squares && map.shaped.size() == squares &&
           map.raised.size() == squares && map.cover.size() == squares &&
           map.sediment.size() == squares && map.rain.size() == squares && map.bed_scale > 0 &&
           std::ranges::all_of(map.down, [](std::uint8_t way) { return way <= Map::kNoDirection; });
}

MapLand::MapLand(Map map) : map_(std::move(map)), tile_cache_(std::make_unique<TileCache>()) {
    if (!can_make_land(map_)) {
        throw std::invalid_argument("the map does not have the data to make land from");
    }
    square_bits_ =
        kWorldBits - static_cast<unsigned>(std::countr_zero(static_cast<std::uint32_t>(map_.size)));
    smaller_sizes_ = square_bits_ > kFinestBits
                         ? std::min(static_cast<std::int32_t>((square_bits_ - kFinestBits) / 2),
                                    kMaxSmallerSizes)
                         : 0;
    for (std::int32_t size = 0; size <= smaller_sizes_; ++size) {
        spacing_sum_ += kSteepness.at(static_cast<std::size_t>(size)) * get_spacing(size);
    }
    id_ = lands_made.fetch_add(1) + 1;
    const std::int16_t first = map_.heights.front();
    if (first > 0 &&
        std::ranges::all_of(map_.heights, [first](std::int16_t h) { return h == first; }) &&
        std::ranges::all_of(map_.relief, [](std::uint8_t r) { return r == 0; }) &&
        std::ranges::all_of(map_.cover, [](std::uint8_t c) { return c == 0; })) {
        flat_height_ = std::int32_t{first} * world::kStepsPerMetre;
    }
}

MapLand::~MapLand() = default;

std::int32_t MapLand::get_spacing(std::int32_t size) const {
    return static_cast<std::int32_t>(
        get_power_of_two(square_bits_ - (2U * static_cast<unsigned>(size))));
}

MapPlace MapLand::get_valley_bend(std::int32_t column, std::int32_t row) const {
    const auto mask = static_cast<std::uint32_t>(map_.size - 1);
    const std::uint32_t at_column = static_cast<std::uint32_t>(column) & mask;
    const std::uint32_t at_row = static_cast<std::uint32_t>(row) & mask;
    const Line& line = get_tile(0, at_column, at_row).get_line(at_column, at_row, 0, 0);
    const std::int64_t square = get_power_of_two(square_bits_);
    const std::int64_t shrunk =
        get_power_of_two(square_bits_ > kWorkedBits ? square_bits_ - kWorkedBits : 0);
    return {
        .x = static_cast<std::int32_t>((at_column * square) +
                                       ((line.x + line.stretches[0].east) * shrunk) -
                                       (kWorldCells / 2)),
        .z = static_cast<std::int32_t>(
            (at_row * square) + ((line.z + line.stretches[0].south) * shrunk) - (kWorldCells / 2)),
    };
}

std::int32_t MapLand::get_height(std::int32_t x, std::int32_t z, std::int32_t block) const {
    return get_ground(x, z, block).top;
}

MapLand::Ground MapLand::get_ground(std::int32_t x, std::int32_t z, std::int32_t block) const {
    if (flat_height_) {
        Ground found;
        found.top = *flat_height_;
        found.smooth = *flat_height_;
        found.broad = *flat_height_;
        return found;
    }
    const auto mask = static_cast<std::uint32_t>(kWorldCells - 1);
    const auto half = static_cast<std::uint32_t>(kWorldCells / 2);
    const std::uint32_t east = (static_cast<std::uint32_t>(x) + half) & mask;
    const std::uint32_t south = (static_cast<std::uint32_t>(z) + half) & mask;
    std::int32_t sizes = 0;
    while (sizes < smaller_sizes_ && get_spacing(sizes + 1) >= 4 * std::int64_t{block}) {
        sizes += 1;
    }
    // Leaves out valleys from size `from` down, at the average height of the
    // ground between them.
    const auto get_height_without = [&](const Terrain& so_far, std::int32_t from) {
        std::int64_t height = so_far.height;
        for (std::int32_t size = from; size <= smaller_sizes_; ++size) {
            const std::int64_t distance =
                std::min(so_far.line_distance, get_spacing(size) * (kParts / 4));
            height += (so_far.ridges * kSteepness.at(static_cast<std::size_t>(size)) *
                       compute_round_rise(distance, get_spacing(size), so_far.sharp)) /
                      (spacing_sum_ * (kParts / 2));
        }
        return height;
    };
    const bool beds = block <= kGreatBedsShow;
    // The same for every block size, so that walls run along the same lines in
    // all of them.
    const std::int32_t broad_sizes = beds ? std::min(smaller_sizes_, kBedValleySizes) : sizes;
    Terrain terrain = compute_valley_floor(east, south);
    std::int64_t alcove = get_alcove_depth(0, terrain.foot_distance);
    const auto add_sizes = [&](std::int32_t from, std::int32_t to) {
        for (std::int32_t size = from; size <= to; ++size) {
            add_valleys(terrain, east, south, size);
            alcove = std::max(alcove, get_alcove_depth(size, terrain.foot_distance));
        }
    };
    add_sizes(1, std::min(sizes, broad_sizes));
    Ground found;
    std::int64_t sharpness = terrain.sharp;
    if (sizes <= broad_sizes) {
        found.smooth = static_cast<std::int32_t>(get_height_without(terrain, sizes + 1));
        add_sizes(sizes + 1, broad_sizes);
        found.broad = static_cast<std::int32_t>(get_height_without(terrain, broad_sizes + 1));
    } else {
        found.broad = static_cast<std::int32_t>(get_height_without(terrain, broad_sizes + 1));
        add_sizes(broad_sizes + 1, sizes);
        found.smooth = static_cast<std::int32_t>(get_height_without(terrain, sizes + 1));
        sharpness = terrain.sharp;
    }
    found.alcove = static_cast<std::int32_t>(alcove);
    found.top = found.smooth;
    if (beds) {
        add_beds(found, east, south, sharpness, block);
    }
    return found;
}

void MapLand::add_beds(Ground& found, std::uint32_t east, std::uint32_t south,
                       std::int64_t sharpness, std::int32_t block) const {
    const Blend blend = make_blend(map_, square_bits_, east, south);
    const std::int64_t rain =
        blend.interpolate([&](std::size_t at) { return std::int64_t{map_.rain[at]} * kOne; });
    const std::int64_t sediment =
        blend.interpolate([&](std::size_t at) { return std::int64_t{map_.sediment[at]} * kOne; });
    const std::int64_t bareness =
        std::max(sharpness, kOne - ease_between(kBareRain * kOne, kSoilRain * kOne, rain));
    std::int64_t strength = kUnderSoil + (((kOne - kUnderSoil) * bareness) / kOne);
    strength =
        (strength * (kOne - ease_between(kThinSediment * kOne, kDeepSediment * kOne, sediment))) /
        kOne;
    strength = (strength * ease_between(0, kDryAt, found.smooth)) / kOne;
    const std::int64_t above_rock = found.broad - get_rock_top(map_, square_bits_, east, south);
    const std::int64_t beds_end =
        -blend.interpolate([&](std::size_t at) { return std::int64_t{map_.cover[at]} * kOne; }) *
        50 * world::kStepsPerMetre / kOne;
    strength = (strength * ease_between(beds_end - kBedsFade, beds_end, above_rock)) / kOne;
    strength = (strength * (kOne - ease_between(0, kBedsFade, above_rock))) / kOne;
    const std::int64_t scale = map_.bed_scale;
    const Bedding beds = get_bedding(block);
    found.has_beds = true;
    found.bed_smooth = (above_rock * kOne) / scale;
    found.bed_strength = static_cast<std::int32_t>(std::max<std::int64_t>(strength, 0));
    found.terrace = find_terrace(beds, found.bed_smooth);
    const BeddedGround great =
        compute_bedded_ground(kGreatBeds, map_.seed, found.bed_smooth, beds.hollows);
    const BeddedGround small =
        beds.has_small_beds
            ? compute_bedded_ground(kSmallBeds, map_.seed, great.height, beds.hollows)
            : BeddedGround{.height = great.height};
    // The great beds' ground never rises twice as fast as the smooth ground,
    // so half its height is a safe bound.
    found.above_edge = beds.has_small_beds ? std::min(great.above_bottom, small.above_bottom / 2)
                                           : great.above_bottom;
    if (strength <= 0) {
        return;
    }
    found.top = get_bedded_top(found, small.height);
}

Bedding MapLand::get_bedding(std::int32_t block) const {
    const std::int64_t scale = map_.bed_scale;
    return {
        .seed = map_.seed,
        .hollows =
            {
                .min_height = (kLowHollow * kOne) / scale,
                .max_height = (kHighHollow * kOne) / scale,
            },
        .has_small_beds = block <= kSmallBedsShow,
    };
}

std::int32_t MapLand::get_bedded_top(const Ground& at, std::int64_t bed_height) const {
    if (!at.has_beds) {
        return at.top;
    }
    const std::int64_t above = divide_down((bed_height - at.bed_smooth) * map_.bed_scale, kOne);
    return at.smooth + static_cast<std::int32_t>((above * at.bed_strength) / kOne);
}

std::int32_t MapLand::get_hollow_height(const BedEdge& edge) const {
    return static_cast<std::int32_t>(divide_down((edge.roof - edge.foot) * map_.bed_scale, kOne));
}

// NOLINTBEGIN(misc-no-recursion)
MapLand::Terrain MapLand::compute_terrain(std::uint32_t east, std::uint32_t south,
                                          std::int32_t sizes) const {
    Terrain terrain = compute_valley_floor(east, south);
    for (std::int32_t size = 1; size <= sizes; ++size) {
        add_valleys(terrain, east, south, size);
    }
    return terrain;
}

MapLand::Terrain MapLand::compute_valley_floor(std::uint32_t east, std::uint32_t south) const {
    const std::int64_t square = get_power_of_two(square_bits_);
    const unsigned shift = square_bits_ > kWorkedBits ? square_bits_ - kWorkedBits : 0;
    const std::int64_t unit_size = get_power_of_two(shift);
    const std::int64_t spacing = square / unit_size;
    const std::int64_t widened = get_power_of_two(kWorkedBits - (square_bits_ - shift));
    const std::uint32_t column = east >> square_bits_;
    const std::uint32_t row = south >> square_bits_;
    const Spot here = {
        .x = (east & static_cast<std::uint32_t>(square - 1)) / unit_size,
        .z = (south & static_cast<std::uint32_t>(square - 1)) / unit_size,
    };
    const Tile& lines = get_tile(0, column, row);

    const std::int64_t reference = lines.get_line(column, row, 0, 0).heights[0];
    std::int64_t weights = 0;
    std::int64_t weighted_sum = 0;
    std::int64_t nearest = kNoLine;
    Spot foot;
    Spot foot_way;
    // Counts a stretch of line, or a single place, towards the floor.
    const auto add_line = [&](Spot start, std::int64_t start_height, Spot stretch,
                              std::int64_t length, std::int64_t end_height) {
        const Reach found = measure_reach(here, start, stretch, length);
        if (found.distance < nearest) {
            nearest = found.distance;
            foot = {
                .x = start.x + ((stretch.x * found.along) / kAlong) - here.x,
                .z = start.z + ((stretch.z * found.along) / kAlong) - here.z,
            };
            foot_way = stretch;
        }
        const std::int64_t far = std::max(found.distance * widened, kNearest);
        if (far >= kMaxReach) {
            return;
        }
        // Falls to nothing at the edge of reach, so that a line coming into
        // reach makes no crease.
        const std::int64_t inside = ((kMaxReach - far) * kOne) / kMaxReach;
        const std::int64_t weight = ((kWeight / far) * ((inside * inside) / kOne)) / kOne;
        const std::int64_t height =
            start_height + (((end_height - start_height) * found.along) / kAlong);
        weights += weight;
        weighted_sum += weight * (height - reference);
    };
    for (const Neighbour& beside : kNeighbours) {
        const Line& line = lines.get_line(column, row, beside.east, beside.south);
        const bool is_inner = std::abs(beside.east) <= 1 && std::abs(beside.south) <= 1;
        Spot start = {
            .x = (beside.east * spacing) + line.x,
            .z = (beside.south * spacing) + line.z,
        };
        if (line.direction >= Map::kNoDirection) {
            // The sea has no valleys, but the ground rises from it as from a
            // river.
            if (is_inner) {
                add_line(start, line.heights[0], {}, 0, line.heights[0]);
            }
            continue;
        }
        const Map::Direction way = Map::kDirections.at(line.direction);
        if (!is_inner &&
            (std::abs(beside.east + way.east) > 1 || std::abs(beside.south + way.south) > 1)) {
            continue;
        }
        for (std::size_t part = 0; part < 2; ++part) {
            const Line::Stretch& piece = line.stretches.at(part);
            const Spot stretch = {.x = piece.east, .z = piece.south};
            add_line(start, line.heights.at(part), stretch, piece.length,
                     line.heights.at(part + 1));
            start = {.x = start.x + stretch.x, .z = start.z + stretch.z};
        }
    }

    const Blend blend = make_blend(map_, square_bits_, east, south);
    const std::int64_t ridges = blend.interpolate([&](std::size_t index) {
        return std::int64_t{map_.relief[index]} * 10 * world::kStepsPerMetre * kOne;
    });
    const auto share = [&](Map::ShapedBy shaped) {
        return blend.interpolate([&](std::size_t index) {
            return map_.shaped[index] == shaped ? kOne : std::int64_t{0};
        });
    };
    const std::int64_t ice = share(Map::ShapedBy::Ice);
    const std::int64_t sediment = share(Map::ShapedBy::Sediment);

    const std::int64_t floor = reference + (weights > 0 ? divide_down(weighted_sum, weights) : 0);
    // Ridges die away towards the sea, so that the shore is where the floor
    // meets it.
    const std::int64_t dryness = ease_between(0, kDryAt, floor);
    Terrain terrain;
    terrain.ridges = ((ridges / kOne) * dryness) / kOne;
    terrain.line_distance =
        std::min(nearest == kNoLine ? kNoLine : nearest * unit_size, square * kParts);
    if (nearest != kNoLine) {
        terrain.foot = {.x = foot.x * unit_size, .z = foot.z * unit_size};
        terrain.foot_distance = nearest * unit_size;
        terrain.foot_direction = foot_way;
    }
    const std::int64_t sharpness =
        std::clamp(((terrain.ridges - kRoundBelow) * kOne) / (kSharpAbove - kRoundBelow),
                   std::int64_t{0}, kOne);
    terrain.sharp = std::max(ice, sharpness);
    const std::int64_t half_way = square * (kParts / 2);
    const std::int64_t distance_share = (terrain.line_distance * kOne) / half_way;
    const std::int64_t cut =
        (compute_round_rise(terrain.line_distance, square, sharpness) * kOne) / half_way;
    const std::int64_t rise =
        (((kOne - ice - sediment) * cut) + (ice * compute_ice_rise(distance_share)) +
         (sediment * compute_sediment_rise(distance_share))) /
        kOne;
    // Each size gets a share of the ridges' height by its spacing and
    // steepness.
    const std::int64_t share_of_ridges = (terrain.ridges * kSteepness[0] * square) / spacing_sum_;
    terrain.height = floor + ((share_of_ridges * rise) / kOne);
    return terrain;
}

void MapLand::add_valleys(Terrain& terrain, std::uint32_t east, std::uint32_t south,
                          std::int32_t size) const {
    const unsigned bits = square_bits_ - (2U * static_cast<unsigned>(size));
    const std::int64_t cell_spacing = get_power_of_two(bits);
    const unsigned shift = bits > kWorkedBits ? bits - kWorkedBits : 0;
    const std::int64_t unit_size = get_power_of_two(shift);
    const std::int64_t spacing = cell_spacing / unit_size;
    const std::uint32_t column = east >> bits;
    const std::uint32_t row = south >> bits;
    const Tile& lines = get_tile(size, column, row);
    const Spot here = {
        .x = (east & static_cast<std::uint32_t>(cell_spacing - 1)) / unit_size,
        .z = (south & static_cast<std::uint32_t>(cell_spacing - 1)) / unit_size,
    };
    // Every line that is not looked at is further off than this: see
    // docs/land.md.
    const std::int64_t max_distance = (cell_spacing * kParts * 85) / 100;
    std::int64_t nearest = std::min(terrain.foot_distance, max_distance) / unit_size;
    bool is_nearer = false;
    Spot foot;
    Spot foot_way;
    for (const Neighbour& beside : kNeighbours) {
        const Line& line = lines.get_line(column, row, beside.east, beside.south);
        if (line.direction == kNowhere) {
            continue;
        }
        const Spot first = {
            .x = (beside.east * spacing) + line.x,
            .z = (beside.south * spacing) + line.z,
        };
        Spot low = first;
        Spot high = first;
        Spot end = first;
        for (const Line::Stretch& stretch : line.stretches) {
            end = {.x = end.x + stretch.east, .z = end.z + stretch.south};
            low = {.x = std::min(low.x, end.x), .z = std::min(low.z, end.z)};
            high = {.x = std::max(high.x, end.x), .z = std::max(high.z, end.z)};
        }
        const std::int64_t box_distance = std::max(
            {low.x - here.x, here.x - high.x, low.z - here.z, here.z - high.z, std::int64_t{0}});
        // Skip a line whose bounding box is already too far.
        if (box_distance * kParts >= nearest) {
            continue;
        }
        Spot start = first;
        for (const Line::Stretch& part : line.stretches) {
            const Spot stretch = {.x = part.east, .z = part.south};
            const Reach found = measure_reach(here, start, stretch, part.length);
            if (found.distance < nearest) {
                nearest = found.distance;
                is_nearer = true;
                foot = {
                    .x = start.x + ((stretch.x * found.along) / kAlong) - here.x,
                    .z = start.z + ((stretch.z * found.along) / kAlong) - here.z,
                };
                foot_way = stretch;
            }
            start = {.x = start.x + stretch.x, .z = start.z + stretch.z};
        }
    }
    if (is_nearer) {
        terrain.foot = {.x = foot.x * unit_size, .z = foot.z * unit_size};
        terrain.foot_distance = nearest * unit_size;
        terrain.foot_direction = foot_way;
    }
    terrain.line_distance = std::min({terrain.line_distance, terrain.foot_distance, max_distance});
    terrain.height += (terrain.ridges * kSteepness.at(static_cast<std::size_t>(size)) *
                       compute_round_rise(terrain.line_distance, cell_spacing, terrain.sharp)) /
                      (spacing_sum_ * (kParts / 2));
}

const MapLand::Tile& MapLand::get_tile(std::int32_t size, std::uint32_t column,
                                       std::uint32_t row) const {
    const unsigned bits = square_bits_ - (2U * static_cast<unsigned>(size));
    const std::uint32_t cells = std::uint32_t{1} << (kWorldBits - bits);
    const std::uint32_t size_in_cells = std::min(static_cast<std::uint32_t>(kTileSize), cells);
    const std::uint32_t first_column = column & ~(size_in_cells - 1U);
    const std::uint32_t first_row = row & ~(size_in_cells - 1U);
    const std::uint64_t key = (static_cast<std::uint64_t>(size) << 56U) |
                              (std::uint64_t{first_row} << 28U) | first_column;
    struct Recent {
        std::uint64_t land = 0;
        std::uint64_t key = 0;
        std::shared_ptr<const Tile> tile;
    };
    // Each thread remembers its last tile of each size, to work without the
    // lock.
    thread_local std::array<Recent, kMaxSmallerSizes + 1> recent;
    Recent& last = recent.at(static_cast<std::size_t>(size));
    if (last.land == id_ && last.key == key) {
        return *last.tile;
    }
    std::shared_ptr<const Tile> found;
    {
        const std::scoped_lock lock(tile_cache_->mutex);
        const auto kept = tile_cache_->tiles.find(key);
        if (kept != tile_cache_->tiles.end()) {
            found = kept->second;
        }
    }
    if (!found) {
        // Made without the lock, since it asks for tiles of the sizes above.
        // Two threads may make the same tile, and one is kept.
        std::shared_ptr<const Tile> new_tile = make_tile(size, first_column, first_row);
        const std::scoped_lock lock(tile_cache_->mutex);
        if (tile_cache_->tiles.size() >= kMaxTiles) {
            tile_cache_->tiles.clear();
        }
        found = tile_cache_->tiles.emplace(key, std::move(new_tile)).first->second;
    }
    last = {.land = id_, .key = key, .tile = std::move(found)};
    return *last.tile;
}

std::shared_ptr<const MapLand::Tile> MapLand::make_map_tile(std::uint32_t column,
                                                            std::uint32_t row) const {
    const Lattice lattice = make_lattice(square_bits_);
    const Squares squares = {
        .map = &map_,
        .square_size = lattice.cell_spacing,
        .spacing = lattice.spacing,
        .unit_size = lattice.unit_size,
    };
    const std::int32_t core = std::min(kTileSize, map_.size);
    Tile tile{.column = column, .row = row, .width = core + (2 * kTileMargin), .lines = {}};
    tile.lines.reserve(static_cast<std::size_t>(tile.width) * static_cast<std::size_t>(tile.width));
    for (std::int32_t k = -kTileMargin; k < core + kTileMargin; ++k) {
        for (std::int32_t i = -kTileMargin; i < core + kTileMargin; ++i) {
            tile.lines.push_back(
                squares.make_line(std::int64_t{column} + i, std::int64_t{row} + k));
        }
    }
    return std::make_shared<const Tile>(std::move(tile));
}

std::shared_ptr<const MapLand::Tile> MapLand::make_tile(std::int32_t size, std::uint32_t column,
                                                        std::uint32_t row) const {
    if (size == 0) {
        return make_map_tile(column, row);
    }
    const unsigned bits = square_bits_ - (2U * static_cast<unsigned>(size));
    const Lattice lattice = make_lattice(bits);
    const auto cells = static_cast<std::int32_t>(get_power_of_two(kWorldBits - bits));
    const std::int32_t core = std::min(kTileSize, cells);
    // Each size has places of its own.
    const std::uint64_t seed = chance::scramble(map_.seed + static_cast<std::uint64_t>(size));

    // Two more rings, for the directions of the outermost lines.
    const std::int32_t width = core + (2 * (kTileMargin + 2));
    std::vector<Place> places(static_cast<std::size_t>(width) * static_cast<std::size_t>(width));
    const auto place = [&](std::int32_t i, std::int32_t k) -> Place& {
        return places[(static_cast<std::size_t>(k) * static_cast<std::size_t>(width)) +
                      static_cast<std::size_t>(i)];
    };
    const auto first_column = static_cast<std::int32_t>(column) - kTileMargin - 2;
    const auto first_row = static_cast<std::int32_t>(row) - kTileMargin - 2;
    for (std::int32_t k = 0; k < width; ++k) {
        for (std::int32_t i = 0; i < width; ++i) {
            const MapPlace mapped = get_smaller_place(seed, cells, first_column + i, first_row + k);
            const auto east = static_cast<std::uint32_t>(mapped.x);
            const auto south = static_cast<std::uint32_t>(mapped.z);
            place(i, k).at = {
                .x = (east & static_cast<std::uint32_t>(lattice.cell_spacing - 1)) /
                     lattice.unit_size,
                .z = (south & static_cast<std::uint32_t>(lattice.cell_spacing - 1)) /
                     lattice.unit_size,
            };
            place(i, k).terrain = compute_terrain(east, south, size - 1);
        }
    }

    const auto wrapped = [cells](std::int32_t cell) {
        return static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell) &
                                          static_cast<std::uint32_t>(cells - 1));
    };
    for (std::int32_t k = 1; k + 1 < width; ++k) {
        for (std::int32_t i = 1; i + 1 < width; ++i) {
            std::array<const Place*, 8> neighbours{};
            for (std::size_t way = 0; way < Map::kDirections.size(); ++way) {
                neighbours.at(way) =
                    &place(i + Map::kDirections.at(way).east, k + Map::kDirections.at(way).south);
            }
            choose_direction(
                place(i, k), neighbours, lattice,
                chance::scramble(seed ^ chance::scramble((wrapped(first_row + k) << 32U) |
                                                         wrapped(first_column + i))));
        }
    }

    Tile tile{.column = column, .row = row, .width = core + (2 * kTileMargin), .lines = {}};
    tile.lines.reserve(static_cast<std::size_t>(tile.width) * static_cast<std::size_t>(tile.width));
    for (std::int32_t k = 2; k + 2 < width; ++k) {
        for (std::int32_t i = 2; i + 2 < width; ++i) {
            const Place& from = place(i, k);
            // The way the water goes on from where this line ends.
            Spot onward = from.terrain.foot_direction;
            if (from.direction < Map::kDirections.size()) {
                const Map::Direction step = Map::kDirections.at(from.direction);
                onward = place(i + step.east, k + step.south).stretch;
            }
            tile.lines.push_back(make_curved_line(from, onward, lattice));
        }
    }
    return std::make_shared<const Tile>(std::move(tile));
}
// NOLINTEND(misc-no-recursion)

} // namespace land
