#pragma once

#include "world/position.h"

namespace sim {

// What an object that moves about has of the physics engine, as the rule that
// moves it is given it: where it is and how fast it goes, what it stands
// on, and being moved against whatever is solid round it. The rule needs
// nothing more of the engine than this, and nothing of how the simulation
// is kept in partitions.
//
// Places are measured from the origin of the partition the object is in,
// which a rule has no need to know: it only ever moves from where it is.
class Body {
public:
    Body() = default;
    virtual ~Body() = default;
    Body(const Body&) = delete;
    Body& operator=(const Body&) = delete;
    Body(Body&&) = delete;
    Body& operator=(Body&&) = delete;

    // Where its feet are, and putting them somewhere, through anything.
    [[nodiscard]] virtual world::Vec3 at() const = 0;
    virtual void put(world::Vec3 at) = 0;

    // How fast it is going, as it was last said to be: moving it does not
    // change that.
    [[nodiscard]] virtual world::Vec3 velocity() const = 0;
    virtual void go(world::Vec3 velocity) = 0;

    // Whether it is standing on something; and the way up of the ground it
    // walks on, which is straight up in the air and on ground too steep to
    // stand on.
    [[nodiscard]] virtual bool on_ground() const = 0;
    [[nodiscard]] virtual world::Vec3 ground_up() const = 0;

    // Moves it for a tick at a speed, against whatever is solid, pulled
    // down as hard as `gravity` where it leaves the ground, and stepping up
    // ledges no higher than `step_up`. It is left going at that speed.
    virtual void move(world::Vec3 velocity, float gravity, float step_up) = 0;

    // Puts it down on ground that is no more than `by` below it.
    virtual void stick_down(float by) = 0;

    // Whether there is ground within `reach` straight below a point.
    [[nodiscard]] virtual bool ground_below(world::Vec3 from, float reach) const = 0;
};

} // namespace sim
