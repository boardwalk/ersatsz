#pragma once

#include "sim/object.h"
#include "sim/sim.h"
#include "world/position.h"

#include <map>

namespace client {

class Looks;

// Goes in a straight line between two ticks, unless it jumped.
[[nodiscard]] world::Position interpolate_position(const world::Position& previous,
                                                   const world::Position& latest,
                                                   float tick_fraction);

// The objects without a body that lie in the world, or fly through it. They are
// drawn between the last two ticks, as characters are.
class LyingObjects {
public:
    struct Object {
        world::Position previous;
        world::Position latest;
        // As drawn this frame and the last.
        world::Position drawn;
        world::Position previously_drawn;
    };

    // Call after every tick, once `looks` knows it.
    void update_tick(const sim::Simulation& simulation, const Looks& looks);

    // Call once a frame.
    void update_frame(float tick_fraction);

    [[nodiscard]] const std::map<sim::ObjectId, Object>& get_all() const {
        return objects_;
    }

private:
    std::map<sim::ObjectId, Object> objects_;
};

} // namespace client
