#include "land/beds.h"

#include "chance/chance.h"
#include "land/map.h"

#include <algorithm>

namespace land {

namespace {

std::int64_t floor_div(std::int64_t value, std::int64_t by) {
    const std::int64_t whole = value / by;
    return (value % by != 0 && (value < 0) != (by < 0)) ? whole - 1 : whole;
}

// The smooth ground is taken for this much higher than it is, so that the
// ground with its beds is as often above the smooth ground as below it: half
// of what a hard bed is thick, on the whole.
std::int64_t lift(const BedStack& stack) {
    return (stack.least + stack.most) / 4;
}

// How high the hollow under a hard bed is: no more than a third of the soft
// rock there is sure to be under it.
std::int64_t hollow_under(const BedStack& stack, std::int64_t thick, Hollows hollows) {
    if (thick == 0) {
        return 0;
    }
    return std::min(std::clamp(thick / 4, hollows.least, hollows.most),
                    (stack.period - stack.most) / 3);
}

} // namespace

std::int64_t hard_bed(const BedStack& stack, std::uint64_t seed, std::int64_t period) {
    const std::uint64_t chances =
        chance::scramble((seed * 31) + stack.salt + (static_cast<std::uint64_t>(period) * 7919));
    if ((chances & 0xffU) >= stack.often) {
        return 0;
    }
    const auto chance = static_cast<std::int64_t>((chances >> 8U) & 0xffffU);
    return stack.least + (((stack.most - stack.least) * chance) / 65536);
}

bool hard_at(const BedStack& stack, std::uint64_t seed, std::int64_t height) {
    const std::int64_t period = floor_div(height, stack.period);
    const std::int64_t up = height - (period * stack.period);
    return up >= stack.period - hard_bed(stack, seed, period);
}

namespace {

// The ground of a period of a stack, `up` above the period's bottom in the
// smooth ground's measure, which may be below nothing or above the period.
//
// The top of the bed below is left nearly level: the ground climbs a tenth
// of the bed's thickness while the smooth ground climbs all of it and that
// tenth. From there it climbs evenly to the floor of the hollow under the
// bed above, where the smooth ground comes to the top of the period.
std::int64_t climbed(const BedStack& stack, std::uint64_t seed, std::int64_t period,
                     std::int64_t up, Hollows hollows) {
    // The hard bed just under this period, whose top is the bottom of it,
    // and the one at the top of it.
    const std::int64_t under = hard_bed(stack, seed, period - 1);
    const std::int64_t over = hard_bed(stack, seed, period);
    const std::int64_t shelf = under / 10;
    const std::int64_t shelf_ends = under + shelf;
    const std::int64_t foot = stack.period - over - hollow_under(stack, over, hollows);
    if (shelf_ends > 0 && up < shelf_ends) {
        return floor_div(shelf * up, shelf_ends);
    }
    return shelf + floor_div((up - shelf_ends) * (foot - shelf), stack.period - shelf_ends);
}

} // namespace

Stepped stepped(const BedStack& stack, std::uint64_t seed, std::int64_t smooth, Hollows hollows) {
    const std::int64_t lifted = smooth + lift(stack);
    Stepped found;
    found.period = floor_div(lifted, stack.period);
    const std::int64_t bottom = found.period * stack.period;
    const std::int64_t up = lifted - bottom;
    found.height = bottom + climbed(stack, seed, found.period, up, hollows);
    found.above_bottom = up;
    const std::int64_t under = hard_bed(stack, seed, found.period - 1);
    if (under > 0) {
        found.bedded = true;
        found.bed_bottom = bottom - under;
        found.bed_thick = under;
        found.above = up;
        found.hollow = hollow_under(stack, under, hollows);
    }
    return found;
}

std::int64_t stepped_in(const BedStack& stack, std::uint64_t seed, std::int64_t period,
                        std::int64_t smooth, Hollows hollows) {
    const std::int64_t bottom = period * stack.period;
    return bottom + climbed(stack, seed, period, smooth + lift(stack) - bottom, hollows);
}

Terrace terrace_at(const Bedding& beds, std::int64_t smooth) {
    const Stepped great = stepped(kGreatBeds, beds.seed, smooth, beds.hollows);
    return {
        .great = great.period,
        .small = beds.small ? floor_div(great.height + lift(kSmallBeds), kSmallBeds.period) : 0,
    };
}

std::int64_t terrace_ground(const Bedding& beds, Terrace terrace, std::int64_t smooth) {
    const std::int64_t great =
        stepped_in(kGreatBeds, beds.seed, terrace.great, smooth, beds.hollows);
    return beds.small ? stepped_in(kSmallBeds, beds.seed, terrace.small, great, beds.hollows)
                      : great;
}

namespace {

// The edge between the terrace the smooth ground is on at `at - 1` and the
// one it is on at `at`.
BedEdge edge_at(const Bedding& beds, std::int64_t at) {
    BedEdge edge{
        .at = at,
        .below = terrace_at(beds, at - 1),
        .above = terrace_at(beds, at),
    };
    edge.foot = terrace_ground(beds, edge.below, at);
    edge.lip = terrace_ground(beds, edge.above, at);
    edge.great = edge.above.great != edge.below.great;
    const BedStack& stack = edge.great ? kGreatBeds : kSmallBeds;
    const std::int64_t period = edge.great ? edge.below.great : edge.below.small;
    edge.chance =
        static_cast<std::uint32_t>(chance::scramble((beds.seed * 131) + (stack.salt * 17) +
                                                    (static_cast<std::uint64_t>(period) * 104729)) &
                                   0xffffU);
    if (edge.great) {
        // The bottom of the great bed, as the small beds leave it.
        const std::int64_t bottom = (edge.above.great * kGreatBeds.period) -
                                    hard_bed(kGreatBeds, beds.seed, edge.below.great);
        edge.roof =
            beds.small ? stepped(kSmallBeds, beds.seed, bottom, beds.hollows).height : bottom;
    } else {
        edge.roof = (edge.above.small * kSmallBeds.period) -
                    hard_bed(kSmallBeds, beds.seed, edge.below.small);
    }
    // A wall has its foot at the bottom and its top at the top, however the
    // numbers were rounded; and with no bed there is no wall.
    edge.lip = std::max(edge.lip, edge.foot);
    edge.roof = std::clamp(edge.roof, edge.foot, edge.lip);
    return edge;
}

} // namespace

std::vector<BedEdge> bed_edges(const Bedding& beds, std::int64_t from, std::int64_t to) {
    std::vector<BedEdge> edges;
    const Terrace last = terrace_at(beds, to);
    Terrace on = terrace_at(beds, from);
    std::int64_t under = from;
    while (on != last) {
        // The lowest the smooth ground is on another terrace than `on`:
        // going up it is on each terrace once, so a search by halves finds
        // it.
        std::int64_t over = to;
        while (over - under > 1) {
            const std::int64_t middle = under + ((over - under) / 2);
            (terrace_at(beds, middle) == on ? under : over) = middle;
        }
        edges.push_back(edge_at(beds, over));
        on = edges.back().above;
        under = over;
    }
    return edges;
}

BedEdge edge_under(const Bedding& beds, std::int64_t smooth) {
    const Terrace on = terrace_at(beds, smooth);
    // Somewhere below the terrace, found by going down twice as far each
    // time.
    std::int64_t down = 64 * kBedMetre;
    while (terrace_at(beds, smooth - down) == on) {
        down *= 2;
    }
    std::int64_t under = smooth - down;
    std::int64_t over = smooth;
    while (over - under > 1) {
        const std::int64_t middle = under + ((over - under) / 2);
        (terrace_at(beds, middle) == on ? over : under) = middle;
    }
    return edge_at(beds, over);
}

BedEdge edge_over(const Bedding& beds, std::int64_t smooth) {
    const Terrace on = terrace_at(beds, smooth);
    std::int64_t up = 64 * kBedMetre;
    while (terrace_at(beds, smooth + up) == on) {
        up *= 2;
    }
    std::int64_t under = smooth;
    std::int64_t over = smooth + up;
    while (over - under > 1) {
        const std::int64_t middle = under + ((over - under) / 2);
        (terrace_at(beds, middle) == on ? under : over) = middle;
    }
    return edge_at(beds, over);
}

} // namespace land
