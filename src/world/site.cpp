#include "world/site.h"

#include "world/land.h"
#include "world/land_cut.h"
#include "world/map.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace world {

namespace {

// Everything here is in cells, or in steps for heights of the ground.

// A site is put on the corners of blocks of this many cells, so that the
// hole over its cutting is whole blocks of every size up to 4 m.
constexpr std::int32_t kAlign = kCuttingStep;
// The cutting is this wide, its walls this thick, and they stand this far
// over the highest ground beside them.
constexpr std::int32_t kCuttingReach = 4;
constexpr std::int32_t kCuttingWall = 4;
constexpr std::int32_t kKerb = 2;
// There is this much ground over the envelope at the least: 3 m.
constexpr std::int32_t kCover = 6;
// The way in is this far under the top of the envelope: three floors.
constexpr std::int32_t kMouthUnderTop = 24;
// The cutting is no longer than this: 80 m.
constexpr std::int32_t kLongest = 160;
// The ground where the cutting goes may rise and fall by this much at the
// most, in steps: 8 m. Across its west end, where it is come into, by 1 m.
constexpr std::int32_t kUneven = 2048;
constexpr std::int32_t kLevelEnough = 256;
// The rings that are looked on, by how far out they are, and how many
// places are looked at on each: 200 m to 380 m.
constexpr std::array kRings = {400, 520, 640, 760};
constexpr std::int32_t kAround = 16;
// How many of the places that look best are looked at closely.
constexpr std::size_t kClosely = 8;
// The tower: a base 10 m square, a shaft 6 m square, a cap 8 m square; 4 m
// of base over the ground, 36 m of shaft, a 2 m cap. Its middle is this far
// north of the middle of the cutting.
constexpr std::int32_t kBase = 20;
constexpr std::int32_t kShaft = 12;
constexpr std::int32_t kCap = 16;
constexpr std::int32_t kBaseHigh = 8;
constexpr std::int32_t kShaftHigh = 72;
constexpr std::int32_t kCapHigh = 4;
constexpr std::int32_t kTowerAside = kCuttingReach + kCuttingWall + 8 + (kBase / 2);
// The block of stone that the way out leads to: its middle is this far into
// the cutting from its west end, and this far south of its middle.
constexpr std::int32_t kPlinthIn = 8;
constexpr std::int32_t kPlinthAside = kCuttingReach + kCuttingWall + 8;
// Where a test begins: this far west of the cutting.
constexpr std::int32_t kApproach = 6;
// How high an eye is over the ground, in metres.
constexpr float kEye = 1.6F;

constexpr std::int32_t round_up(std::int32_t value, std::int32_t to) {
    return floor_divide(value + to - 1, to) * to;
}

// How high the ground is at a cell's corner, in steps.
std::int32_t ground_at(const Land& land, std::int32_t x, std::int32_t z) {
    return land_top(land, position_of({x, 0, z}));
}

// The lowest and highest the ground is over a rectangle of cells, looked at
// every `every` cells and at the far edges.
struct Span {
    std::int32_t low = std::numeric_limits<std::int32_t>::max();
    std::int32_t high = std::numeric_limits<std::int32_t>::min();

    void take(std::int32_t height) {
        low = std::min(low, height);
        high = std::max(high, height);
    }
};

Span ground_over(const Land& land, Cell low, Cell high, std::int32_t every) {
    Span span;
    for (std::int32_t x = low.x; x <= high.x;
         x = x == high.x ? x + 1 : std::min(x + every, high.x)) {
        for (std::int32_t z = low.z; z <= high.z;
             z = z == high.z ? z + 1 : std::min(z + every, high.z)) {
            span.take(ground_at(land, x, z));
        }
    }
    return span;
}

// The same, as what is stood on of the ground: the corners of its very
// triangles, hollows under the edges of beds and all, over whole blocks.
Span faces_over(const Land& land, Cell low, Cell high) {
    const std::int32_t x = floor_divide(low.x, land.block) * land.block;
    const std::int32_t z = floor_divide(low.z, land.block) * land.block;
    const LandFaces faces =
        land_faces(land, x, z, round_up(high.x - x, land.block), round_up(high.z - z, land.block));
    Span span;
    const auto steps = static_cast<float>(kStepsPerMetre);
    for (const std::array<Vec3, 3>& triangle : faces.triangles) {
        for (const Vec3 corner : triangle) {
            const float height =
                (corner.y * steps) + static_cast<float>(faces.from.y * kStepsPerCell);
            span.take(static_cast<std::int32_t>(std::floor(height)));
            span.take(static_cast<std::int32_t>(std::ceil(height)));
        }
    }
    return span;
}

// Whether any wall of the beds, or hollow, crosses the ground of a
// rectangle of whole blocks.
bool walled(const Land& land, Cell low, Cell high) {
    const std::int32_t x = floor_divide(low.x, land.block) * land.block;
    const std::int32_t z = floor_divide(low.z, land.block) * land.block;
    const std::int32_t wide = round_up(high.x - x, land.block) / land.block;
    const std::int32_t deep = round_up(high.z - z, land.block) / land.block;
    const LandSquares squares(*land.map, x, z, wide, deep, land.block);
    for (std::int32_t i = 0; i < wide; ++i) {
        for (std::int32_t j = 0; j < deep; ++j) {
            if (may_be_cut(squares.square(i, j, true), true)) {
                return true;
            }
        }
    }
    return false;
}

// The steps of the ground as whole cells: the cell the ground is in, or the
// one over it.
constexpr std::int32_t cell_under(std::int32_t steps) {
    return floor_divide(steps, kStepsPerCell);
}

constexpr std::int32_t cell_over(std::int32_t steps) {
    return floor_divide(steps + kStepsPerCell - 1, kStepsPerCell);
}

// A place that might do, with the middle of the way in at `mouth`, on the
// envelope's west face: how deep the envelope has to go for the ground
// over it, how long the cutting is for that, and how much the ground under
// the cutting rises and falls.
struct Try {
    Cell mouth;
    Box envelope;
    std::int32_t length = 0;
    std::int32_t top = 0;
    std::int32_t uneven = 0;
    // What it is weighed by: lower is better.
    std::int64_t cost = 0;
};

// How long a cutting has to be, and how high the top of its ramp, to come
// down from the ground at its west end to the way in at `mouth`: a whole
// number of `kAlign`, and no less than twice the fall. The ground at the
// west end depends on where that is, so this goes on until it stays the
// same. Nothing if it would be too long, or the ground across its west end
// is not level enough to come into it by.
struct Length {
    std::int32_t length = 0;
    std::int32_t top = 0;
};

template <typename Ground>
std::optional<Length> cutting_for(Cell mouth, const Ground& across_west_end) {
    std::int32_t length = 2 * kMouthUnderTop;
    for (int round = 0; round < 8; ++round) {
        const Span edge = across_west_end(mouth.x - length);
        const std::int32_t top = cell_over(edge.high);
        const std::int32_t wanted = round_up(2 * (top - mouth.y), kAlign);
        if (wanted > kLongest || top <= mouth.y || edge.high - edge.low > kLevelEnough) {
            return std::nullopt;
        }
        if (wanted <= length) {
            return Length{.length = length, .top = top};
        }
        length = wanted;
    }
    return std::nullopt;
}

// A first look at a place, from the ground at a few points.
std::optional<Try> first_look(const Land& land, Cell near, Cell at) {
    const Box usual = made_envelope({});
    const Cell mouth_in = cell_of(made_mouth(usual));
    // The envelope's north-west corner, on the corners of blocks.
    const Cell corner = {floor_divide(at.x, kAlign) * kAlign, 0,
                         (floor_divide(at.z, kAlign) * kAlign) - mouth_in.z + kCuttingReach};
    const Span over = ground_over(land, corner, corner + Cell(usual.size.x, 0, usual.size.z), 32);
    Try made;
    made.envelope = {
        .low = {corner.x, cell_under(over.low) - kCover - usual.size.y, corner.z},
        .size = usual.size,
    };
    made.mouth = made.envelope.low + mouth_in;
    const auto cutting = cutting_for(made.mouth, [&](std::int32_t west) {
        return ground_over(land, {west, 0, made.mouth.z - kCuttingReach},
                           {west, 0, made.mouth.z + kCuttingReach}, 4);
    });
    if (!cutting) {
        return std::nullopt;
    }
    made.length = cutting->length;
    made.top = cutting->top;
    const Span under = ground_over(
        land, {made.mouth.x - made.length, 0, made.mouth.z - kCuttingReach - kCuttingWall},
        {made.mouth.x, 0, made.mouth.z + kCuttingReach + kCuttingWall}, 8);
    made.uneven = under.high - under.low;
    if (made.uneven > kUneven) {
        return std::nullopt;
    }
    // Shorter cuttings are better, and level ground; and a cutting that
    // opens towards where it is looked for from, so that whoever comes
    // from there walks into it.
    const std::int64_t towards = std::int64_t{made.mouth.x} - near.x;
    made.cost = (std::int64_t{made.length} * 8) + (made.uneven / 16) + (towards < 0 ? 64 : 0);
    return made;
}

// The tower beside a cutting, standing on the ground there.
std::vector<Box> tower_for(const Land& land, Cell mouth, std::int32_t length) {
    const Cell middle = {mouth.x - (length / 2), 0, mouth.z - kTowerAside};
    const Span ground = ground_over(land, middle - Cell(kBase / 2, 0, kBase / 2),
                                    middle + Cell(kBase / 2, 0, kBase / 2), 4);
    const std::int32_t foot = cell_under(ground.low) - 4;
    const std::int32_t base = cell_over(ground.high) + kBaseHigh;
    const auto square = [&middle](std::int32_t across, std::int32_t from, std::int32_t to) {
        return Box{
            .low = {middle.x - (across / 2), from, middle.z - (across / 2)},
            .size = {across, to - from, across},
        };
    };
    return {
        square(kBase, foot, base),
        square(kShaft, base, base + kShaftHigh),
        square(kCap, base + kShaftHigh, base + kShaftHigh + kCapHigh),
    };
}

// Whether the top of a tower can be seen from an eye at the cell `near`:
// whether the line to it is over the ground all the way.
bool seen_from(const Land& land, Cell near, const Box& top) {
    const auto metres = static_cast<float>(kStepsPerMetre);
    const float eye = (static_cast<float>(ground_at(land, near.x, near.z)) / metres) + kEye;
    const Cell at = {top.low.x + (top.size.x / 2), top.low.y + top.size.y,
                     top.low.z + (top.size.z / 2)};
    const float height = static_cast<float>(at.y) * kCellSize;
    const auto dx = static_cast<float>(at.x - near.x);
    const auto dz = static_cast<float>(at.z - near.z);
    const float far = std::sqrt((dx * dx) + (dz * dz));
    // Every 4 m, short of the tower itself.
    const int looks = static_cast<int>(far / 8.0F);
    for (int look = 1; look < looks - 2; ++look) {
        const float share = static_cast<float>(look) / static_cast<float>(looks);
        const Cell over = {near.x + static_cast<std::int32_t>(std::lround(dx * share)), 0,
                           near.z + static_cast<std::int32_t>(std::lround(dz * share))};
        const float ground = static_cast<float>(ground_at(land, over.x, over.z)) / metres;
        if (eye + ((height - eye) * share) < ground + 0.5F) {
            return false;
        }
    }
    return true;
}

// A close look at a place that looked good: the ground as it is stood on,
// over the envelope and where the cutting goes, with no wall of the beds
// across the cutting. Fills in the site if it will do.
std::optional<Site> close_look(const Land& land, const Try& first) {
    const Box usual = first.envelope;
    const Cell corner = usual.low;
    const Span over =
        faces_over(land, corner, corner + Cell(usual.size.x + kCuttingWall, 0, usual.size.z));
    Site site;
    site.envelope = {
        .low = {corner.x, cell_under(over.low) - kCover - usual.size.y, corner.z},
        .size = usual.size,
    };
    const Cell mouth = cell_of(made_mouth(site.envelope));
    const std::int32_t north = mouth.z - kCuttingReach - kCuttingWall;
    const std::int32_t south = mouth.z + kCuttingReach + kCuttingWall;
    const auto cutting = cutting_for(mouth, [&](std::int32_t west) {
        return faces_over(land, {west, 0, mouth.z - kCuttingReach},
                          {west + land.block, 0, mouth.z + kCuttingReach});
    });
    if (!cutting) {
        return std::nullopt;
    }
    const auto [length, top] = *cutting;
    const std::int32_t west = mouth.x - length;
    if (walled(land, {west, 0, north}, {mouth.x + kCuttingWall, 0, south})) {
        return std::nullopt;
    }
    site.cutting.length = length;
    site.cutting.top = top;
    // Each length of the walls stands a kerb over the ground beside it, and
    // over the ramp.
    for (std::int32_t from = west; from < mouth.x; from += kCuttingStep) {
        const Span ground = faces_over(land, {from, 0, north}, {from + kCuttingStep, 0, south});
        const std::int32_t ramp = top - (((top - mouth.y) * (from - west)) / length);
        site.cutting.rims.push_back(std::max(cell_over(ground.high), ramp) + kKerb);
    }
    const Span back = faces_over(land, {mouth.x, 0, north}, {mouth.x + kCuttingWall, 0, south});
    site.cutting.back = cell_over(back.high) + kKerb;
    // The block of stone the way out leads to, standing a little proud of
    // the ground.
    const Cell plinth = {west + kPlinthIn, 0, mouth.z + kPlinthAside};
    const Span under = ground_over(land, plinth - Cell(2, 0, 2), plinth + Cell(2, 0, 2), 2);
    site.cutting.out = {plinth.x, cell_over(under.high) + 1, plinth.z};
    site.cutting.plinth_bottom = cell_under(under.low) - 2;
    const Cell approach = {west - kApproach, 0, mouth.z};
    const float ground = static_cast<float>(ground_at(land, approach.x, approach.z)) /
                         static_cast<float>(kStepsPerMetre);
    site.cutting.approach = moved(position_of(approach), {0.0F, ground, 0.0F});
    site.tower = tower_for(land, mouth, length);
    return site;
}

} // namespace

std::optional<Site> site_near(const Land& land, Cell near) {
    if (land.map == nullptr) {
        return std::nullopt;
    }
    std::vector<Try> tries;
    for (const std::int32_t ring : kRings) {
        for (std::int32_t around = 0; around < kAround; ++around) {
            const double turn = 2.0 * std::numbers::pi * around / kAround;
            const Cell at = {
                near.x + static_cast<std::int32_t>(std::lround(ring * std::cos(turn))), 0,
                near.z + static_cast<std::int32_t>(std::lround(ring * std::sin(turn)))};
            if (const std::optional<Try> made = first_look(land, near, at)) {
                tries.push_back(*made);
            }
        }
    }
    std::ranges::stable_sort(tries, [](const Try& a, const Try& b) { return a.cost < b.cost; });
    std::optional<Site> unseen;
    for (std::size_t look = 0; look < std::min(tries.size(), kClosely); ++look) {
        const std::optional<Site> site = close_look(land, tries.at(look));
        if (!site) {
            continue;
        }
        if (seen_from(land, near, site->tower.back())) {
            return site;
        }
        if (!unseen) {
            unseen = site;
        }
    }
    return unseen;
}

std::uint64_t site_seed(const Site& site) {
    const auto x = static_cast<std::uint32_t>(site.envelope.low.x);
    const auto z = static_cast<std::uint32_t>(site.envelope.low.z);
    return scrambled((std::uint64_t{x} << 32U) | z);
}

MadeDungeon add_site(Dungeon& level, const Site& site, std::uint64_t seed) {
    MadeDungeon made = made_dungeon(seed, site.envelope, site.cutting);
    Dungeon& dungeon = made.dungeon;
    level.pieces.insert(level.pieces.end(), dungeon.pieces.begin(), dungeon.pieces.end());
    for (const Box& box : site.tower) {
        level.pieces.push_back(on_grid(Shape::Box, box));
    }
    // The spaces that are roofed first, the level's and then the dungeon's,
    // and after them those that are open to the sky, likewise.
    const auto split = [](const Dungeon& of) {
        return of.spaces.cbegin() + static_cast<std::ptrdiff_t>(of.spaces.size() - of.open_spaces);
    };
    std::vector<Space> spaces(level.spaces.cbegin(), split(level));
    spaces.insert(spaces.end(), dungeon.spaces.cbegin(), split(dungeon));
    spaces.insert(spaces.end(), split(level), level.spaces.cend());
    spaces.insert(spaces.end(), split(dungeon), dungeon.spaces.cend());
    level.spaces = std::move(spaces);
    level.open_spaces += dungeon.open_spaces;
    level.portals.insert(level.portals.end(), dungeon.portals.begin(), dungeon.portals.end());
    level.locks.insert(level.locks.end(), dungeon.locks.begin(), dungeon.locks.end());
    level.circuit = dungeon.circuit;
    level.places_to_gold = dungeon.places_to_gold;
    if (level.land) {
        level.land->holes.push_back(cutting_air(site.envelope, site.cutting));
    }
    return made;
}

} // namespace world
