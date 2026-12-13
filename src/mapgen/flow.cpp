#include "mapgen/flow.h"

#include "mapgen/rows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>
#include <stdexcept>

namespace mapgen {

namespace {

constexpr Index kSea = 0;

// Which squares are under the sea. Water at or below the level of the sea
// is sea if there is a great deal of it joined together: at least a
// two-hundredth of the world, which is more than any lake. If none is as big
// as that, the biggest is the sea.
std::vector<std::uint8_t> open_sea(const Grid& grid, std::span<const float> ground) {
    constexpr Index kUnseen = 0xffffffffU;
    std::vector<Index> water(grid.count(), kUnseen);
    std::vector<std::size_t> sizes;
    std::vector<Index> edge;
    for (Index start = 0; start < grid.count(); ++start) {
        if (ground[start] > 0 || water[start] != kUnseen) {
            continue;
        }
        const auto body = static_cast<Index>(sizes.size());
        std::size_t size = 0;
        water[start] = body;
        edge.assign(1, start);
        while (!edge.empty()) {
            const Index square = edge.back();
            edge.pop_back();
            size += 1;
            for (const Step step : kRound) {
                const Index beside = grid.beside(square, step);
                if (ground[beside] <= 0 && water[beside] == kUnseen) {
                    water[beside] = body;
                    edge.push_back(beside);
                }
            }
        }
        sizes.push_back(size);
    }
    if (sizes.empty()) {
        throw std::invalid_argument("a world with no sea has nowhere for water to go");
    }
    const std::size_t least = std::min(grid.count() / 200, *std::ranges::max_element(sizes));
    std::vector<std::uint8_t> sea(grid.count());
    for (std::size_t square = 0; square < grid.count(); ++square) {
        sea[square] = water[square] != kUnseen && sizes[water[square]] >= least ? 1 : 0;
    }
    return sea;
}

// The neighbour a square's water runs to, or the square itself if none is
// lower.
//
// Water runs the steepest way down, which is seldom straight at a neighbour.
// If it always went to the neighbour nearest that way, every river on a
// smooth slope would run the same one of eight ways, side by side for ever.
// So where the steepest way lies between two neighbours, some squares send
// their water to one and some to the other, more of them to the nearer: and
// rivers wander about the true way down, and meet. Which a square does is
// settled by a number of its own, so it is the same every time.
Index downward(const Grid& grid, std::span<const float> ground, Index square) {
    constexpr float kDiagonal = std::numbers::sqrt2_v<float>;
    std::array<float, 8> slopes{};
    std::array<Index, 8> round{};
    std::size_t steepest = 0;
    for (std::size_t way = 0; way < 8; ++way) {
        round.at(way) = grid.beside(square, kRound.at(way));
        // Every other way round is a diagonal.
        slopes.at(way) =
            (ground[square] - ground[round.at(way)]) / (way % 2 == 0 ? 1.0F : kDiagonal);
        if (slopes.at(way) > slopes.at(steepest)) {
            steepest = way;
        }
    }
    if (slopes.at(steepest) <= 0) {
        return square;
    }
    const std::size_t left = (steepest + 7) % 8;
    const std::size_t right = (steepest + 1) % 8;
    const std::size_t second = slopes.at(left) > slopes.at(right) ? left : right;
    if (slopes.at(second) <= 0) {
        return round.at(steepest);
    }
    // Of the two, one is straight across and one is a diagonal. The ground
    // between them is a flat triangle, and this is which way it slopes: a
    // quarter turn is all the way to the diagonal.
    const std::size_t straight = steepest % 2 == 0 ? steepest : second;
    const std::size_t diagonal = steepest % 2 == 0 ? second : steepest;
    const float along = ground[square] - ground[round.at(straight)];
    const float across = ground[round.at(straight)] - ground[round.at(diagonal)];
    if (along <= 0) {
        return round.at(diagonal);
    }
    if (across <= 0) {
        return round.at(straight);
    }
    const float turn = std::atan2(across, along) / (std::numbers::pi_v<float> / 4.0F);
    return grid.chance(square, 0) < turn ? round.at(diagonal) : round.at(straight);
}

std::vector<Index> downhill(const Grid& grid, std::span<const float> ground,
                            std::span<const std::uint8_t> sea) {
    std::vector<Index> to(grid.count());
    for_squares(grid, [&](Index square) {
        to[square] = sea[square] != 0 ? square : downward(grid, ground, square);
    });
    return to;
}

// Every square, each after the one its water goes to: those that go nowhere
// first, then whatever drains into them, and so on upstream.
std::vector<Index> upstream_order(std::span<const Index> to) {
    const std::size_t count = to.size();
    // The squares that drain into each square, one list after another.
    std::vector<Index> starts(count + 1, 0);
    for (std::size_t square = 0; square < count; ++square) {
        if (to[square] != square) {
            starts[to[square] + 1] += 1;
        }
    }
    std::partial_sum(starts.begin(), starts.end(), starts.begin());
    std::vector<Index> from(count);
    std::vector<Index> filled(starts.begin(), starts.end() - 1);
    for (std::size_t square = 0; square < count; ++square) {
        if (to[square] != square) {
            from[filled[to[square]]] = static_cast<Index>(square);
            filled[to[square]] += 1;
        }
    }

    std::vector<Index> order;
    order.reserve(count);
    for (std::size_t square = 0; square < count; ++square) {
        if (to[square] == square) {
            order.push_back(static_cast<Index>(square));
        }
    }
    for (std::size_t next = 0; next < order.size(); ++next) {
        const Index square = order[next];
        order.insert(order.end(), from.begin() + starts[square], from.begin() + starts[square + 1]);
    }
    if (order.size() != count) {
        throw std::logic_error("water runs in a ring");
    }
    return order;
}

// Numbers the hollows, and says which each square drains into.
void find_hollows(Flow& flow) {
    flow.hollow.assign(flow.to.size(), kSea);
    flow.bottoms.assign(1, 0);
    for (const Index square : flow.order) {
        if (flow.to[square] != square) {
            flow.hollow[square] = flow.hollow[flow.to[square]];
        } else if (flow.sea[square] == 0) {
            flow.hollow[square] = static_cast<Index>(flow.bottoms.size());
            flow.bottoms.push_back(square);
        }
    }
}

// A way from one hollow to the next: two neighbouring squares that drain
// into different hollows, and how high water has to stand to get across.
struct Pass {
    float height = 0;
    // How high the lower of the two squares is.
    float low = 0;
    Index one = 0;
    Index other = 0;

    // Lowest first; and of passes as high as each other, which all those
    // over one square of a rim are, the one that goes down furthest.
    friend auto operator<=>(const Pass&, const Pass&) = default;
};

std::vector<Pass> find_passes(const Grid& grid, std::span<const float> ground,
                              std::span<const Index> hollow) {
    std::vector<Pass> passes;
    for (Index square = 0; square < hollow.size(); ++square) {
        for (std::size_t step = 0; step < 4; ++step) {
            const Index neighbour = grid.beside(square, kRound.at(step));
            if (hollow[square] != hollow[neighbour]) {
                passes.push_back({
                    .height = std::max(ground[square], ground[neighbour]),
                    .low = std::min(ground[square], ground[neighbour]),
                    .one = square,
                    .other = neighbour,
                });
            }
        }
    }
    std::ranges::sort(passes);
    return passes;
}

// Which sets of hollows have been joined so far.
struct Joined {
    std::vector<Index> leader;

    explicit Joined(std::size_t count) : leader(count) {
        std::iota(leader.begin(), leader.end(), Index{0});
    }
    Index of(Index hollow) {
        while (leader[hollow] != hollow) {
            leader[hollow] = leader[leader[hollow]];
            hollow = leader[hollow];
        }
        return hollow;
    }
    bool join(Index a, Index b) {
        a = of(a);
        b = of(b);
        if (a == b) {
            return false;
        }
        leader[std::max(a, b)] = std::min(a, b);
        return true;
    }
};

// The passes that water uses: taking the lowest first, each pass that joins
// two hollows not yet joined. Along these, every hollow reaches the sea by
// the way that makes its water stand lowest.
std::vector<Pass> passes_used(std::span<const Pass> passes, std::span<const Index> hollow,
                              std::size_t hollows) {
    Joined joined(hollows);
    std::vector<Pass> used;
    used.reserve(hollows - 1);
    for (const Pass& pass : passes) {
        if (joined.join(hollow[pass.one], hollow[pass.other])) {
            used.push_back(pass);
        }
    }
    if (used.size() != hollows - 1) {
        throw std::logic_error("a hollow has no way out");
    }
    return used;
}

// Turns the water of a hollow round: from the square at its way out, back
// along the squares that ran down to its bottom, each now runs to the one
// before it, and the first runs out to `outside`.
void turn_round(std::span<Index> to, Index way_out, Index outside) {
    Index before = outside;
    Index square = way_out;
    while (true) {
        const Index after = to[square];
        to[square] = before;
        if (after == square) {
            return;
        }
        before = square;
        square = after;
    }
}

// Works outward from the sea along the passes used: each hollow reached
// spills over the pass it was reached by, into the square on the far side,
// and stands at least as high as the one it spills into.
std::vector<float> spill(std::span<const Pass> used, Flow& flow) {
    const std::size_t hollows = flow.bottoms.size();
    // The passes at each hollow, one list after another.
    std::vector<Index> starts(hollows + 1, 0);
    for (const Pass& pass : used) {
        starts[flow.hollow[pass.one] + 1] += 1;
        starts[flow.hollow[pass.other] + 1] += 1;
    }
    std::partial_sum(starts.begin(), starts.end(), starts.begin());
    std::vector<Index> at(starts.back());
    std::vector<Index> filled(starts.begin(), starts.end() - 1);
    for (Index pass = 0; pass < used.size(); ++pass) {
        at[filled[flow.hollow[used[pass].one]]++] = pass;
        at[filled[flow.hollow[used[pass].other]]++] = pass;
    }

    constexpr float kUnreached = -1;
    std::vector<float> brim(hollows, kUnreached);
    brim[kSea] = 0;
    flow.lake.resize(hollows);
    std::iota(flow.lake.begin(), flow.lake.end(), Index{0});
    std::vector<Index> reached = {kSea};
    reached.reserve(hollows);
    for (std::size_t next = 0; next < reached.size(); ++next) {
        const Index from = reached[next];
        for (Index entry = starts[from]; entry < starts[from + 1]; ++entry) {
            const Pass& pass = used[at[entry]];
            const bool one_is_here = flow.hollow[pass.one] == from;
            const Index near_side = one_is_here ? pass.one : pass.other;
            const Index far_side = one_is_here ? pass.other : pass.one;
            const Index far_hollow = flow.hollow[far_side];
            if (brim[far_hollow] != kUnreached) {
                continue;
            }
            brim[far_hollow] = std::max(pass.height, brim[from]);
            if (from != kSea && pass.height <= brim[from]) {
                flow.lake[far_hollow] = flow.lake[from];
            }
            turn_round(flow.to, far_side, near_side);
            reached.push_back(far_hollow);
        }
    }
    return brim;
}

// Whether the water of `from` comes to `to` on its way down.
bool reaches(std::span<const Index> to, Index from, Index target) {
    while (from != target && to[from] != from) {
        from = to[from];
    }
    return from == target;
}

// Two streams that run corner to corner across the same four squares cross
// without meeting, which water does not do. It can happen where a stream
// has wandered off the steepest way, and where a lake spills. One of the two
// is then sent to a square beside it instead and so into the other: the
// first, if that neither sends water up nor round in a ring, and if it
// would, the second, which then does neither.
void uncross(const Grid& grid, std::span<const float> level, std::span<Index> to) {
    for (Index square = 0; square < to.size(); ++square) {
        for (std::size_t corner = 1; corner < kRound.size(); corner += 2) {
            const Step step = kRound.at(corner);
            const Index below = grid.beside(square, step);
            if (to[square] != below || below == square) {
                continue;
            }
            const Index east = grid.beside(square, {.east = step.east, .south = 0});
            const Index south = grid.beside(square, {.east = 0, .south = step.south});
            if (to[east] != south && to[south] != east) {
                continue;
            }
            const Index other = to[east] == south ? east : south;
            if (level[below] <= level[other] && !reaches(to, below, other)) {
                to[other] = below;
            } else {
                to[square] = to[other];
            }
        }
    }
}

} // namespace

Flow route(const Grid& grid, std::span<const float> ground, std::span<const float> rain) {
    Flow flow;
    flow.sea = open_sea(grid, ground);
    flow.to = downhill(grid, ground, flow.sea);
    flow.order = upstream_order(flow.to);
    find_hollows(flow);

    std::vector<float> brim = {0.0F};
    flow.lake = {kSea};
    if (flow.bottoms.size() > 1) {
        const std::vector<Pass> passes = find_passes(grid, ground, flow.hollow);
        brim = spill(passes_used(passes, flow.hollow, flow.bottoms.size()), flow);
    }

    const std::size_t count = grid.count();
    flow.level.resize(count);
    flow.area.resize(count);
    for (std::size_t square = 0; square < count; ++square) {
        flow.level[square] = std::max(ground[square], brim[flow.hollow[square]]);
        flow.area[square] = grid.square() * grid.square() * rain[square];
    }
    uncross(grid, flow.level, flow.to);
    flow.order = upstream_order(flow.to);
    for (std::size_t next = count; next-- > 0;) {
        const Index square = flow.order[next];
        if (flow.to[square] != square) {
            flow.area[flow.to[square]] += flow.area[square];
        }
    }
    return flow;
}

} // namespace mapgen
