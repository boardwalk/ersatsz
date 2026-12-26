#include "choices.h"

#include "abilities.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace measure {

namespace {

// Two routes are apart while it takes longer than this to get to the other.
constexpr float kApart = 0.5F; // seconds
// Such a stretch only counts if it lasts this long, and is this far away somewhere.
constexpr double kLongStretch = 5.0; // seconds
constexpr float kFarAway = 2.0F;     // seconds
// The distance between the places that are blocked, one at a time.
constexpr double kBlockEvery = 2.0; // seconds

bool is_better(const Traits& a, const Traits& b) {
    return a.seconds < b.seconds || a.baddies < b.baddies || a.chests > b.chests ||
           a.hardest_jump > b.hardest_jump || a.worst_miss < b.worst_miss ||
           a.deadly_jumps < b.deadly_jumps;
}

} // namespace

std::vector<std::int32_t> find_spaces(const Map& map, const Route& route) {
    std::vector<std::int32_t> spaces;
    for (const SpotIndex spot : route.spots) {
        const std::int32_t space = map.spots.at(spot).space;
        if (space >= 0 && !std::ranges::contains(spaces, space)) {
            spaces.push_back(space);
        }
    }
    return spaces;
}

Choices::Choices(const Map& map) : map_(map), back_(map), to_exit_(back_.measure_to_exit()) {}

Explored Choices::find_reachable() const {
    return measure::find_reachable(map_, back_);
}

// Lands on the highest spot below the way of the jump that leaves the player worst
// off.
float Choices::measure_miss(const Route& route, std::size_t step) const {
    const Spot& from = map_.spots.at(route.spots.at(step));
    const Spot& to = map_.spots.at(route.spots.at(step + 1));
    const Marks marks = route.marks.at(step);
    const float before = to_exit_.at(back_.get_state(route.spots.at(step), marks));
    const float edge = std::min(from.height, to.height) - 1.5F;
    const std::int32_t length = std::max(std::abs(to.x - from.x), std::abs(to.z - from.z));
    float worst = 0.0F;
    for (std::int32_t part = 1; part < length; ++part) {
        std::optional<SpotIndex> landing;
        for (const SpotIndex spot : map_.get_spots_at(from.x + ((to.x - from.x) * part / length),
                                                      from.z + ((to.z - from.z) * part / length))) {
            if (map_.spots.at(spot).height < edge) {
                landing = spot;
            }
        }
        if (landing) {
            worst = std::max(worst, to_exit_.at(back_.get_state(*landing, marks)) - before);
        }
    }
    return worst;
}

Traits Choices::get_traits(const Route& route) const {
    Traits traits = {
        .seconds = route.seconds,
        .baddies = std::popcount(route.met),
        .chests = std::popcount(route.chests),
        .hardest_jump = static_cast<float>(kEasyTicks),
        .worst_miss = 0.0F,
        .deadly_jumps = static_cast<int>(std::ranges::count_if(route.moves, &Move::is_deadly)),
    };
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        const float window = route.moves.at(step).window;
        if (window > 0.0F) {
            traits.hardest_jump = std::min(traits.hardest_jump, window);
            traits.worst_miss = std::max(traits.worst_miss, measure_miss(route, step));
        }
    }
    return traits;
}

double Choices::measure_apart(const Route& route, const Route& other) const {
    const std::vector<float> to_other = back_.measure_open(other.spots);
    double apart = 0.0;
    double stretch = 0.0;
    float furthest = 0.0F;
    const auto finish_stretch = [&] {
        apart += furthest > kFarAway && stretch > kLongStretch ? stretch : 0.0;
        stretch = 0.0;
        furthest = 0.0F;
    };
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        const float away = to_other.at(route.spots.at(step + 1));
        if (away <= kApart) {
            finish_stretch();
        } else {
            stretch += double{route.moves.at(step).seconds};
            furthest = std::max(furthest, away);
        }
    }
    finish_stretch();
    return route.seconds > 0.0 ? apart / route.seconds : 0.0;
}

std::vector<OtherWay> Choices::find_other_ways(const Route& route) const {
    std::vector<OtherWay> ways;
    double since_block = 0.0;
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        since_block += double{route.moves.at(step).seconds};
        if (since_block < kBlockEvery) {
            continue;
        }
        since_block = 0.0;
        std::optional<Route> other = find_route(map_, {.blocked = route.spots.at(step + 1)});
        const auto is_new = [&](const Route& known) { return measure_apart(*other, known) > 0.0; };
        if (other && is_new(route) && std::ranges::all_of(ways, is_new, &OtherWay::route)) {
            const Traits traits = get_traits(*other);
            ways.push_back({.route = std::move(*other), .traits = traits});
        }
    }
    const Traits usual = get_traits(route);
    for (OtherWay& way : ways) {
        way.is_real =
            is_better(way.traits, usual) && std::ranges::all_of(ways, [&](const OtherWay& each) {
                return &each == &way || is_better(way.traits, each.traits);
            });
    }
    return ways;
}

} // namespace measure
