#pragma once

#include "world/position.h"

// The body of a character or walking object, as the rules that move it see it.
// Positions are measured from the origin of its partition.
namespace sim {

class Body {
public:
    Body() = default;
    virtual ~Body() = default;
    Body(const Body&) = delete;
    Body& operator=(const Body&) = delete;
    Body(Body&&) = delete;
    Body& operator=(Body&&) = delete;

    // The position of its feet.
    [[nodiscard]] virtual world::Vec3 get_position() const = 0;
    // Goes through anything.
    virtual void set_position(world::Vec3 position) = 0;

    // As last set: moving does not change it.
    [[nodiscard]] virtual world::Vec3 get_velocity() const = 0;
    virtual void set_velocity(world::Vec3 velocity) = 0;

    [[nodiscard]] virtual bool is_on_ground() const = 0;
    // Straight up in the air, and on ground too steep to stand on.
    [[nodiscard]] virtual world::Vec3 get_ground_normal() const = 0;

    // Moves for one tick, stopped by anything solid. Leaves the velocity at
    // the one given.
    virtual void move(world::Vec3 velocity, float gravity, float step_up) = 0;

    // Drops it onto ground up to `max_drop` below.
    virtual void stick_to_ground(float max_drop) = 0;

    [[nodiscard]] virtual bool has_ground_below(world::Vec3 from, float reach) const = 0;
};

} // namespace sim
