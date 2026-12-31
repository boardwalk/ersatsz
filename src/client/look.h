#pragma once

#include "record/value.h"
#include "world/position.h"

#include <cstdint>

// A player's camera at a tick, as a recording keeps it to show the same view again.
// It is not part of the simulation.
namespace client {

// A position rounded to 1/256 m, as an offset from the sector's corner.
struct Spot {
    world::Sector sector;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint16_t z = 0;

    bool operator==(const Spot&) const = default;
};
[[nodiscard]] Spot make_spot(const world::Position& position);
[[nodiscard]] world::Position get_position(const Spot& spot);

// A direction one metre long, in 1/10,000.
struct Direction {
    std::int16_t x = 0;
    std::int16_t y = 10000;
    std::int16_t z = 0;

    bool operator==(const Direction&) const = default;
};
[[nodiscard]] Direction make_direction(world::Vec3 direction);

// `extra_fov` is in 1/10,000 radians, and `behind_portal` is set if only the
// character has gone through.
struct Look {
    Spot eye;
    Spot aim;
    Direction up;
    std::int16_t extra_fov = 0;
    bool behind_portal = false;
    bool jumped = false;
    bool map_open = false;

    bool operator==(const Look&) const = default;
};

[[nodiscard]] world::Vec3 get_up(const Look& look);

// Encoded as a list of numbers, since a recording has one for every tick.
[[nodiscard]] record::Value encode(const Look& look);
[[nodiscard]] bool decode(const record::Value& value, Look& look);

} // namespace client
