#include "sights.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace measure {

namespace {

constexpr float kEyes = 3.0F; // cells
// The places that are compared are this far apart.
constexpr std::int32_t kEvery = 6; // cells
constexpr std::int32_t kEveryInGoal = 2;
constexpr float kStorey = 7.0F; // cells

world::Vec3 get_eyes(const Spot& spot) {
    return {static_cast<float>(spot.x), spot.height + kEyes, static_cast<float>(spot.z)};
}

double measure_other_storeys(const Map& map) {
    std::vector<world::Vec3> places;
    for (const Spot& spot : map.spots) {
        if (spot.space >= 0 && spot.x % kEvery == 0 && spot.z % kEvery == 0) {
            places.push_back(get_eyes(spot));
        }
    }
    std::size_t pairs = 0;
    std::size_t seen = 0;
    for (std::size_t from = 0; from < places.size(); ++from) {
        for (std::size_t to = from + 1; to < places.size(); ++to) {
            if (std::abs(places.at(from).y - places.at(to).y) >= kStorey) {
                pairs += 1;
                seen += map.solids.can_see(places.at(from), places.at(to)) ? 1 : 0;
            }
        }
    }
    return pairs > 0 ? static_cast<double>(seen) / static_cast<double>(pairs) : 0.0;
}

// Counts seeing a door that leads into the room.
double measure_before_goal(const Map& map, const Route& route) {
    const std::int32_t goal = map.spots.at(route.spots.back()).space;
    std::vector<world::Vec3> places;
    for (const Spot& spot : map.spots) {
        if (spot.space == goal && spot.x % kEveryInGoal == 0 && spot.z % kEveryInGoal == 0) {
            places.push_back(get_eyes(spot));
        }
    }
    double before = 0.0;
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        const world::Vec3 eyes = get_eyes(map.spots.at(route.spots.at(step)));
        if (std::ranges::any_of(
                places, [&](world::Vec3 place) { return map.solids.can_see(eyes, place); })) {
            break;
        }
        before += double{route.moves.at(step).seconds};
    }
    return route.seconds > 0.0 ? before / route.seconds : 1.0;
}

} // namespace

Sights measure_sights(const Map& map, const Route& route) {
    return {
        .other_storeys = measure_other_storeys(map),
        .before_goal = measure_before_goal(map, route),
    };
}

} // namespace measure
