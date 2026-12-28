#pragma once

#include "timing/timing.h"

#include <algorithm>
#include <cstdint>

// World time goes on while a world is closed. See docs/simulation.md.
namespace game {

// Saved in seconds, because the world may have another tick rate the next time.
struct SavedTime {
    double seconds = 0.0;      // world time
    std::int64_t saved_at = 0; // in calendar seconds
};

template <typename Fields> void describe(Fields& fields, SavedTime& time) {
    fields("seconds", time.seconds);
    fields("saved_at", time.saved_at);
}

[[nodiscard]] inline SavedTime make_saved_time(double seconds) {
    return {.seconds = seconds, .saved_at = timing::get_calendar_seconds()};
}

// Adds the time that has passed since it was saved.
[[nodiscard]] inline double get_time_now(const SavedTime& time) {
    const std::int64_t passed =
        std::max(timing::get_calendar_seconds() - time.saved_at, std::int64_t{0});
    return time.seconds + static_cast<double>(passed);
}

} // namespace game
