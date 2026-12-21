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
#include <queue>
#include <unordered_map>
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
// A way on foot goes up no steeper than this, rise over run: about 38
// degrees, well short of what the character can walk up. It goes down any
// drop: nothing is hurt by a fall.
constexpr float kWayUp = 0.8F;
// A way on foot keeps within this many cells of either end, beyond the
// straight line between them: 150 m.
constexpr std::int32_t kWayReach = 300;
// A way may step up this far, in metres, as well as going up a slope.
constexpr float kStepUp = 0.5F;
// A way on foot is given up once this many corners have been looked at.
constexpr std::size_t kMostCorners = 400'000;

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

// Whether the top of a tower can be seen from an eye over the ground at the
// cell `near`.
bool seen_from(const Land& land, Cell near, const Box& top) {
    const auto metres = static_cast<float>(kStepsPerMetre);
    const float eye = (static_cast<float>(ground_at(land, near.x, near.z)) / metres) + kEye;
    const Cell at = {top.low.x + (top.size.x / 2), top.low.y + top.size.y,
                     top.low.z + (top.size.z / 2)};
    return in_sight(land, near, eye, at);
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

// The middle of a site's way in, at the west face of its envelope.
Cell mouth_of_site(const Site& site) {
    return cell_of(made_mouth(site.envelope));
}

// The smallest box that holds two, as seen from above.
Box joined(const Box& a, const Box& b) {
    const Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                       std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

// A box, as seen from above, made bigger by `by` cells all round.
Box grown(const Box& box, std::int32_t by) {
    return {
        .low = box.low - Cell(by, 0, by),
        .size = box.size + Cell(2 * by, 0, 2 * by),
    };
}

// Whether two boxes overlap, seen from above.
bool overlap(const Box& a, const Box& b) {
    return a.low.x < b.low.x + b.size.x && b.low.x < a.low.x + a.size.x &&
           a.low.z < b.low.z + b.size.z && b.low.z < a.low.z + a.size.z;
}

// Whether a cell's corner is in a box, seen from above, edges and all.
bool on(const Box& box, std::int32_t x, std::int32_t z) {
    return x >= box.low.x && x <= box.low.x + box.size.x && z >= box.low.z &&
           z <= box.low.z + box.size.z;
}

// The corners of a land's blocks, as the search for a way on foot goes over
// them: by how many blocks east and south of the middle of the world.
struct Corner {
    std::int32_t i = 0;
    std::int32_t j = 0;

    [[nodiscard]] std::uint64_t key() const {
        return (std::uint64_t{static_cast<std::uint32_t>(i)} << 32U) |
               static_cast<std::uint32_t>(j);
    }
};

// What the search for a way on foot knows of the land: how high each corner
// is, once it has been looked at, and whether it can be gone over at all.
class Footing {
public:
    Footing(const Land& land, const std::vector<Box>& blocked, Corner from, Corner to)
        : land_(land), blocked_(blocked), from_(from), to_(to) {}

    [[nodiscard]] Cell cell(Corner corner) const {
        return {corner.i * land_.block, 0, corner.j * land_.block};
    }

    // The height of the ground there, in steps.
    [[nodiscard]] std::int32_t height(Corner corner) {
        const auto [at, added] = heights_.try_emplace(corner.key(), 0);
        if (added) {
            const Cell over = cell(corner);
            at->second = ground_at(land_, over.x, over.z);
        }
        return at->second;
    }

    // Whether a corner may be gone over: either end may, and otherwise
    // whatever is in nothing blocked and in no hole.
    [[nodiscard]] bool open(Corner corner) const {
        if ((corner.i == from_.i && corner.j == from_.j) ||
            (corner.i == to_.i && corner.j == to_.j)) {
            return true;
        }
        const Cell over = cell(corner);
        const auto in = [&over](const Box& box) { return on(box, over.x, over.z); };
        return std::ranges::none_of(blocked_, in) && std::ranges::none_of(land_.holes, in);
    }

private:
    const Land& land_;
    const std::vector<Box>& blocked_;
    Corner from_;
    Corner to_;
    std::unordered_map<std::uint64_t, std::int32_t> heights_;
};

// Whether the step from one corner to the next can be walked, `across`
// metres apart.
bool walkable(std::int32_t from, std::int32_t to, float across) {
    const float rise = static_cast<float>(to - from) / static_cast<float>(kStepsPerMetre);
    return rise <= kWayUp * across;
}

// The corners of a way, as places to walk to: where it turns, and the last.
std::vector<Position> places_of(Footing& footing, const std::vector<Corner>& corners) {
    std::vector<Position> places;
    const auto metres = static_cast<float>(kStepsPerMetre);
    for (std::size_t at = 1; at < corners.size(); ++at) {
        const bool last = at + 1 == corners.size();
        if (!last) {
            const Corner a = corners.at(at - 1);
            const Corner b = corners.at(at);
            const Corner c = corners.at(at + 1);
            if (b.i - a.i == c.i - b.i && b.j - a.j == c.j - b.j) {
                continue;
            }
        }
        const Corner corner = corners.at(at);
        const float ground = static_cast<float>(footing.height(corner)) / metres;
        places.push_back(moved(position_of(footing.cell(corner)), {0.0F, ground, 0.0F}));
    }
    return places;
}

// How far apart two corners are, in blocks.
float apart(Corner a, Corner b) {
    return std::hypot(static_cast<float>(a.i - b.i), static_cast<float>(a.j - b.j));
}

// The search for a way on foot, from corner to corner of the land's blocks,
// the nearest first by how far it has gone and how far it has to go.
class WaySearch {
public:
    WaySearch(const Land& land, const std::vector<Box>& blocked, Cell from, Cell to,
              std::int32_t reach)
        : start_(corner_of(land, from)), goal_(corner_of(land, to)),
          footing_(land, blocked, start_, goal_),
          most_(apart(start_, goal_) +
                (static_cast<float>(reach) / static_cast<float>(land.block))),
          across_(static_cast<float>(land.block) * kCellSize) {}

    std::optional<std::vector<Position>> run() {
        open_.push({.guess = apart(start_, goal_), .gone = 0.0F, .corner = start_});
        best_.emplace(start_.key(), 0.0F);
        came_from_.emplace(start_.key(), start_);
        std::size_t looked = 0;
        while (!open_.empty() && looked < kMostCorners) {
            const Open here = open_.top();
            open_.pop();
            if (here.gone > best_.at(here.corner.key())) {
                continue;
            }
            looked += 1;
            if (here.corner.i == goal_.i && here.corner.j == goal_.j) {
                return places_of(footing_, way_back());
            }
            for (std::int32_t di = -1; di <= 1; ++di) {
                for (std::int32_t dj = -1; dj <= 1; ++dj) {
                    if (di != 0 || dj != 0) {
                        step(here, di, dj);
                    }
                }
            }
        }
        return std::nullopt;
    }

private:
    struct Open {
        float guess = 0.0F;
        float gone = 0.0F;
        Corner corner;
    };
    struct Later {
        bool operator()(const Open& a, const Open& b) const {
            return a.guess > b.guess;
        }
    };

    static Corner corner_of(const Land& land, Cell cell) {
        const std::int32_t block = land.block;
        return {
            .i = floor_divide(cell.x + (block / 2), block),
            .j = floor_divide(cell.z + (block / 2), block),
        };
    }

    // Goes on from a corner to the one `di` blocks east and `dj` south, if
    // that can be walked and is the shortest way there yet.
    void step(const Open& here, std::int32_t di, std::int32_t dj) {
        const Corner next{.i = here.corner.i + di, .j = here.corner.j + dj};
        const bool diagonal = di != 0 && dj != 0;
        if (!footing_.open(next) || apart(next, start_) + apart(next, goal_) > most_) {
            return;
        }
        // Not round the corner of something blocked.
        if (diagonal && (!footing_.open({.i = here.corner.i + di, .j = here.corner.j}) ||
                         !footing_.open({.i = here.corner.i, .j = here.corner.j + dj}))) {
            return;
        }
        const float length = diagonal ? std::numbers::sqrt2_v<float> : 1.0F;
        if (!walkable(footing_.height(here.corner), footing_.height(next), length * across_)) {
            return;
        }
        const float gone = here.gone + length;
        const auto [at, added] = best_.try_emplace(next.key(), gone);
        if (!added && at->second <= gone) {
            return;
        }
        at->second = gone;
        came_from_.insert_or_assign(next.key(), here.corner);
        open_.push({.guess = gone + apart(next, goal_), .gone = gone, .corner = next});
    }

    // The corners of the way found, from the start to the goal.
    [[nodiscard]] std::vector<Corner> way_back() const {
        std::vector<Corner> corners = {goal_};
        while (corners.back().i != start_.i || corners.back().j != start_.j) {
            corners.push_back(came_from_.at(corners.back().key()));
        }
        std::ranges::reverse(corners);
        return corners;
    }

    Corner start_;
    Corner goal_;
    Footing footing_;
    // How far round a way may go, in blocks, and how far apart corners are
    // side by side, in metres.
    float most_;
    float across_;
    std::priority_queue<Open, std::vector<Open>, Later> open_;
    std::unordered_map<std::uint64_t, Corner> came_from_;
    std::unordered_map<std::uint64_t, float> best_;
};

} // namespace

bool sound(const Site& site) {
    // As far from the middle of the world as it goes, east and south; and
    // as far up or down, or across, as anything of a site is.
    constexpr std::int32_t kHalfWorld = (kWorldSectors / 2) * kSectorCells;
    constexpr std::int32_t kHighest = 1'048'576;
    constexpr std::int32_t kWidest = 4096;
    constexpr std::size_t kMostTower = 16;
    const auto in_world = [](Cell at) {
        return std::abs(at.x) <= kHalfWorld && std::abs(at.z) <= kHalfWorld &&
               std::abs(at.y) <= kHighest;
    };
    const auto high = [](std::int32_t at) { return std::abs(at) <= kHighest; };
    const Cell size = site.envelope.size;
    const Cutting& cutting = site.cutting;
    const bool envelope = in_world(site.envelope.low) && size.x > 0 && size.y > 0 && size.z > 0 &&
                          size.x <= (kMostEnvelopeColumns + 1) * kColumnCells &&
                          size.z <= (kMostEnvelopeColumns + 1) * kColumnCells &&
                          size.y <= (kMostEnvelopeFloors + 1) * kFloorCells;
    const bool cut = cutting.length > 0 && cutting.length <= kWidest &&
                     cutting.rims.size() <= static_cast<std::size_t>(kWidest / kCuttingStep) &&
                     high(cutting.top) && high(cutting.back) && high(cutting.plinth_bottom) &&
                     in_world(cutting.out) && std::ranges::all_of(cutting.rims, high);
    const bool tower =
        site.tower.size() <= kMostTower && std::ranges::all_of(site.tower, [&](const Box& box) {
            return in_world(box.low) && box.size.x > 0 && box.size.y > 0 && box.size.z > 0 &&
                   box.size.x <= kWidest && box.size.y <= kWidest && box.size.z <= kWidest;
        });
    return envelope && cut && tower;
}

std::vector<Box> site_marks(const Site& site) {
    const Cell mouth = mouth_of_site(site);
    const std::int32_t side = kCuttingReach + kCuttingWall;
    std::vector<Box> marks = {
        {
            .low = {mouth.x - site.cutting.length, 0, mouth.z - side},
            .size = {site.cutting.length + kCuttingWall, 0, 2 * side},
        },
    };
    if (!site.tower.empty()) {
        marks.push_back(site.tower.front());
    }
    for (Box& mark : marks) {
        mark.low.y = 0;
        mark.size.y = 0;
    }
    return marks;
}

Box site_extent(const Site& site) {
    Box extent = site.envelope;
    for (const Box& mark : site_marks(site)) {
        extent = joined(extent, mark);
    }
    const Cell out = site.cutting.out;
    const Box plinth = {
        .low = out - Cell(kCuttingReach, 0, kCuttingReach),
        .size = {2 * kCuttingReach, 0, 2 * kCuttingReach},
    };
    extent = joined(extent, plinth);
    extent.low.y = 0;
    extent.size.y = 0;
    return extent;
}

std::optional<std::vector<Position>> way_on_foot(const Land& land, Cell from, Cell to,
                                                 const std::vector<Box>& blocked,
                                                 std::int32_t reach) {
    WaySearch search(land, blocked, from, to, reach);
    return search.run();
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
std::optional<SiteAndWay> walked_to(const Land& land, Cell from, const std::vector<Box>& marks,
                                    const Candidate& candidate) {
    const Site& site = candidate.site;
    std::vector<Box> blocked;
    blocked.reserve(marks.size() + 2);
    for (const Box& mark : marks) {
        blocked.push_back(grown(mark, kClear));
    }
    for (const Box& mark : site_marks(site)) {
        blocked.push_back(grown(mark, kClear));
    }
    const Cell approach = cell_of(site.cutting.approach);
    std::optional<std::vector<Position>> way =
        way_on_foot(land, from, {approach.x, 0, approach.z}, blocked, kWayReach);
    if (!way) {
        return std::nullopt;
    }
    // The way goes from corner to corner of the blocks, and then to the top
    // of the cutting, which has to be walked up to as well: the nearest
    // corner may be at the foot of a wall it stands on.
    if (!way->empty()) {
        const Vec3 last = from_to(way->back(), site.cutting.approach);
        if (last.y > (kWayUp * std::hypot(last.x, last.z)) + kStepUp) {
            return std::nullopt;
        }
    }
    way->push_back(site.cutting.approach);
    return SiteAndWay{.site = site, .way = std::move(*way), .noticed = candidate.noticed};
}

} // namespace

std::optional<SiteAndWay> site_from(const Land& land, Cell from, const std::vector<Box>& taken,
                                    const std::vector<Box>& marks, const Remembered& remembered) {
    if (land.map == nullptr) {
        return std::nullopt;
    }
    std::vector<Try> tries;
    for (const std::int32_t ring : kFurtherRings) {
        for (std::int32_t around = 0; around < kAround; ++around) {
            const double turn = 2.0 * std::numbers::pi * around / kAround;
            const Cell at = {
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
        return scrambled((std::uint64_t{static_cast<std::uint32_t>(at.mouth.x)} << 32U) |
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
        const Box extent = grown(site_extent(*site), kApart);
        if (std::ranges::any_of(taken, [&](const Box& box) { return overlap(box, extent); })) {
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

MadeDungeon made_site(const Site& site, std::uint64_t seed) {
    MadeDungeon made = made_dungeon(seed, site.envelope, site.cutting);
    for (const Box& box : site.tower) {
        made.dungeon.pieces.push_back(on_grid(Shape::Box, box));
    }
    return made;
}

Dungeon site_outside(const Site& site) {
    Dungeon outside = made_outside(site.envelope, site.cutting);
    for (const Box& box : site.tower) {
        outside.pieces.push_back(on_grid(Shape::Box, box));
    }
    return outside;
}

std::uint64_t site_seed(const Site& site) {
    const auto x = static_cast<std::uint32_t>(site.envelope.low.x);
    const auto z = static_cast<std::uint32_t>(site.envelope.low.z);
    return scrambled((std::uint64_t{x} << 32U) | z);
}

void add_spaces(Dungeon& level, const Dungeon& dungeon) {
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
}

} // namespace world
