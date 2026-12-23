#include "flow.h"

#include "rows.h"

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

// Low ground is sea if it is at least a two-hundredth of the world in one
// piece, or else the largest piece.
std::vector<std::uint8_t> find_open_sea(const Grid& grid, std::span<const float> ground) {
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
                const Index beside = grid.get_neighbour(square, step);
                if (ground[beside] <= 0 && water[beside] == kUnseen) {
                    water[beside] = body;
                    edge.push_back(beside);
                }
            }
        }
        sizes.push_back(size);
    }
    if (sizes.empty()) {
        throw std::invalid_argument("a world needs a sea for its water to flow into");
    }
    const std::size_t least = std::min(grid.count() / 200, *std::ranges::max_element(sizes));
    std::vector<std::uint8_t> sea(grid.count());
    for (std::size_t square = 0; square < grid.count(); ++square) {
        sea[square] = water[square] != kUnseen && sizes[water[square]] >= least ? 1 : 0;
    }
    return sea;
}

// Picks at random between the two neighbours nearest to the way down, or all
// rivers on a slope would run in parallel.
Index find_next_square(const Grid& grid, std::span<const float> ground, Index square) {
    constexpr float kDiagonal = std::numbers::sqrt2_v<float>;
    std::array<float, 8> slopes{};
    std::array<Index, 8> round{};
    std::size_t steepest = 0;
    for (std::size_t way = 0; way < 8; ++way) {
        round.at(way) = grid.get_neighbour(square, kRound.at(way));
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
    // The ground between the two neighbours is a flat triangle, and `turn` is
    // its direction: 0 is straight and 1 is the diagonal.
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
    return grid.choose_fraction(square, 0) < turn ? round.at(diagonal) : round.at(straight);
}

std::vector<Index> find_next_squares(const Grid& grid, std::span<const float> ground,
                                     std::span<const std::uint8_t> sea) {
    std::vector<Index> to(grid.count());
    run_for_squares(grid, [&](Index square) {
        to[square] = sea[square] != 0 ? square : find_next_square(grid, ground, square);
    });
    return to;
}

// Puts each square after the one its water goes to.
std::vector<Index> sort_upstream(std::span<const Index> to) {
    const std::size_t count = to.size();
    // The squares that drain into each square, in one array.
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
        throw std::logic_error("the water flows in a circle");
    }
    return order;
}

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

// Two neighbouring squares that drain into different hollows.
struct Pass {
    // The water level that gets across.
    float height = 0;
    // The height of the lower square.
    float low = 0;
    Index one = 0;
    Index other = 0;

    // Lowest first, and then the one that goes down furthest.
    friend auto operator<=>(const Pass&, const Pass&) = default;
};

std::vector<Pass> find_passes(const Grid& grid, std::span<const float> ground,
                              std::span<const Index> hollow) {
    std::vector<Pass> passes;
    for (Index square = 0; square < hollow.size(); ++square) {
        for (std::size_t step = 0; step < 4; ++step) {
            const Index neighbour = grid.get_neighbour(square, kRound.at(step));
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

// A union-find of hollows.
struct HollowGroups {
    std::vector<Index> leader;

    explicit HollowGroups(std::size_t count) : leader(count) {
        std::iota(leader.begin(), leader.end(), Index{0});
    }
    Index find_leader(Index hollow) {
        while (leader[hollow] != hollow) {
            leader[hollow] = leader[leader[hollow]];
            hollow = leader[hollow];
        }
        return hollow;
    }
    bool join(Index a, Index b) {
        a = find_leader(a);
        b = find_leader(b);
        if (a == b) {
            return false;
        }
        leader[std::max(a, b)] = std::min(a, b);
        return true;
    }
};

// Picks the lowest passes that connect every hollow to the sea, as a minimum
// spanning tree.
std::vector<Pass> choose_passes(std::span<const Pass> passes, std::span<const Index> hollow,
                                std::size_t hollows) {
    HollowGroups joined(hollows);
    std::vector<Pass> used;
    used.reserve(hollows - 1);
    for (const Pass& pass : passes) {
        if (joined.join(hollow[pass.one], hollow[pass.other])) {
            used.push_back(pass);
        }
    }
    if (used.size() != hollows - 1) {
        throw std::logic_error("a hollow has no outflow");
    }
    return used;
}

// Turns the path from the way out to the bottom around, so that it leads out to
// `outside`.
void reverse_path(std::span<Index> to, Index way_out, Index outside) {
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

// Works from the sea inwards, and gives each hollow its way out. Returns the
// water level of each hollow.
std::vector<float> fill_hollows(std::span<const Pass> used, Flow& flow) {
    const std::size_t hollows = flow.bottoms.size();
    // The passes of each hollow, in one array.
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
            reverse_path(flow.to, far_side, near_side);
            reached.push_back(far_hollow);
        }
    }
    return brim;
}

bool can_reach(std::span<const Index> to, Index from, Index target) {
    while (from != target && to[from] != from) {
        from = to[from];
    }
    return from == target;
}

// Two streams can cross diagonally between four squares, which water does not
// do. One of them is sent into the other.
void remove_crossings(const Grid& grid, std::span<const float> level, std::span<Index> to) {
    for (Index square = 0; square < to.size(); ++square) {
        for (std::size_t corner = 1; corner < kRound.size(); corner += 2) {
            const Step step = kRound.at(corner);
            const Index below = grid.get_neighbour(square, step);
            if (to[square] != below || below == square) {
                continue;
            }
            const Index east = grid.get_neighbour(square, {.east = step.east, .south = 0});
            const Index south = grid.get_neighbour(square, {.east = 0, .south = step.south});
            if (to[east] != south && to[south] != east) {
                continue;
            }
            const Index other = to[east] == south ? east : south;
            // Only if the water does not go up or in a ring. If it would, the
            // other stream is safe to move.
            if (level[below] <= level[other] && !can_reach(to, below, other)) {
                to[other] = below;
            } else {
                to[square] = to[other];
            }
        }
    }
}

} // namespace

Flow compute_flow(const Grid& grid, std::span<const float> ground, std::span<const float> rain) {
    Flow flow;
    flow.sea = find_open_sea(grid, ground);
    flow.to = find_next_squares(grid, ground, flow.sea);
    flow.order = sort_upstream(flow.to);
    find_hollows(flow);

    std::vector<float> brim = {0.0F};
    flow.lake = {kSea};
    if (flow.bottoms.size() > 1) {
        const std::vector<Pass> passes = find_passes(grid, ground, flow.hollow);
        brim = fill_hollows(choose_passes(passes, flow.hollow, flow.bottoms.size()), flow);
    }

    const std::size_t count = grid.count();
    flow.level.resize(count);
    flow.area.resize(count);
    for (std::size_t square = 0; square < count; ++square) {
        flow.level[square] = std::max(ground[square], brim[flow.hollow[square]]);
        flow.area[square] = grid.get_square_size() * grid.get_square_size() * rain[square];
    }
    remove_crossings(grid, flow.level, flow.to);
    flow.order = sort_upstream(flow.to);
    for (std::size_t next = count; next-- > 0;) {
        const Index square = flow.order[next];
        if (flow.to[square] != square) {
            flow.area[flow.to[square]] += flow.area[square];
        }
    }
    return flow;
}

} // namespace mapgen
