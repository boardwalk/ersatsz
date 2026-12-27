#pragma once

#include "timing/tick_rate.h"

#include <cstdint>

namespace sim {

// Gives the world time of each tick. `tick` had the world time `time`, in seconds, and the
// tick rate has been the same since. So a change of the rate does not move the time.
struct WorldClock {
    timing::TickRate tick_rate;
    std::uint64_t tick = 0;
    double time = 0.0;

    [[nodiscard]] double get_time(std::uint64_t at) const {
        return time + tick_rate.convert_to_seconds(at - tick);
    }
};

} // namespace sim
