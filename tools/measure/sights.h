#pragma once

#include "map.h"
#include "routes.h"

// Measures how much of a dungeon can be seen from inside it.
namespace measure {

struct Sights {
    // The share of what is on other storeys that a player sees from a place, on average.
    double other_storeys = 0.0;
    // The share of a route's time that passes before the exit's room is first in sight.
    double before_goal = 1.0;
};

[[nodiscard]] Sights measure_sights(const Map& map, const Route& route);

} // namespace measure
