#pragma once

#include "sim/sim.h"
#include "timing/timing.h"

#include <algorithm>
#include <cstdint>

// World time is the simulation's tick, which goes on while a world is closed.
// See docs/simulation.md.
namespace game {

struct SavedTime {
    std::uint64_t tick = 0;
    std::int64_t saved_at = 0; // in calendar seconds
};

template <typename Fields> void describe(Fields& fields, SavedTime& time) {
    fields("tick", time.tick);
    fields("saved_at", time.saved_at);
}

[[nodiscard]] inline SavedTime make_saved_time(std::uint64_t tick) {
    return {.tick = tick, .saved_at = timing::get_calendar_seconds()};
}

// Adds the time that has passed since it was saved.
[[nodiscard]] inline std::uint64_t get_tick_now(const SavedTime& time) {
    const std::int64_t passed =
        std::max(timing::get_calendar_seconds() - time.saved_at, std::int64_t{0});
    return time.tick + (static_cast<std::uint64_t>(passed) * sim::kTicksPerSecond);
}

} // namespace game
