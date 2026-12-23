#include "game/simulation_types.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

constexpr float kSteps = 65536.0F / static_cast<float>(world::kSectorSize);

std::uint16_t convert_to_steps(float metres) {
    return static_cast<std::uint16_t>(std::clamp(std::floor(metres * kSteps), 0.0F, 65535.0F));
}

// The middle of the step, to halve the largest error.
float convert_to_metres(std::uint16_t steps) {
    return (static_cast<float>(steps) + 0.5F) / kSteps;
}

} // namespace

PartId get_part(const Simulation& simulation, Entity entity) {
    const world::Sector sector = world::normalize(simulation.get_character(entity).feet).sector;
    return {sector.x, 0, sector.z};
}

Spot make_spot(const world::Position& position) {
    // `position` may be measured from another sector.
    const world::Position within = world::add_offset(position, {});
    return {
        .sector = within.sector,
        .x = convert_to_steps(within.offset.x),
        .y = convert_to_steps(within.offset.y),
        .z = convert_to_steps(within.offset.z),
    };
}

world::Position get_position(const Spot& spot) {
    return {
        .sector = spot.sector,
        .offset = {convert_to_metres(spot.x), convert_to_metres(spot.y), convert_to_metres(spot.z)},
    };
}

} // namespace game
