#include "places/site.h"

#include "chance/chance.h"
#include "land/cut.h"
#include "land/land.h"
#include "land/map.h"
#include "land/walk.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <queue>
#include <unordered_map>
#include <utility>
#include <vector>

namespace places {

namespace {

// Everything here is in cells, or in steps for heights of the ground.

// A site is put on the corners of blocks of this many cells, so that the
// hole over its cutting is whole blocks of every size up to 4 m.
constexpr std::int32_t kAlign = dungeon::kCuttingStep;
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
// How many places are looked at on each ring.
constexpr std::int32_t kAround = 16;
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
// The rings that a site that is walked to is looked for on: 400 m to 550 m
// off, about as far as somebody runs in two minutes, with the way winding.
constexpr std::array kFurtherRings = {800, 900, 1000, kSitesWithin};
// Sites are kept this far apart, and what stands of them over the ground
// this far from the way to another: 8 m and 1 m.
constexpr std::int32_t kApart = 16;
constexpr std::int32_t kClear = 2;
// A way on foot keeps within this many cells of either end, beyond the
// straight line between them: 150 m.
constexpr std::int32_t kWayReach = 300;

constexpr std::int32_t round_up(std::int32_t value, std::int32_t to) {
    return world::floor_divide(value + to - 1, to) * to;
}

// How high the ground is at a cell's corner, in steps.
std::int32_t ground_at(const world::Land& land, std::int32_t x, std::int32_t z) {
    return land::land_top(land, world::position_of({x, 0, z}));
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

Span ground_over(const world::Land& land, world::Cell low, world::Cell high, std::int32_t every) {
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
Span faces_over(const world::Land& land, world::Cell low, world::Cell high) {
    const std::int32_t x = world::floor_divide(low.x, land.block) * land.block;
    const std::int32_t z = world::floor_divide(low.z, land.block) * land.block;
    const land::LandFaces faces = land::land_faces(land, x, z, round_up(high.x - x, land.block),
                                                   round_up(high.z - z, land.block));
    Span span;
    const auto steps = static_cast<float>(world::kStepsPerMetre);
    for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
        for (const world::Vec3 corner : triangle) {
            const float height =
                (corner.y * steps) + static_cast<float>(faces.from.y * world::kStepsPerCell);
            span.take(static_cast<std::int32_t>(std::floor(height)));
            span.take(static_cast<std::int32_t>(std::ceil(height)));
        }
    }
    return span;
}

// Whether any wall of the beds, or hollow, crosses the ground of a
// rectangle of whole blocks.
bool walled(const world::Land& land, world::Cell low, world::Cell high) {
    const std::int32_t x = world::floor_divide(low.x, land.block) * land.block;
    const std::int32_t z = world::floor_divide(low.z, land.block) * land.block;
    const std::int32_t wide = round_up(high.x - x, land.block) / land.block;
    const std::int32_t deep = round_up(high.z - z, land.block) / land.block;
    const land::LandSquares squares(*land.map, x, z, wide, deep, land.block);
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
    return world::floor_divide(steps, world::kStepsPerCell);
}

constexpr std::int32_t cell_over(std::int32_t steps) {
    return world::floor_divide(steps + world::kStepsPerCell - 1, world::kStepsPerCell);
}

// A place that might do, with the middle of the way in at `mouth`, on the
// envelope's west face: how deep the envelope has to go for the ground
// over it, how long the cutting is for that, and how much the ground under
// the cutting rises and falls.
struct Try {
    world::Cell mouth;
    world::Box envelope;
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
std::optional<Length> cutting_for(world::Cell mouth, const Ground& across_west_end) {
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
std::optional<Try> first_look(const world::Land& land, world::Cell near, world::Cell at) {
    const world::Box usual = dungeon::made_envelope({});
    const world::Cell mouth_in = cell_of(dungeon::made_mouth(usual));
    // The envelope's north-west corner, on the corners of blocks.
    const world::Cell corner = {world::floor_divide(at.x, kAlign) * kAlign, 0,
                                (world::floor_divide(at.z, kAlign) * kAlign) - mouth_in.z +
                                    kCuttingReach};
    const Span over =
        ground_over(land, corner, corner + world::Cell(usual.size.x, 0, usual.size.z), 32);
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
std::vector<world::Box> tower_for(const world::Land& land, world::Cell mouth, std::int32_t length) {
    const world::Cell middle = {mouth.x - (length / 2), 0, mouth.z - kTowerAside};
    const Span ground = ground_over(land, middle - world::Cell(kBase / 2, 0, kBase / 2),
                                    middle + world::Cell(kBase / 2, 0, kBase / 2), 4);
    const std::int32_t foot = cell_under(ground.low) - 4;
    const std::int32_t base = cell_over(ground.high) + kBaseHigh;
    const auto square = [&middle](std::int32_t across, std::int32_t from, std::int32_t to) {
        return world::Box{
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

// Whether the top of a tower can be seen from an eye over the ground at the
// cell `near`.
bool seen_from(const world::Land& land, world::Cell near, const world::Box& top) {
    const auto metres = static_cast<float>(world::kStepsPerMetre);
    const float eye = (static_cast<float>(ground_at(land, near.x, near.z)) / metres) + kEye;
    const world::Cell at = {top.low.x + (top.size.x / 2), top.low.y + top.size.y,
                            top.low.z + (top.size.z / 2)};
    return in_sight(land, near, eye, at);
}

// A close look at a place that looked good: the ground as it is stood on,
// over the envelope and where the cutting goes, with no wall of the beds
// across the cutting. Fills in the site if it will do.
std::optional<Site> close_look(const world::Land& land, const Try& first) {
    const world::Box usual = first.envelope;
    const world::Cell corner = usual.low;
    const Span over = faces_over(
        land, corner, corner + world::Cell(usual.size.x + kCuttingWall, 0, usual.size.z));
    Site site;
    site.envelope = {
        .low = {corner.x, cell_under(over.low) - kCover - usual.size.y, corner.z},
        .size = usual.size,
    };
    const world::Cell mouth = cell_of(dungeon::made_mouth(site.envelope));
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
    for (std::int32_t from = west; from < mouth.x; from += dungeon::kCuttingStep) {
        const Span ground =
            faces_over(land, {from, 0, north}, {from + dungeon::kCuttingStep, 0, south});
        const std::int32_t ramp = top - (((top - mouth.y) * (from - west)) / length);
        site.cutting.rims.push_back(std::max(cell_over(ground.high), ramp) + kKerb);
    }
    const Span back = faces_over(land, {mouth.x, 0, north}, {mouth.x + kCuttingWall, 0, south});
    site.cutting.back = cell_over(back.high) + kKerb;
    // The block of stone the way out leads to, standing a little proud of
    // the ground.
    const world::Cell plinth = {west + kPlinthIn, 0, mouth.z + kPlinthAside};
    const Span under =
        ground_over(land, plinth - world::Cell(2, 0, 2), plinth + world::Cell(2, 0, 2), 2);
    site.cutting.out = {plinth.x, cell_over(under.high) + 1, plinth.z};
    site.cutting.plinth_bottom = cell_under(under.low) - 2;
    const world::Cell approach = {west - kApproach, 0, mouth.z};
    const float ground = static_cast<float>(ground_at(land, approach.x, approach.z)) /
                         static_cast<float>(world::kStepsPerMetre);
    site.cutting.approach = moved(position_of(approach), {0.0F, ground, 0.0F});
    site.tower = tower_for(land, mouth, length);
    return site;
}

// The middle of a site's way in, at the west face of its envelope.
world::Cell mouth_of_site(const Site& site) {
    return cell_of(dungeon::made_mouth(site.envelope));
}

// The smallest box that holds two, as seen from above.
world::Box joined(const world::Box& a, const world::Box& b) {
    const world::Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const world::Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                              std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

// A box, as seen from above, made bigger by `by` cells all round.
world::Box grown(const world::Box& box, std::int32_t by) {
    return {
        .low = box.low - world::Cell(by, 0, by),
        .size = box.size + world::Cell(2 * by, 0, 2 * by),
    };
}

// Whether two boxes overlap, seen from above.
bool overlap(const world::Box& a, const world::Box& b) {
    return a.low.x < b.low.x + b.size.x && b.low.x < a.low.x + a.size.x &&
           a.low.z < b.low.z + b.size.z && b.low.z < a.low.z + a.size.z;
}

} // namespace

bool sound(const Site& site) {
    // As far from the middle of the world as it goes, east and south; and
    // as far up or down, or across, as anything of a site is.
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    constexpr std::int32_t kHighest = 1'048'576;
    constexpr std::int32_t kWidest = 4096;
    constexpr std::size_t kMostTower = 16;
    const auto in_world = [](world::Cell at) {
        return std::abs(at.x) <= kHalfWorld && std::abs(at.z) <= kHalfWorld &&
               std::abs(at.y) <= kHighest;
    };
    const auto high = [](std::int32_t at) { return std::abs(at) <= kHighest; };
    const world::Cell size = site.envelope.size;
    const dungeon::Cutting& cutting = site.cutting;
    const bool envelope = in_world(site.envelope.low) && size.x > 0 && size.y > 0 && size.z > 0 &&
                          size.x <= (dungeon::kMostEnvelopeColumns + 1) * dungeon::kColumnCells &&
                          size.z <= (dungeon::kMostEnvelopeColumns + 1) * dungeon::kColumnCells &&
                          size.y <= (dungeon::kMostEnvelopeFloors + 1) * dungeon::kFloorCells;
    const bool cut =
        cutting.length > 0 && cutting.length <= kWidest &&
        cutting.rims.size() <= static_cast<std::size_t>(kWidest / dungeon::kCuttingStep) &&
        high(cutting.top) && high(cutting.back) && high(cutting.plinth_bottom) &&
        in_world(cutting.out) && std::ranges::all_of(cutting.rims, high);
    const bool tower = site.tower.size() <= kMostTower &&
                       std::ranges::all_of(site.tower, [&](const world::Box& box) {
                           return in_world(box.low) && box.size.x > 0 && box.size.y > 0 &&
                                  box.size.z > 0 && box.size.x <= kWidest &&
                                  box.size.y <= kWidest && box.size.z <= kWidest;
                       });
    return envelope && cut && tower;
}

std::vector<world::Box> site_marks(const Site& site) {
    const world::Cell mouth = mouth_of_site(site);
    const std::int32_t side = kCuttingReach + kCuttingWall;
    std::vector<world::Box> marks = {
        {
            .low = {mouth.x - site.cutting.length, 0, mouth.z - side},
            .size = {site.cutting.length + kCuttingWall, 0, 2 * side},
        },
    };
    if (!site.tower.empty()) {
        marks.push_back(site.tower.front());
    }
    for (world::Box& mark : marks) {
        mark.low.y = 0;
        mark.size.y = 0;
    }
    return marks;
}

world::Box site_extent(const Site& site) {
    world::Box extent = site.envelope;
    for (const world::Box& mark : site_marks(site)) {
        extent = joined(extent, mark);
    }
    const world::Cell out = site.cutting.out;
    const world::Box plinth = {
        .low = out - world::Cell(kCuttingReach, 0, kCuttingReach),
        .size = {2 * kCuttingReach, 0, 2 * kCuttingReach},
    };
    extent = joined(extent, plinth);
    extent.low.y = 0;
    extent.size.y = 0;
    return extent;
}

namespace {

// A site that might be put somewhere: how much it would be noticed, and
// whether its tower can be seen from where it is looked for from.
struct Candidate {
    Site site;
    float noticed = 0.0F;
    bool seen = false;
};

// Whether one candidate is to be tried before another: one that would hardly
// be noticed before one that would, and of those that would, the one that
// would be noticed less.
bool sooner(const Candidate& a, const Candidate& b) {
    const bool a_hardly = a.noticed < kHardlyNoticed;
    const bool b_hardly = b.noticed < kHardlyNoticed;
    if (a_hardly != b_hardly) {
        return a_hardly;
    }
    return !a_hardly && a.noticed < b.noticed;
}

// A site with the way to it on foot from `from`, round the marks of every
// site in `marks` and of its own; nothing if there is no such way.
std::optional<SiteAndWay> walked_to(const world::Land& land, world::Cell from,
                                    const std::vector<world::Box>& marks,
                                    const Candidate& candidate) {
    const Site& site = candidate.site;
    std::vector<world::Box> blocked;
    blocked.reserve(marks.size() + 2);
    for (const world::Box& mark : marks) {
        blocked.push_back(grown(mark, kClear));
    }
    for (const world::Box& mark : site_marks(site)) {
        blocked.push_back(grown(mark, kClear));
    }
    const world::Cell approach = cell_of(site.cutting.approach);
    std::optional<std::vector<world::Position>> way =
        land::way_on_foot(land, from, {approach.x, 0, approach.z}, blocked, kWayReach);
    if (!way) {
        return std::nullopt;
    }
    // The way goes from corner to corner of the blocks, and then to the top
    // of the cutting, which has to be walked up to as well: the nearest
    // corner may be at the foot of a wall it stands on.
    if (!way->empty()) {
        const world::Vec3 last = from_to(way->back(), site.cutting.approach);
        if (last.y > (land::kWayUp * std::hypot(last.x, last.z)) + land::kStepUp) {
            return std::nullopt;
        }
    }
    way->push_back(site.cutting.approach);
    return SiteAndWay{.site = site, .way = std::move(*way), .noticed = candidate.noticed};
}

} // namespace

std::optional<SiteAndWay> site_from(const world::Land& land, world::Cell from,
                                    const std::vector<world::Box>& taken,
                                    const std::vector<world::Box>& marks,
                                    const Remembered& remembered) {
    if (land.map == nullptr) {
        return std::nullopt;
    }
    std::vector<Try> tries;
    for (const std::int32_t ring : kFurtherRings) {
        for (std::int32_t around = 0; around < kAround; ++around) {
            const double turn = 2.0 * std::numbers::pi * around / kAround;
            const world::Cell at = {
                from.x + static_cast<std::int32_t>(std::lround(ring * std::cos(turn))), 0,
                from.z + static_cast<std::int32_t>(std::lround(ring * std::sin(turn)))};
            if (const std::optional<Try> made = first_look(land, from, at)) {
                tries.push_back(*made);
            }
        }
    }
    // The best looking first; among those that look as good, as on level
    // land, as chance has it, by where they are, so that one way is not
    // always taken.
    const auto chance = [](const Try& at) {
        return chance::scrambled((std::uint64_t{static_cast<std::uint32_t>(at.mouth.x)} << 32U) |
                                 static_cast<std::uint32_t>(at.mouth.z));
    };
    std::ranges::sort(tries, [&chance](const Try& a, const Try& b) {
        return a.cost != b.cost ? a.cost < b.cost : chance(a) < chance(b);
    });
    // Each place that will do and is clear of everything else, best looking
    // first, with how much it would be noticed and whether its tower can be
    // seen. The first that would hardly be noticed and can be seen, and can
    // be walked to, is the one; until there is one, the rest are kept.
    std::vector<Candidate> rest;
    for (const Try& look : tries) {
        const std::optional<Site> site = close_look(land, look);
        if (!site) {
            continue;
        }
        const world::Box extent = grown(site_extent(*site), kApart);
        if (std::ranges::any_of(taken,
                                [&](const world::Box& box) { return overlap(box, extent); })) {
            continue;
        }
        Candidate candidate{
            .site = *site,
            .noticed = noticed(land, remembered, site->tower),
            .seen = seen_from(land, from, site->tower.back()),
        };
        if (candidate.seen && candidate.noticed < kHardlyNoticed) {
            if (std::optional<SiteAndWay> found = walked_to(land, from, marks, candidate)) {
                return found;
            }
            continue;
        }
        rest.push_back(std::move(candidate));
    }
    // Then those that would hardly be noticed, and then the rest, the least
    // noticed first.
    std::ranges::stable_sort(rest, sooner);
    for (const Candidate& candidate : rest) {
        if (std::optional<SiteAndWay> found = walked_to(land, from, marks, candidate)) {
            return found;
        }
    }
    return std::nullopt;
}

dungeon::MadeDungeon made_site(const Site& site, std::uint64_t seed) {
    dungeon::MadeDungeon made = made_dungeon(seed, site.envelope, site.cutting);
    for (const world::Box& box : site.tower) {
        made.dungeon.pieces.push_back(on_grid(world::Shape::Box, box));
    }
    return made;
}

world::Level site_outside(const Site& site) {
    world::Level outside = made_outside(site.envelope, site.cutting);
    for (const world::Box& box : site.tower) {
        outside.pieces.push_back(on_grid(world::Shape::Box, box));
    }
    return outside;
}

std::uint64_t site_seed(const Site& site) {
    const auto x = static_cast<std::uint32_t>(site.envelope.low.x);
    const auto z = static_cast<std::uint32_t>(site.envelope.low.z);
    return chance::scrambled((std::uint64_t{x} << 32U) | z);
}

void add_spaces(world::Level& level, const world::Level& dungeon) {
    // The spaces that are roofed first, the level's and then the dungeon's,
    // and after them those that are open to the sky, likewise.
    const auto split = [](const world::Level& of) {
        return of.spaces.cbegin() + static_cast<std::ptrdiff_t>(of.spaces.size() - of.open_spaces);
    };
    std::vector<world::Space> spaces(level.spaces.cbegin(), split(level));
    spaces.insert(spaces.end(), dungeon.spaces.cbegin(), split(dungeon));
    spaces.insert(spaces.end(), split(level), level.spaces.cend());
    spaces.insert(spaces.end(), split(dungeon), dungeon.spaces.cend());
    level.spaces = std::move(spaces);
    level.open_spaces += dungeon.open_spaces;
}

} // namespace places
