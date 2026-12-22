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

// The smallest valleys are two to this many cells apart: 32 m.
constexpr unsigned kFinestBits = 6;
// The most sizes of valley there can be below the map's own.
constexpr std::int32_t kMostSmaller = 10;
// Places are worked out in units that make the spacing of a lattice two to
// this at the most, so that the sums below have room: a cell, for any
// lattice finer than 8 km.
constexpr unsigned kWorkedBits = 14;
// Distances are in this many parts of a unit.
constexpr std::int64_t kParts = 256;
// A line counts towards the floor from nearer than this, in parts of a
// spacing of two to the twenty-second: 1.1 spacings. Every line that is left
// out of the looking is further off than that. Lines are looked for among
// those that start or end in the three squares by three round a place; any
// other lies wholly in squares further out, and comes no nearer the three by
// three than 0.2 of a square, which is 1.2 from the place.
constexpr std::int64_t kOutOfReach = 4'613'734;
constexpr auto kWeight = static_cast<std::int64_t>(std::uint64_t{1} << 42U);
// Nothing is nearer a line than this for the weighing, in the same parts: so
// that no weight is too big for the sums.
constexpr std::int64_t kNearest = 64;
// How far it is to a line when there is none.
constexpr auto kNoLine = static_cast<std::int64_t>(std::uint64_t{1} << 60U);

// What has been worked out is kept in tiles of this many cells of a lattice
// each way, with what is needed of the cells round them.
constexpr std::int32_t kCore = 32;
constexpr std::int32_t kRim = 2;
constexpr std::size_t kMostKept = 1024;

// How steep the sides of the valleys of each size are, against those of the
// map's own, in parts of 256: the map's own first. The side of a big valley
// is gentler on the whole than the sides of the valleys cut into it, down to
// valleys a few hundred metres apart; below that the ground is smooth more
// than it is cut.
constexpr std::array<std::int64_t, kMostSmaller + 1> kSteep = {
    256, 384, 448, 384, 256, 180, 128, 90, 64, 45, 32,
};
// Rounded ground stops rising this far from a valley line, in parts of 256
// of the way to the next line; and it rises this much faster to begin with
// than ground that rises evenly, in parts of 256, so that half way to the
// next line the two are as high as each other.
constexpr std::int64_t kLevelsOff = 154;
constexpr std::int64_t kRoundSteeper = 439;
// The floor between valleys has all its ridges where it is this far above
// the sea, in steps, and fewer below.
constexpr std::int64_t kDryAt = std::int64_t{40} * world::kStepsPerMetre;
// Ridges lower than the first of these are all rounded, in steps, and
// ridges higher than the second all sharp, where water cut the ground.
constexpr std::int64_t kRoundBelow = std::int64_t{600} * world::kStepsPerMetre;
constexpr std::int64_t kSharpAbove = std::int64_t{1500} * world::kStepsPerMetre;

// Where the water of a place of a smaller lattice goes, besides the eight
// ways of Map::kWays: straight to the nearest bigger valley, or nowhere.
constexpr std::uint8_t kToValley = 8;
constexpr std::uint8_t kNowhere = 9;

struct Spot {
    std::int64_t x = 0;
    std::int64_t z = 0;
};

constexpr std::int64_t two_to(unsigned bits) {
    return static_cast<std::int64_t>(std::uint64_t{1} << bits);
}

// The whole number that is the square root of another, rounded down.
std::int64_t root(std::int64_t square) {
    // The machine's square root is near enough to start from, wherever it is
    // run; what is given back is put right exactly.
    auto found = static_cast<std::int64_t>(std::sqrt(static_cast<double>(square)));
    while (found * found > square) {
        found -= 1;
    }
    while ((found + 1) * (found + 1) <= square) {
        found += 1;
    }
    return found;
}

std::int64_t floor_div(std::int64_t value, std::int64_t by) {
    const std::int64_t whole = value / by;
    return (value % by != 0 && (value < 0) != (by < 0)) ? whole - 1 : whole;
}

// How far a place is from a stretch of line, in parts of a unit, and how far
// along the stretch the nearest of it is: in parts of kAlong.
constexpr std::int64_t kAlong = 1'048'576;
struct Reach {
    std::int64_t far = 0;
    std::int64_t along = 0;
};
// `length` is how long the stretch is, in parts of a unit.
Reach reach(Spot from, Spot start, Spot stretch, std::int64_t length) {
    const Spot out = {.x = from.x - start.x, .z = from.z - start.z};
    const std::int64_t whole = (stretch.x * stretch.x) + (stretch.z * stretch.z);
    const std::int64_t along = (out.x * stretch.x) + (out.z * stretch.z);
    if (whole == 0 || along <= 0) {
        return {.far = root(((out.x * out.x) + (out.z * out.z)) * kParts * kParts), .along = 0};
    }
    if (along >= whole) {
        const Spot past = {.x = out.x - stretch.x, .z = out.z - stretch.z};
        return {
            .far = root(((past.x * past.x) + (past.z * past.z)) * kParts * kParts),
            .along = kAlong,
        };
    }
    const std::int64_t aside = std::abs((out.x * stretch.z) - (out.z * stretch.x));
    return {.far = (aside * kParts * kParts) / length, .along = (along * kAlong) / whole};
}

std::int64_t length_of(Spot stretch) {
    return root(((stretch.x * stretch.x) + (stretch.z * stretch.z)) * kParts * kParts);
}

// How far up the ground is at a distance from a valley line, as the distance
// from a line that ground rising evenly would be as high at: both in parts
// of a cell. `apart` is how far apart the lines are, in cells, and `sharp`
// how much of the ground is sharp, in parts of kOne. Sharp ground rises
// evenly all the way to a crest. Rounded ground rises steeply from the line
// and less and less steeply after, as a hill does that soil creeps down, and
// is level from six tenths of the way to the next line.
std::int64_t rounded(std::int64_t far, std::int64_t apart, std::int64_t sharp) {
    const std::int64_t level = (apart * kParts * kLevelsOff) / 256;
    const std::int64_t within = std::min(far, level);
    const std::int64_t round = ((within - ((within * within) / (2 * level))) * kRoundSteeper) / 256;
    return round + (((far - round) * sharp) / 65536);
}

// A change that starts and ends gently: nothing below `from`, kOne above
// `to`, and smoothly between. All in parts of kOne.
constexpr std::int64_t kOne = 65536;
std::int64_t eased(std::int64_t from, std::int64_t to, std::int64_t at) {
    const std::int64_t part = std::clamp(((at - from) * kOne) / (to - from), std::int64_t{0}, kOne);
    return (((part * part) / kOne) * ((3 * kOne) - (2 * part))) / kOne;
}

// How the ground rises from a valley line, for ground that was not cut by
// running water: how far up it is, against how far from the line, both in
// parts of kOne of what they are half way to the next line.
//
// Ice leaves a floor that is nearly level, walls that steepen and ease off
// again, and slopes above them that go on up to a crest.
std::int64_t iced_rise(std::int64_t out) {
    const std::int64_t walls = (40632 * eased(1311, 27525, out)) / kOne;
    const std::int64_t above = (((39322 * out) / kOne) * eased(0, 32768, out)) / kOne;
    return walls + above;
}

// What was laid down lies level near the line, and rises beyond.
std::int64_t laid_rise(std::int64_t out) {
    return (out * eased(19661, 58982, out)) / kOne;
}

// The valley line that starts at the place of a cell of a lattice: a curve,
// kept as a few straight stretches end to end.
constexpr std::size_t kStretches = 3;
struct Line {
    // Where it starts, from the corner of its cell.
    std::int32_t x = 0;
    std::int32_t z = 0;
    // How far each stretch goes, and how long it is in parts of a unit.
    struct Stretch {
        std::int32_t east = 0;
        std::int32_t south = 0;
        std::int64_t length = 0;
    };
    std::array<Stretch, kStretches> stretches;
    // For a valley of the map: how high it is where it starts and at the
    // end of each stretch, in steps.
    std::array<std::int32_t, kStretches + 1> heights{};
    // Which way it goes: one of Map::kWays, kToValley or kNowhere. For a
    // valley of the map, one of Map::kWays, or Map::kNoWay for a square of
    // sea, which has a place and no line.
    std::uint8_t way = kNowhere;
};

// The cells round a place, five each way, nearest first: so that the nearest
// line is found early and most of the others need no working out.
struct Beside {
    std::int32_t east = 0;
    std::int32_t south = 0;
};
constexpr std::array<Beside, 25> kBeside = [] {
    std::array<Beside, 25> beside{};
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

// Where the place of a cell of one of the smaller lattices is: from a tenth
// to nine tenths of the way across the cell each way, in cells east and
// south of the world's north-west corner. `cells` is how many cells the
// lattice has each way, and the column and row may be off its edge.
MapPlace smaller_place(std::uint64_t seed, std::int32_t cells, std::int32_t column,
                       std::int32_t row) {
    const auto mask = static_cast<std::uint32_t>(cells - 1);
    const std::uint64_t east = static_cast<std::uint32_t>(column) & mask;
    const std::uint64_t south = static_cast<std::uint32_t>(row) & mask;
    const std::uint64_t mixed = chance::scrambled(seed ^ chance::scrambled((south << 32U) | east));
    const std::int64_t apart = kWorldCells / cells;
    const auto within = [apart](std::uint64_t chance) {
        return (apart / 10) + ((((apart * 8) / 10) * static_cast<std::int64_t>(chance)) / 65536);
    };
    return {
        .x = static_cast<std::int32_t>((static_cast<std::int64_t>(east) * apart) +
                                       within(mixed & 0xffffU)),
        .z = static_cast<std::int32_t>((static_cast<std::int64_t>(south) * apart) +
                                       within((mixed >> 16U) & 0xffffU)),
    };
}

// What a map says of its squares at a place between the middles of the four
// nearest, eased from each middle to the next so that there is no crease
// along the lines between middles.
struct Blend {
    std::array<std::size_t, 4> squares{};
    // How far the place is from the western two towards the eastern, and
    // from the northern two towards the southern, in parts of kOne.
    std::int64_t along = 0;
    std::int64_t down = 0;

    // `of` gives what the map says of a square, which may be up to two to
    // the thirty-sixth.
    template <typename Of> [[nodiscard]] std::int64_t between(Of&& of) const {
        const std::int64_t north = (of(squares[0]) * (kOne - along)) + (of(squares[1]) * along);
        const std::int64_t further = (of(squares[2]) * (kOne - along)) + (of(squares[3]) * along);
        return (((north / kOne) * (kOne - down)) + ((further / kOne) * down)) / kOne;
    }
};

// The square of a map that a column and row come to, which may be off its
// edge.
std::size_t square_of(const Map& map, std::int64_t column, std::int64_t row) {
    const std::int64_t across = map.across;
    return static_cast<std::size_t>(((((row % across) + across) % across) * across) +
                                    (((column % across) + across) % across));
}

// Where a place is among the middles of a map's squares: the column and row
// of the square whose middle is next to the north-west, and how far on from
// that middle the place is each way, in parts of kOne.
struct Among {
    std::int64_t column = 0;
    std::int64_t row = 0;
    std::int64_t along = 0;
    std::int64_t down = 0;
};
Among among(unsigned bits, std::uint32_t east, std::uint32_t south) {
    const std::int64_t square = two_to(bits);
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

Blend blend_at(const Map& map, unsigned bits, std::uint32_t east, std::uint32_t south) {
    const Among place = among(bits, east, south);
    return {
        .squares =
            {
                square_of(map, place.column, place.row),
                square_of(map, place.column + 1, place.row),
                square_of(map, place.column, place.row + 1),
                square_of(map, place.column + 1, place.row + 1),
            },
        .along = eased(0, kOne, place.along),
        .down = eased(0, kOne, place.down),
    };
}

// How much each of four values in a row counts for at a place between the
// middle two, `at` parts of kOne of the way from the second to the third:
// in parts of kOne, which they add up to. The curve through the values that
// this makes passes through every one of them and has no corner at any.
std::array<std::int64_t, 4> shares(std::int64_t at) {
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

// How high the top of the old rock would stand at a place, in steps: what
// the map says for each square at its middle, and smoothly between, with no
// crease anywhere, since a crease in the beds would show in every cliff.
std::int64_t raised_at(const Map& map, unsigned bits, std::uint32_t east, std::uint32_t south) {
    const Among place = among(bits, east, south);
    const std::array<std::int64_t, 4> across = shares(place.along);
    const std::array<std::int64_t, 4> down = shares(place.down);
    std::int64_t metres = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        std::int64_t in_row = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            in_row += across.at(i) *
                      map.raised[square_of(map, place.column + static_cast<std::int64_t>(i) - 1,
                                           place.row + static_cast<std::int64_t>(k) - 1)];
        }
        metres += down.at(k) * in_row;
    }
    return floor_div(metres * world::kStepsPerMetre, kOne * kOne);
}

// The beds show in blocks no bigger than these, in cells: the small beds
// and the great. In bigger blocks a wall would be told from heights further
// apart than the walls are, and would come out as a jumble.
constexpr std::int32_t kSmallBedsShow = 16;
// Whether a bed stands at a place goes by the ground with valleys of this
// many sizes below the map's own in it, and none smaller: on a map of 8 km
// squares, valleys down to 128 m apart.
constexpr std::int32_t kBedSizes = 3;
constexpr std::int32_t kGreatBedsShow = 1024;
// Rain, in the map's fiftieths of a metre a year: with this little or less
// the rock is bare, and with this much or more there is soil over it.
constexpr std::int64_t kBareRain = 15;
constexpr std::int64_t kSoilRain = 40;
// Under soil the beds show a quarter as much as in bare rock.
constexpr std::int64_t kUnderSoil = kOne / 4;
// What was laid down hides the beds: not at all up to the first of these
// depths, in metres, and altogether from the second.
constexpr std::int64_t kThinLaid = 2;
constexpr std::int64_t kDeepLaid = 12;
// The beds fade out over this far below where they end and above the top of
// the old rock, in steps.
constexpr std::int64_t kBedsFade = std::int64_t{30} * world::kStepsPerMetre;
// The lowest and the highest a hollow is from floor to roof, in steps.
constexpr std::int64_t kLowHollow = (std::int64_t{5} * world::kStepsPerMetre) / 2;
constexpr std::int64_t kHighHollow = std::int64_t{8} * world::kStepsPerMetre;

// Where a valley's line runs under the edge of a bed, its water hollows the
// wall out: an alcove. For each size of valley that has one, the map's own
// first: how far from the line the alcove reaches along the wall, in cells,
// and how far in it goes at the line itself, in parts of 256 of a cell: 20,
// 14, 10 and 6 cells. The
// map's rivers make alcoves 48 m either way and 10 m deep, and valleys 128 m
// apart, alcoves 10 m either way and 3 m deep. The smallest valleys of all
// make none: they are so close together that their alcoves ran into one
// another all along a wall.
constexpr std::array<std::int64_t, 4> kAlcoveWide = {96, 64, 40, 20};
constexpr std::array<std::int64_t, 4> kAlcoveDeep = {5120, 3584, 2560, 1536};

// How far in the water of a valley of a size has worked at a place that is
// `far` from the valley's line, in parts of 256 of a cell both: all the way
// at the line, easing to nothing at the alcove's end.
std::int64_t alcove_by(std::int32_t size, std::int64_t far) {
    const auto which = static_cast<std::size_t>(size);
    if (which >= kAlcoveWide.size() || far >= kAlcoveWide.at(which) * 256) {
        return 0;
    }
    return (kAlcoveDeep.at(which) * (kOne - eased(0, kAlcoveWide.at(which) * 256, far))) / kOne;
}

// Numbers each land as it is made.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): any thread may add to it.
std::atomic<std::uint64_t> lands_made{0};

} // namespace

// How the land lies at a place, as far as the valleys of some size.
struct MapLand::Lie {
    // How high the ground is, in steps.
    std::int64_t height = 0;
    // How high the ridges stand hereabouts, in steps, and how much of the
    // ground is sharp, in parts of kOne.
    std::int64_t ridges = 0;
    std::int64_t sharp = 0;
    // How far it is to the nearest valley line, in parts of a cell, and no
    // more than the lines of the smallest size so far are apart.
    std::int64_t near = 0;
    // Where the nearest of that line is, in cells from the place, and how
    // far that is, in parts of a cell: kNoLine if there is none in reach.
    Spot foot;
    std::int64_t foot_far = kNoLine;
    // Which way that line runs there, downstream: of any length, or nothing
    // if it is a place on its own.
    Spot foot_way;
};

struct MapLand::Tile {
    // The first cell of its core.
    std::uint32_t column = 0;
    std::uint32_t row = 0;
    // How many cells it has each way, rims and all.
    std::int32_t across = 0;
    std::vector<Line> lines;

    // The line of the cell that is `east` and `south` of a cell of the core.
    [[nodiscard]] const Line& line(std::uint32_t from_column, std::uint32_t from_row,
                                   std::int32_t east, std::int32_t south) const {
        const auto at_column = static_cast<std::int32_t>(from_column - column) + east + kRim;
        const auto at_row = static_cast<std::int32_t>(from_row - row) + south + kRim;
        return lines[(static_cast<std::size_t>(at_row) * static_cast<std::size_t>(across)) +
                     static_cast<std::size_t>(at_column)];
    }
};

struct MapLand::Kept {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<const Tile>> tiles;
};

namespace {

// The place of a cell of one of the smaller lattices, while the lines of a
// tile are made: where it is in its cell, how the land lies there as far as
// the valleys of the size above, and where its water goes from there.
struct Place {
    Spot at;
    MapLand::Lie lie;
    Spot goes;
    std::uint8_t way = kNowhere;
};

// A lattice, as places are worked out on it: how far apart its places are in
// cells, and in the units they are worked out in, and how many cells one of
// those units is.
struct Lattice {
    std::int64_t apart = 0;
    std::int64_t spacing = 0;
    std::int64_t shrunk = 0;
};

Lattice lattice_of(unsigned bits) {
    const std::int64_t shrunk = two_to(bits > kWorkedBits ? bits - kWorkedBits : 0);
    return {.apart = two_to(bits), .spacing = two_to(bits) / shrunk, .shrunk = shrunk};
}

// Sends the water of a place straight to the nearest bigger valley, if that
// is no more than `within` parts of a cell away. False if it is further.
bool to_valley(Place& from, const Lattice& lattice, std::int64_t within) {
    const Spot stretch = {
        .x = from.lie.foot.x / lattice.shrunk,
        .z = from.lie.foot.z / lattice.shrunk,
    };
    if (from.lie.foot_far > within || (stretch.x == 0 && stretch.z == 0)) {
        return false;
    }
    from.goes = stretch;
    from.way = kToValley;
    return true;
}

// Says where the water of a place goes. If a bigger valley is within half a
// cell, there. Otherwise to whichever of the places round it is most steeply
// downhill, each taken for up to four tenths steeper or less steep than it
// is, by a chance of its own: so that valleys wander and run into each
// other. `round` is the places round it, in the order of Map::kWays, and
// `chances` has eight bits of chance for each.
void choose_way(Place& from, const std::array<const Place*, 8>& round, const Lattice& lattice,
                std::uint64_t chances) {
    if (to_valley(from, lattice, lattice.apart * (kParts / 2))) {
        return;
    }
    std::int64_t steepest = 0;
    for (std::size_t way = 0; way < Map::kWays.size(); ++way) {
        const Map::Way step = Map::kWays.at(way);
        const Place& to = *round.at(way);
        const std::int64_t fall = from.lie.height - to.lie.height;
        if (fall <= 0) {
            continue;
        }
        const Spot stretch = {
            .x = (step.east * lattice.spacing) + to.at.x - from.at.x,
            .z = (step.south * lattice.spacing) + to.at.z - from.at.z,
        };
        const auto chance = static_cast<std::int64_t>((chances >> (8U * way)) & 0xffU);
        const std::int64_t slope =
            ((fall * kAlong) / length_of(stretch)) * (154 + ((chance * 205) / 256));
        if (slope > steepest) {
            steepest = slope;
            from.goes = stretch;
            from.way = static_cast<std::uint8_t>(way);
        }
    }
    // With nowhere lower to go it is in a hollow: its water finds a bigger
    // valley if one is within a cell.
    if (from.way == kNowhere) {
        to_valley(from, lattice, lattice.apart * kParts);
    }
}

// The line from a place to where its water goes. It sets out straight for
// there, and bends as it comes there to run the way the water goes on,
// `onward`: so that a valley has no corners in it, and one that joins
// another comes in alongside it, as streams do.
Line curved(const Place& from, Spot onward, const Lattice& lattice) {
    Line line{
        .x = static_cast<std::int32_t>(from.at.x),
        .z = static_cast<std::int32_t>(from.at.z),
        .stretches = {},
        .heights = {},
        .way = from.way,
    };
    if (from.way == kNowhere) {
        return line;
    }
    const std::int64_t length = length_of(from.goes);
    const std::int64_t onward_length = length_of(onward);
    // How hard it bends: as if it were going on for three quarters of its
    // own length, or of a cell if that is less.
    Spot bend = from.goes;
    if (onward_length > 0) {
        const std::int64_t pull = (std::min(length, lattice.spacing * kParts) * 3) / 4;
        bend = {.x = (onward.x * pull) / onward_length, .z = (onward.z * pull) / onward_length};
    }
    // Where it is a third and two thirds of the way along.
    const std::array<Spot, kStretches + 1> along = {
        Spot{},
        Spot{
            .x = ((11 * from.goes.x) - (2 * bend.x)) / 27,
            .z = ((11 * from.goes.z) - (2 * bend.z)) / 27,
        },
        Spot{
            .x = ((22 * from.goes.x) - (4 * bend.x)) / 27,
            .z = ((22 * from.goes.z) - (4 * bend.z)) / 27,
        },
        from.goes,
    };
    for (std::size_t part = 0; part < kStretches; ++part) {
        const Spot stretch = {
            .x = along.at(part + 1).x - along.at(part).x,
            .z = along.at(part + 1).z - along.at(part).z,
        };
        line.stretches.at(part) = {
            .east = static_cast<std::int32_t>(stretch.x),
            .south = static_cast<std::int32_t>(stretch.z),
            .length = length_of(stretch),
        };
    }
    return line;
}

// The squares of a map, as its valleys are made from them.
struct Squares {
    const Map* map = nullptr;
    // How many cells a square is across, and the same in the units places
    // are worked out in, and how many cells one of those is.
    std::int64_t square = 0;
    std::int64_t spacing = 0;
    std::int64_t shrunk = 0;

    [[nodiscard]] std::int64_t wrapped(std::int64_t at) const {
        const std::int64_t across = map->across;
        return ((at % across) + across) % across;
    }
    [[nodiscard]] std::size_t at(std::int64_t column, std::int64_t row) const {
        return static_cast<std::size_t>((wrapped(row) * map->across) + wrapped(column));
    }
    // Where the water of a square is, from the square's own corner.
    [[nodiscard]] Spot water(std::int64_t column, std::int64_t row) const {
        const MapPlace mapped =
            water_place(map->seed, map->across, static_cast<std::int32_t>(wrapped(column)),
                        static_cast<std::int32_t>(wrapped(row)));
        return {
            .x = (mapped.x + (kWorldCells / 2) - (wrapped(column) * square)) / shrunk,
            .z = (mapped.z + (kWorldCells / 2) - (wrapped(row) * square)) / shrunk,
        };
    }
    // How far along the edge east of a square, or south of it, a valley
    // crosses: from 0.2 to 0.8 of the way.
    [[nodiscard]] std::int64_t crossing(std::int64_t column, std::int64_t row,
                                        std::uint64_t south) const {
        const std::uint64_t mixed =
            chance::scrambled((map->seed + 77 + south) ^
                              chance::scrambled((static_cast<std::uint64_t>(wrapped(row)) << 32U) |
                                                static_cast<std::uint64_t>(wrapped(column))));
        return (spacing / 5) +
               ((((spacing * 3) / 5) * static_cast<std::int64_t>(mixed & 0xffffU)) / 65536);
    }

    // The valley of a square: from its water to the water of the square
    // that goes to, by way of a place on the edge between the two.
    [[nodiscard]] Line line(std::int64_t column, std::int64_t row) const {
        const Spot from = water(column, row);
        const std::int32_t height = map->heights[at(column, row)] * world::kStepsPerMetre;
        Line line{
            .x = static_cast<std::int32_t>(from.x),
            .z = static_cast<std::int32_t>(from.z),
            .stretches = {},
            .heights = {height, height, height, height},
            .way = map->down[at(column, row)],
        };
        if (line.way >= Map::kNoWay) {
            return line;
        }
        const Map::Way way = Map::kWays.at(line.way);
        const Spot beyond = water(column + way.east, row + way.south);
        const Spot to = {
            .x = (way.east * spacing) + beyond.x,
            .z = (way.south * spacing) + beyond.z,
        };
        // Where it leaves the square: the corner, if it goes corner to
        // corner, and otherwise somewhere along the edge.
        Spot edge = {.x = way.east > 0 ? spacing : 0, .z = way.south > 0 ? spacing : 0};
        if (way.south == 0) {
            edge.z = crossing(way.east > 0 ? column : column - 1, row, 0);
        } else if (way.east == 0) {
            edge.x = crossing(column, way.south > 0 ? row : row - 1, 1);
        }
        const std::array<Spot, 2> pieces = {
            Spot{.x = edge.x - from.x, .z = edge.z - from.z},
            Spot{.x = to.x - edge.x, .z = to.z - edge.z},
        };
        for (std::size_t part = 0; part < 2; ++part) {
            line.stretches.at(part) = {
                .east = static_cast<std::int32_t>(pieces.at(part).x),
                .south = static_cast<std::int32_t>(pieces.at(part).z),
                .length = length_of(pieces.at(part)),
            };
        }
        // It falls evenly all the way.
        const std::int64_t first = line.stretches[0].length;
        const std::int64_t whole = std::max<std::int64_t>(first + line.stretches[1].length, 1);
        const std::int64_t end =
            std::int64_t{map->heights[at(column + way.east, row + way.south)]} *
            world::kStepsPerMetre;
        line.heights[1] = static_cast<std::int32_t>(height + (((end - height) * first) / whole));
        line.heights[2] = static_cast<std::int32_t>(end);
        line.heights[3] = line.heights[2];
        return line;
    }
};

} // namespace

bool makes_land(const Map& map) {
    if (map.across < 2 || map.across > 32768 ||
        !std::has_single_bit(static_cast<std::uint32_t>(map.across))) {
        return false;
    }
    const std::size_t squares =
        static_cast<std::size_t>(map.across) * static_cast<std::size_t>(map.across);
    return map.heights.size() == squares && map.down.size() == squares &&
           map.relief.size() == squares && map.shaped.size() == squares &&
           map.raised.size() == squares && map.cover.size() == squares &&
           map.sediment.size() == squares && map.rain.size() == squares && map.bed_scale > 0 &&
           std::ranges::all_of(map.down, [](std::uint8_t way) { return way <= Map::kNoWay; });
}

MapLand::MapLand(Map map) : map_(std::move(map)), kept_(std::make_unique<Kept>()) {
    if (!makes_land(map_)) {
        throw std::invalid_argument("the map does not have what land is made from");
    }
    bits_ = kWorldBits -
            static_cast<unsigned>(std::countr_zero(static_cast<std::uint32_t>(map_.across)));
    fine_ = bits_ > kFinestBits
                ? std::min(static_cast<std::int32_t>((bits_ - kFinestBits) / 2), kMostSmaller)
                : 0;
    for (std::int32_t size = 0; size <= fine_; ++size) {
        spacings_ += kSteep.at(static_cast<std::size_t>(size)) * apart(size);
    }
    id_ = lands_made.fetch_add(1) + 1;
    const std::int16_t first = map_.heights.front();
    if (first > 0 &&
        std::ranges::all_of(map_.heights, [first](std::int16_t h) { return h == first; }) &&
        std::ranges::all_of(map_.relief, [](std::uint8_t r) { return r == 0; }) &&
        std::ranges::all_of(map_.cover, [](std::uint8_t c) { return c == 0; })) {
        level_ = std::int32_t{first} * world::kStepsPerMetre;
    }
}

MapLand::~MapLand() = default;

std::int32_t MapLand::apart(std::int32_t size) const {
    return static_cast<std::int32_t>(two_to(bits_ - (2U * static_cast<unsigned>(size))));
}

MapPlace MapLand::valley_bend(std::int32_t column, std::int32_t row) const {
    const auto mask = static_cast<std::uint32_t>(map_.across - 1);
    const std::uint32_t at_column = static_cast<std::uint32_t>(column) & mask;
    const std::uint32_t at_row = static_cast<std::uint32_t>(row) & mask;
    const Line& line = tile(0, at_column, at_row).line(at_column, at_row, 0, 0);
    const std::int64_t square = two_to(bits_);
    const std::int64_t shrunk = two_to(bits_ > kWorkedBits ? bits_ - kWorkedBits : 0);
    return {
        .x = static_cast<std::int32_t>((at_column * square) +
                                       ((line.x + line.stretches[0].east) * shrunk) -
                                       (kWorldCells / 2)),
        .z = static_cast<std::int32_t>(
            (at_row * square) + ((line.z + line.stretches[0].south) * shrunk) - (kWorldCells / 2)),
    };
}

std::int32_t MapLand::height(std::int32_t x, std::int32_t z, std::int32_t block) const {
    return ground(x, z, block).top;
}

MapLand::Ground MapLand::ground(std::int32_t x, std::int32_t z, std::int32_t block) const {
    if (level_) {
        Ground found;
        found.top = *level_;
        found.smooth = *level_;
        found.broad = *level_;
        return found;
    }
    const auto mask = static_cast<std::uint32_t>(kWorldCells - 1);
    const auto half = static_cast<std::uint32_t>(kWorldCells / 2);
    const std::uint32_t east = (static_cast<std::uint32_t>(x) + half) & mask;
    const std::uint32_t south = (static_cast<std::uint32_t>(z) + half) & mask;
    std::int32_t sizes = 0;
    while (sizes < fine_ && apart(sizes + 1) >= 4 * std::int64_t{block}) {
        sizes += 1;
    }
    // How high the ground is with the valleys of the sizes from `from` down
    // left out. Valleys too small to tell are left at the height the ground
    // between them has on the whole, which is a quarter of the way to the
    // next of them, or as far as the nearest valley that can be told if
    // that is nearer.
    const auto without = [&](const Lie& so_far, std::int32_t from) {
        std::int64_t height = so_far.height;
        for (std::int32_t size = from; size <= fine_; ++size) {
            const std::int64_t middling = std::min(so_far.near, apart(size) * (kParts / 4));
            height += (so_far.ridges * kSteep.at(static_cast<std::size_t>(size)) *
                       rounded(middling, apart(size), so_far.sharp)) /
                      (spacings_ * (kParts / 2));
        }
        return height;
    };
    // The beds go by the ground with valleys of so many sizes in it, and
    // none smaller: see add_beds. That is the same ground whatever size the
    // blocks are, so the walls of the beds run along the same lines in
    // blocks of every size, and only how finely the lines are followed
    // changes. How high the ground is goes by the valleys that blocks of
    // this size can tell, which may be more of them or fewer.
    const bool beds = block <= kGreatBedsShow;
    const std::int32_t broad_sizes = beds ? std::min(fine_, kBedSizes) : sizes;
    // The valleys a size at a time, biggest first, taking note of how near
    // the line of each is.
    Lie at = valley_floor(east, south);
    std::int64_t alcove = alcove_by(0, at.foot_far);
    const auto add_sizes = [&](std::int32_t from, std::int32_t to) {
        for (std::int32_t size = from; size <= to; ++size) {
            add_size(at, east, south, size);
            alcove = std::max(alcove, alcove_by(size, at.foot_far));
        }
    };
    add_sizes(1, std::min(sizes, broad_sizes));
    Ground found;
    std::int64_t sharp = at.sharp;
    if (sizes <= broad_sizes) {
        found.smooth = static_cast<std::int32_t>(without(at, sizes + 1));
        add_sizes(sizes + 1, broad_sizes);
        found.broad = static_cast<std::int32_t>(without(at, broad_sizes + 1));
    } else {
        found.broad = static_cast<std::int32_t>(without(at, broad_sizes + 1));
        add_sizes(broad_sizes + 1, sizes);
        found.smooth = static_cast<std::int32_t>(without(at, sizes + 1));
        sharp = at.sharp;
    }
    found.alcove = static_cast<std::int32_t>(alcove);
    found.top = found.smooth;
    if (beds) {
        add_beds(found, east, south, sharp, block);
    }
    return found;
}

// Puts the beds of the rock into the ground at a place: see land/beds.h.
//
// Whether a bed still stands at a place goes by the ground without its
// smallest valleys, and the smallest valleys are then cut into whatever
// stands. Going by the ground with every valley in it leaves a needle of
// rock as tall as the bed is thick wherever a bump a metre across pokes up
// through the height at which the bed gives out.
void MapLand::add_beds(Ground& found, std::uint32_t east, std::uint32_t south, std::int64_t sharp,
                       std::int32_t block) const {
    // How much the beds show. All of them in bare rock: where little rain
    // falls, where ice scraped the ground, where the ridges are high. Less
    // under soil. Not at all under what water laid down, nor by the sea,
    // where the ground comes down to the shore as it would anyway.
    const Blend blend = blend_at(map_, bits_, east, south);
    const std::int64_t rain =
        blend.between([&](std::size_t at) { return std::int64_t{map_.rain[at]} * kOne; });
    const std::int64_t laid =
        blend.between([&](std::size_t at) { return std::int64_t{map_.sediment[at]} * kOne; });
    const std::int64_t bare =
        std::max(sharp, kOne - eased(kBareRain * kOne, kSoilRain * kOne, rain));
    std::int64_t shows = kUnderSoil + (((kOne - kUnderSoil) * bare) / kOne);
    shows = (shows * (kOne - eased(kThinLaid * kOne, kDeepLaid * kOne, laid))) / kOne;
    shows = (shows * eased(0, kDryAt, found.smooth)) / kOne;
    // How high the smooth ground is above the top of the old rock, which is
    // less than nothing wherever any has been worn away; and whether that is
    // among the beds, which go only so far down.
    const std::int64_t above_top = found.broad - raised_at(map_, bits_, east, south);
    const std::int64_t beds_end =
        -blend.between([&](std::size_t at) { return std::int64_t{map_.cover[at]} * kOne; }) * 50 *
        world::kStepsPerMetre / kOne;
    shows = (shows * eased(beds_end - kBedsFade, beds_end, above_top)) / kOne;
    shows = (shows * (kOne - eased(0, kBedsFade, above_top))) / kOne;
    // In the beds' own measure.
    const std::int64_t scale = map_.bed_scale;
    const Bedding beds = bedding(block);
    found.beds = true;
    found.bed_smooth = (above_top * kOne) / scale;
    found.shows = static_cast<std::int32_t>(std::max<std::int64_t>(shows, 0));
    found.terrace = terrace_at(beds, found.bed_smooth);
    // The great beds first, and the small beds in what they leave.
    const Stepped first = stepped(kGreatBeds, map_.seed, found.bed_smooth, beds.hollows);
    const Stepped second = beds.small ? stepped(kSmallBeds, map_.seed, first.height, beds.hollows)
                                      : Stepped{.height = first.height};
    // The ground the great beds leave never rises twice as fast as the
    // smooth ground, so the smooth ground has come at least half as far from
    // the edge of a small bed as that ground has from the bottom of the
    // small beds' period.
    found.over_edge =
        beds.small ? std::min(first.above_bottom, second.above_bottom / 2) : first.above_bottom;
    if (shows <= 0) {
        return;
    }
    found.top = bedded_top(found, second.height);
}

Bedding MapLand::bedding(std::int32_t block) const {
    const std::int64_t scale = map_.bed_scale;
    return {
        .seed = map_.seed,
        .hollows =
            {
                .least = (kLowHollow * kOne) / scale,
                .most = (kHighHollow * kOne) / scale,
            },
        .small = block <= kSmallBedsShow,
    };
}

std::int32_t MapLand::bedded_top(const Ground& at, std::int64_t bed_height) const {
    if (!at.beds) {
        return at.top;
    }
    const std::int64_t above = floor_div((bed_height - at.bed_smooth) * map_.bed_scale, kOne);
    return at.smooth + static_cast<std::int32_t>((above * at.shows) / kOne);
}

std::int32_t MapLand::hollow_height(const BedEdge& edge) const {
    return static_cast<std::int32_t>(floor_div((edge.roof - edge.foot) * map_.bed_scale, kOne));
}

// The ground at one size of valley is made from the ground at the size
// above, so what follows calls itself: one size up each time, ending at the
// map's own valleys.
// NOLINTBEGIN(misc-no-recursion)
MapLand::Lie MapLand::lie(std::uint32_t east, std::uint32_t south, std::int32_t sizes) const {
    Lie at = valley_floor(east, south);
    for (std::int32_t size = 1; size <= sizes; ++size) {
        add_size(at, east, south, size);
    }
    return at;
}

// The floor between the valleys of the map, and the rise from them.
MapLand::Lie MapLand::valley_floor(std::uint32_t east, std::uint32_t south) const {
    const std::int64_t square = two_to(bits_);
    const unsigned shift = bits_ > kWorkedBits ? bits_ - kWorkedBits : 0;
    const std::int64_t shrunk = two_to(shift);
    const std::int64_t spacing = square / shrunk;
    const std::int64_t widened = two_to(kWorkedBits - (bits_ - shift));
    const std::uint32_t column = east >> bits_;
    const std::uint32_t row = south >> bits_;
    const Spot here = {
        .x = (east & static_cast<std::uint32_t>(square - 1)) / shrunk,
        .z = (south & static_cast<std::uint32_t>(square - 1)) / shrunk,
    };
    const Tile& lines = tile(0, column, row);

    const std::int64_t reference = lines.line(column, row, 0, 0).heights[0];
    std::int64_t weights = 0;
    std::int64_t weighed = 0;
    std::int64_t nearest = kNoLine;
    Spot foot;
    Spot foot_way;
    // Counts a stretch of line, or a place on its own, towards the floor.
    const auto count = [&](Spot start, std::int64_t start_height, Spot stretch, std::int64_t length,
                           std::int64_t end_height) {
        const Reach found = reach(here, start, stretch, length);
        if (found.far < nearest) {
            nearest = found.far;
            foot = {
                .x = start.x + ((stretch.x * found.along) / kAlong) - here.x,
                .z = start.z + ((stretch.z * found.along) / kAlong) - here.z,
            };
            foot_way = stretch;
        }
        const std::int64_t far = std::max(found.far * widened, kNearest);
        if (far >= kOutOfReach) {
            return;
        }
        // More the nearer, and less and less to nothing at the edge of reach,
        // so that a line coming into reach makes no crease.
        const std::int64_t inside = ((kOutOfReach - far) * kOne) / kOutOfReach;
        const std::int64_t weight = ((kWeight / far) * ((inside * inside) / kOne)) / kOne;
        const std::int64_t height =
            start_height + (((end_height - start_height) * found.along) / kAlong);
        weights += weight;
        weighed += weight * (height - reference);
    };
    for (const Beside& beside : kBeside) {
        const Line& line = lines.line(column, row, beside.east, beside.south);
        const bool inner = std::abs(beside.east) <= 1 && std::abs(beside.south) <= 1;
        Spot start = {
            .x = (beside.east * spacing) + line.x,
            .z = (beside.south * spacing) + line.z,
        };
        if (line.way >= Map::kNoWay) {
            // The sea has no valleys, but the place of a square of it is as
            // low as a valley is: the ground rises from the sea as it does
            // from a river, and not towards it.
            if (inner) {
                count(start, line.heights[0], {}, 0, line.heights[0]);
            }
            continue;
        }
        // Of the lines that start further off, only those that come this
        // way.
        const Map::Way way = Map::kWays.at(line.way);
        if (!inner &&
            (std::abs(beside.east + way.east) > 1 || std::abs(beside.south + way.south) > 1)) {
            continue;
        }
        for (std::size_t part = 0; part < 2; ++part) {
            const Line::Stretch& piece = line.stretches.at(part);
            const Spot stretch = {.x = piece.east, .z = piece.south};
            count(start, line.heights.at(part), stretch, piece.length, line.heights.at(part + 1));
            start = {.x = start.x + stretch.x, .z = start.z + stretch.z};
        }
    }

    // What the map says of the squares about: how high their ridges stand,
    // and how much of the ground is as ice left it and how much was laid
    // down.
    const Blend blend = blend_at(map_, bits_, east, south);
    const std::int64_t ridges = blend.between([&](std::size_t at) {
        return std::int64_t{map_.relief[at]} * 10 * world::kStepsPerMetre * kOne;
    });
    const auto share = [&](Map::Shaped shaped) {
        return blend.between(
            [&](std::size_t at) { return map_.shaped[at] == shaped ? kOne : std::int64_t{0}; });
    };
    const std::int64_t iced = share(Map::Shaped::Ice);
    const std::int64_t laid = share(Map::Shaped::Laid);

    // The floor itself, and how far it is above the sea. Ridges stand on
    // ground that is well above the sea, and die away as the floor comes down
    // to it: so that the shore is where the floor meets the sea, and the
    // land rises from the shore as it does from a river.
    const std::int64_t floor = reference + (weights > 0 ? floor_div(weighed, weights) : 0);
    const std::int64_t dry = eased(0, kDryAt, floor);
    Lie at;
    at.ridges = ((ridges / kOne) * dry) / kOne;
    at.near = std::min(nearest == kNoLine ? kNoLine : nearest * shrunk, square * kParts);
    if (nearest != kNoLine) {
        at.foot = {.x = foot.x * shrunk, .z = foot.z * shrunk};
        at.foot_far = nearest * shrunk;
        at.foot_way = foot_way;
    }
    // Ground that ice cut is sharp, and so is ground that water cut where the
    // ridges are high: bare rock, that holds a crest.
    const std::int64_t rocky = std::clamp(
        ((at.ridges - kRoundBelow) * kOne) / (kSharpAbove - kRoundBelow), std::int64_t{0}, kOne);
    at.sharp = std::max(iced, rocky);
    // How far out the place is, against half way to the next valley, and how
    // far up that puts it: for each of the shapes ground has, as far as the
    // ground about is of that shape.
    const std::int64_t half_way = square * (kParts / 2);
    const std::int64_t out = (at.near * kOne) / half_way;
    const std::int64_t cut = (rounded(at.near, square, rocky) * kOne) / half_way;
    const std::int64_t up =
        (((kOne - iced - laid) * cut) + (iced * iced_rise(out)) + (laid * laid_rise(out))) / kOne;
    // The valleys of the map have their share of the ridges' height, with
    // those of every smaller size: as much as they are further apart and
    // steeper.
    const std::int64_t share_of_ridges = (at.ridges * kSteep[0] * square) / spacings_;
    at.height = floor + ((share_of_ridges * up) / kOne);
    return at;
}

// Adds the valleys of one of the smaller sizes to how the land lies.
void MapLand::add_size(Lie& at, std::uint32_t east, std::uint32_t south, std::int32_t size) const {
    const unsigned bits = bits_ - (2U * static_cast<unsigned>(size));
    const std::int64_t apart = two_to(bits);
    const unsigned shift = bits > kWorkedBits ? bits - kWorkedBits : 0;
    const std::int64_t shrunk = two_to(shift);
    const std::int64_t spacing = apart / shrunk;
    const std::uint32_t column = east >> bits;
    const std::uint32_t row = south >> bits;
    const Tile& lines = tile(size, column, row);
    const Spot here = {
        .x = (east & static_cast<std::uint32_t>(apart - 1)) / shrunk,
        .z = (south & static_cast<std::uint32_t>(apart - 1)) / shrunk,
    };
    // No line counts from further off than this: every line that is left
    // out of the looking is further off. Such a line starts three cells off
    // or more, and what it runs to is 1.1 cells off or more, since the place
    // of a cell is never less than a tenth of the way across it and a line
    // straight to a bigger valley is never longer than a cell; and it bends
    // no more than a quarter of a cell nearer than that.
    const std::int64_t furthest = (apart * kParts * 85) / 100;
    std::int64_t nearest = std::min(at.foot_far, furthest) / shrunk;
    bool nearer = false;
    Spot foot;
    Spot foot_way;
    for (const Beside& beside : kBeside) {
        const Line& line = lines.line(column, row, beside.east, beside.south);
        if (line.way == kNowhere) {
            continue;
        }
        const Spot first = {
            .x = (beside.east * spacing) + line.x,
            .z = (beside.south * spacing) + line.z,
        };
        // If no part of the square it lies in is nearer than the nearest
        // found so far, nor is any of it.
        Spot low = first;
        Spot high = first;
        Spot end = first;
        for (const Line::Stretch& stretch : line.stretches) {
            end = {.x = end.x + stretch.east, .z = end.z + stretch.south};
            low = {.x = std::min(low.x, end.x), .z = std::min(low.z, end.z)};
            high = {.x = std::max(high.x, end.x), .z = std::max(high.z, end.z)};
        }
        const std::int64_t clear = std::max(
            {low.x - here.x, here.x - high.x, low.z - here.z, here.z - high.z, std::int64_t{0}});
        if (clear * kParts >= nearest) {
            continue;
        }
        Spot start = first;
        for (const Line::Stretch& part : line.stretches) {
            const Spot stretch = {.x = part.east, .z = part.south};
            const Reach found = reach(here, start, stretch, part.length);
            if (found.far < nearest) {
                nearest = found.far;
                nearer = true;
                foot = {
                    .x = start.x + ((stretch.x * found.along) / kAlong) - here.x,
                    .z = start.z + ((stretch.z * found.along) / kAlong) - here.z,
                };
                foot_way = stretch;
            }
            start = {.x = start.x + stretch.x, .z = start.z + stretch.z};
        }
    }
    if (nearer) {
        at.foot = {.x = foot.x * shrunk, .z = foot.z * shrunk};
        at.foot_far = nearest * shrunk;
        at.foot_way = foot_way;
    }
    at.near = std::min({at.near, at.foot_far, furthest});
    at.height += (at.ridges * kSteep.at(static_cast<std::size_t>(size)) *
                  rounded(at.near, apart, at.sharp)) /
                 (spacings_ * (kParts / 2));
}

const MapLand::Tile& MapLand::tile(std::int32_t size, std::uint32_t column,
                                   std::uint32_t row) const {
    const unsigned bits = bits_ - (2U * static_cast<unsigned>(size));
    const std::uint32_t cells = std::uint32_t{1} << (kWorldBits - bits);
    const std::uint32_t core = std::min(static_cast<std::uint32_t>(kCore), cells);
    const std::uint32_t first_column = column & ~(core - 1U);
    const std::uint32_t first_row = row & ~(core - 1U);
    const std::uint64_t key = (static_cast<std::uint64_t>(size) << 56U) |
                              (std::uint64_t{first_row} << 28U) | first_column;
    // Each thread remembers the tile it last used of each size, so that the
    // heights of a stretch of ground are made without waiting on any other.
    struct Recent {
        std::uint64_t land = 0;
        std::uint64_t key = 0;
        std::shared_ptr<const Tile> tile;
    };
    thread_local std::array<Recent, kMostSmaller + 1> recent;
    Recent& last = recent.at(static_cast<std::size_t>(size));
    if (last.land == id_ && last.key == key) {
        return *last.tile;
    }
    std::shared_ptr<const Tile> found;
    {
        const std::scoped_lock lock(kept_->mutex);
        const auto kept = kept_->tiles.find(key);
        if (kept != kept_->tiles.end()) {
            found = kept->second;
        }
    }
    if (!found) {
        // Made without holding anything, since making it asks for tiles of
        // the sizes above. Two threads may make the same tile: they make
        // the same thing, and one of the two is kept.
        std::shared_ptr<const Tile> made = make_tile(size, first_column, first_row);
        const std::scoped_lock lock(kept_->mutex);
        if (kept_->tiles.size() >= kMostKept) {
            kept_->tiles.clear();
        }
        found = kept_->tiles.emplace(key, std::move(made)).first->second;
    }
    last = {.land = id_, .key = key, .tile = std::move(found)};
    return *last.tile;
}

// The valleys of the map itself, for the squares of a tile.
//
// A valley runs from the water of its square to the water of the square that
// water goes to, by way of a place on the edge between the two squares: 0.2
// to 0.8 of the way along the edge, or the corner if the squares meet at
// one. So a valley bends as it goes from square to square, and does not run
// straight for as far as the map's water happens to keep to one way. And no
// two valleys can cross: all that there is of any valley inside a square
// runs between that square's water and its edge, and no two valleys leave by
// the same place on the edge, as long as no two of the map's cross corner to
// corner, which a sound map has none that do.
std::shared_ptr<const MapLand::Tile> MapLand::make_map_tile(std::uint32_t column,
                                                            std::uint32_t row) const {
    const Lattice lattice = lattice_of(bits_);
    const Squares squares = {
        .map = &map_,
        .square = lattice.apart,
        .spacing = lattice.spacing,
        .shrunk = lattice.shrunk,
    };
    const std::int32_t core = std::min(kCore, map_.across);
    Tile tile{.column = column, .row = row, .across = core + (2 * kRim), .lines = {}};
    tile.lines.reserve(static_cast<std::size_t>(tile.across) *
                       static_cast<std::size_t>(tile.across));
    for (std::int32_t k = -kRim; k < core + kRim; ++k) {
        for (std::int32_t i = -kRim; i < core + kRim; ++i) {
            tile.lines.push_back(squares.line(std::int64_t{column} + i, std::int64_t{row} + k));
        }
    }
    return std::make_shared<const Tile>(std::move(tile));
}

std::shared_ptr<const MapLand::Tile> MapLand::make_tile(std::int32_t size, std::uint32_t column,
                                                        std::uint32_t row) const {
    if (size == 0) {
        return make_map_tile(column, row);
    }
    const unsigned bits = bits_ - (2U * static_cast<unsigned>(size));
    const Lattice lattice = lattice_of(bits);
    const auto cells = static_cast<std::int32_t>(two_to(kWorldBits - bits));
    const std::int32_t core = std::min(kCore, cells);
    // Each size has places of its own.
    const std::uint64_t seed = chance::scrambled(map_.seed + static_cast<std::uint64_t>(size));

    // The place of every cell the tile has a line for, and of two more rings
    // of cells round those.
    const std::int32_t wide = core + (2 * (kRim + 2));
    std::vector<Place> places(static_cast<std::size_t>(wide) * static_cast<std::size_t>(wide));
    const auto place = [&](std::int32_t i, std::int32_t k) -> Place& {
        return places[(static_cast<std::size_t>(k) * static_cast<std::size_t>(wide)) +
                      static_cast<std::size_t>(i)];
    };
    const auto first_column = static_cast<std::int32_t>(column) - kRim - 2;
    const auto first_row = static_cast<std::int32_t>(row) - kRim - 2;
    for (std::int32_t k = 0; k < wide; ++k) {
        for (std::int32_t i = 0; i < wide; ++i) {
            const MapPlace mapped = smaller_place(seed, cells, first_column + i, first_row + k);
            const auto east = static_cast<std::uint32_t>(mapped.x);
            const auto south = static_cast<std::uint32_t>(mapped.z);
            place(i, k).at = {
                .x = (east & static_cast<std::uint32_t>(lattice.apart - 1)) / lattice.shrunk,
                .z = (south & static_cast<std::uint32_t>(lattice.apart - 1)) / lattice.shrunk,
            };
            place(i, k).lie = lie(east, south, size - 1);
        }
    }

    // Where the water of each place goes.
    const auto wrapped = [cells](std::int32_t cell) {
        return static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell) &
                                          static_cast<std::uint32_t>(cells - 1));
    };
    for (std::int32_t k = 1; k + 1 < wide; ++k) {
        for (std::int32_t i = 1; i + 1 < wide; ++i) {
            std::array<const Place*, 8> round{};
            for (std::size_t way = 0; way < Map::kWays.size(); ++way) {
                round.at(way) = &place(i + Map::kWays.at(way).east, k + Map::kWays.at(way).south);
            }
            choose_way(place(i, k), round, lattice,
                       chance::scrambled(seed ^ chance::scrambled((wrapped(first_row + k) << 32U) |
                                                                  wrapped(first_column + i))));
        }
    }

    Tile tile{.column = column, .row = row, .across = core + (2 * kRim), .lines = {}};
    tile.lines.reserve(static_cast<std::size_t>(tile.across) *
                       static_cast<std::size_t>(tile.across));
    for (std::int32_t k = 2; k + 2 < wide; ++k) {
        for (std::int32_t i = 2; i + 2 < wide; ++i) {
            const Place& from = place(i, k);
            // Which way the water goes on from where this place's water
            // goes: along the bigger valley, or the way of the place it runs
            // to.
            Spot onward = from.lie.foot_way;
            if (from.way < Map::kWays.size()) {
                const Map::Way step = Map::kWays.at(from.way);
                onward = place(i + step.east, k + step.south).goes;
            }
            tile.lines.push_back(curved(from, onward, lattice));
        }
    }
    return std::make_shared<const Tile>(std::move(tile));
}
// NOLINTEND(misc-no-recursion)

} // namespace land
