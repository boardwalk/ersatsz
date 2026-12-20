#include "game/carried.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

// How many of a spot's steps there are to a metre.
constexpr float kSteps = 65536.0F / static_cast<float>(world::kSectorSize);

std::uint16_t steps_of(float metres) {
    return static_cast<std::uint16_t>(std::clamp(std::floor(metres * kSteps), 0.0F, 65535.0F));
}

// The middle of a step, so that a spot is no further off than half of one.
float metres_of(std::uint16_t steps) {
    return (static_cast<float>(steps) + 0.5F) / kSteps;
}

} // namespace

Where where(const Simulation& simulation, Entity entity) {
    const world::Sector sector = world::normalized(simulation.character(entity).feet).sector;
    return {sector.x, 0, sector.z};
}

Spot spot_of(const world::Position& position) {
    // Measured from its own sector, whatever sector it was given by.
    const world::Position within = world::moved(position, {});
    return {
        .sector = within.sector,
        .x = steps_of(within.offset.x),
        .y = steps_of(within.offset.y),
        .z = steps_of(within.offset.z),
    };
}

world::Position position_of(const Spot& spot) {
    return {
        .sector = spot.sector,
        .offset = {metres_of(spot.x), metres_of(spot.y), metres_of(spot.z)},
    };
}

} // namespace game
