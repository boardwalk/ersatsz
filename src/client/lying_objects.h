#pragma once

#include "client/looks.h"
#include "sim/sim.h"
#include "timing/tick_rate.h"
#include "world/position.h"

#include <map>

namespace client {

// Is it too far for one tick, as through a portal?
[[nodiscard]] bool is_jump(const world::Position& previous, const world::Position& latest,
                           timing::TickRate tick_rate);

// Turns the shorter way round.
[[nodiscard]] world::Orientation interpolate_orientation(world::Orientation previous,
                                                         world::Orientation latest,
                                                         float tick_fraction);

// Goes in a straight line between two ticks, unless it jumped.
[[nodiscard]] world::Position interpolate_position(const world::Position& previous,
                                                   const world::Position& latest,
                                                   float tick_fraction, timing::TickRate tick_rate);

// The objects without a body that lie in the world, or fly through it. They are
// drawn between the last two ticks, as characters are.
class LyingObjects {
public:
    struct Object {
        Placed previous;
        Placed latest;
        // As drawn this frame and the last.
        Placed drawn;
        Placed previously_drawn;
    };

    // Call after every tick, once `looks` knows it.
    void update_tick(const sim::Simulation& simulation, const Looks& looks);

    // Call once a frame.
    void update_frame(float tick_fraction, timing::TickRate tick_rate);

    [[nodiscard]] const std::map<sim::ObjectId, Object>& get_all() const {
        return objects_;
    }

private:
    std::map<sim::ObjectId, Object> objects_;
};

} // namespace client
