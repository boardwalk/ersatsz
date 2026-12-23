#include "land/beds.h"

#include "chance/chance.h"
#include "land/map.h"

#include <algorithm>

namespace land {

namespace {

std::int64_t divide_down(std::int64_t value, std::int64_t by) {
    const std::int64_t whole = value / by;
    return (value % by != 0 && (value < 0) != (by < 0)) ? whole - 1 : whole;
}

// Raises the smooth ground so that the bedded ground is as often above it as
// below.
std::int64_t get_lift(const BedStack& stack) {
    return (stack.min_thickness + stack.max_thickness) / 4;
}

std::int64_t get_hollow_height(const BedStack& stack, std::int64_t thickness, Hollows hollows) {
    if (thickness == 0) {
        return 0;
    }
    return std::min(std::clamp(thickness / 4, hollows.min_height, hollows.max_height),
                    // At most a third of the soft rock that is sure to be
                    // there.
                    (stack.period - stack.max_thickness) / 3);
}

} // namespace

std::int64_t get_bed_thickness(const BedStack& stack, std::uint64_t seed, std::int64_t period) {
    const std::uint64_t chances =
        chance::scramble((seed * 31) + stack.salt + (static_cast<std::uint64_t>(period) * 7919));
    if ((chances & 0xffU) >= stack.frequency) {
        return 0;
    }
    const auto chance = static_cast<std::int64_t>((chances >> 8U) & 0xffffU);
    return stack.min_thickness + (((stack.max_thickness - stack.min_thickness) * chance) / 65536);
}

bool is_hard_rock(const BedStack& stack, std::uint64_t seed, std::int64_t height) {
    const std::int64_t period = divide_down(height, stack.period);
    const std::int64_t height_in_period = height - (period * stack.period);
    return height_in_period >= stack.period - get_bed_thickness(stack, seed, period);
}

namespace {

// Climbs a tenth of the lower bed's thickness over its nearly level top, then
// evenly to the floor of the hollow under the bed above.
std::int64_t compute_climb(const BedStack& stack, std::uint64_t seed, std::int64_t period,
                           std::int64_t height_in_period, Hollows hollows) {
    const std::int64_t bed_below = get_bed_thickness(stack, seed, period - 1);
    const std::int64_t bed_above = get_bed_thickness(stack, seed, period);
    const std::int64_t shelf = bed_below / 10;
    const std::int64_t shelf_ends = bed_below + shelf;
    const std::int64_t foot =
        stack.period - bed_above - get_hollow_height(stack, bed_above, hollows);
    if (shelf_ends > 0 && height_in_period < shelf_ends) {
        return divide_down(shelf * height_in_period, shelf_ends);
    }
    return shelf +
           divide_down((height_in_period - shelf_ends) * (foot - shelf), stack.period - shelf_ends);
}

} // namespace

BeddedGround compute_bedded_ground(const BedStack& stack, std::uint64_t seed, std::int64_t smooth,
                                   Hollows hollows) {
    const std::int64_t lifted_height = smooth + get_lift(stack);
    BeddedGround found;
    found.period = divide_down(lifted_height, stack.period);
    const std::int64_t bottom = found.period * stack.period;
    const std::int64_t height_in_period = lifted_height - bottom;
    found.height = bottom + compute_climb(stack, seed, found.period, height_in_period, hollows);
    found.above_bottom = height_in_period;
    const std::int64_t bed_below = get_bed_thickness(stack, seed, found.period - 1);
    if (bed_below > 0) {
        found.has_bed = true;
        found.bed_bottom = bottom - bed_below;
        found.bed_thickness = bed_below;
        found.above_bed = height_in_period;
        found.hollow_height = get_hollow_height(stack, bed_below, hollows);
    }
    return found;
}

std::int64_t compute_bedded_height(const BedStack& stack, std::uint64_t seed, std::int64_t period,
                                   std::int64_t smooth, Hollows hollows) {
    const std::int64_t bottom = period * stack.period;
    return bottom + compute_climb(stack, seed, period, smooth + get_lift(stack) - bottom, hollows);
}

Terrace find_terrace(const Bedding& beds, std::int64_t smooth) {
    const BeddedGround great = compute_bedded_ground(kGreatBeds, beds.seed, smooth, beds.hollows);
    return {
        .great = great.period,
        .small = beds.has_small_beds
                     ? divide_down(great.height + get_lift(kSmallBeds), kSmallBeds.period)
                     : 0,
    };
}

std::int64_t get_terrace_height(const Bedding& beds, Terrace terrace, std::int64_t smooth) {
    const std::int64_t great =
        compute_bedded_height(kGreatBeds, beds.seed, terrace.great, smooth, beds.hollows);
    return beds.has_small_beds
               ? compute_bedded_height(kSmallBeds, beds.seed, terrace.small, great, beds.hollows)
               : great;
}

namespace {

// `height` is the lowest smooth ground on the upper terrace.
BedEdge make_edge(const Bedding& beds, std::int64_t at) {
    BedEdge edge{
        .height = at,
        .below = find_terrace(beds, at - 1),
        .above = find_terrace(beds, at),
    };
    edge.foot = get_terrace_height(beds, edge.below, at);
    edge.top = get_terrace_height(beds, edge.above, at);
    edge.is_great = edge.above.great != edge.below.great;
    const BedStack& stack = edge.is_great ? kGreatBeds : kSmallBeds;
    const std::int64_t period = edge.is_great ? edge.below.great : edge.below.small;
    edge.chance =
        static_cast<std::uint32_t>(chance::scramble((beds.seed * 131) + (stack.salt * 17) +
                                                    (static_cast<std::uint64_t>(period) * 104729)) &
                                   0xffffU);
    if (edge.is_great) {
        const std::int64_t bottom = (edge.above.great * kGreatBeds.period) -
                                    get_bed_thickness(kGreatBeds, beds.seed, edge.below.great);
        edge.roof = beds.has_small_beds
                        ? compute_bedded_ground(kSmallBeds, beds.seed, bottom, beds.hollows).height
                        : bottom;
    } else {
        edge.roof = (edge.above.small * kSmallBeds.period) -
                    get_bed_thickness(kSmallBeds, beds.seed, edge.below.small);
    }
    // Rounding must not turn a wall upside down.
    edge.top = std::max(edge.top, edge.foot);
    edge.roof = std::clamp(edge.roof, edge.foot, edge.top);
    return edge;
}

} // namespace

std::vector<BedEdge> find_bed_edges(const Bedding& beds, std::int64_t from, std::int64_t to) {
    std::vector<BedEdge> edges;
    const Terrace last_terrace = find_terrace(beds, to);
    Terrace terrace = find_terrace(beds, from);
    std::int64_t below = from;
    while (terrace != last_terrace) {
        std::int64_t above = to;
        while (above - below > 1) {
            const std::int64_t middle = below + ((above - below) / 2);
            (find_terrace(beds, middle) == terrace ? below : above) = middle;
        }
        edges.push_back(make_edge(beds, above));
        terrace = edges.back().above;
        below = above;
    }
    return edges;
}

BedEdge find_edge_below(const Bedding& beds, std::int64_t smooth) {
    const Terrace terrace = find_terrace(beds, smooth);
    std::int64_t distance = 64 * kBedMetre;
    while (find_terrace(beds, smooth - distance) == terrace) {
        distance *= 2;
    }
    std::int64_t below = smooth - distance;
    std::int64_t above = smooth;
    while (above - below > 1) {
        const std::int64_t middle = below + ((above - below) / 2);
        (find_terrace(beds, middle) == terrace ? above : below) = middle;
    }
    return make_edge(beds, above);
}

BedEdge find_edge_above(const Bedding& beds, std::int64_t smooth) {
    const Terrace terrace = find_terrace(beds, smooth);
    std::int64_t distance = 64 * kBedMetre;
    while (find_terrace(beds, smooth + distance) == terrace) {
        distance *= 2;
    }
    std::int64_t below = smooth;
    std::int64_t above = smooth + distance;
    while (above - below > 1) {
        const std::int64_t middle = below + ((above - below) / 2);
        (find_terrace(beds, middle) == terrace ? below : above) = middle;
    }
    return make_edge(beds, above);
}

} // namespace land
