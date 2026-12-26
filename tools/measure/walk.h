#pragma once

#include "map.h"
#include "routes.h"
#include "world/level.h"

#include <cstddef>

namespace measure {

struct Walked {
    bool arrived = false;
    double seconds = 0.0;
    // The move that it was on at the end.
    std::size_t move = 0;
    world::Vec3 feet; // in cells from the envelope's lowest corner
};

// Follows a route in the real simulation, without baddies, and makes each move as the
// map says. If it does not arrive, the map or the route is wrong.
[[nodiscard]] Walked walk_route(const world::Level& level, const Map& map, const Route& route);

} // namespace measure
