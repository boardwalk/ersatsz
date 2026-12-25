#pragma once

#include <chrono>
#include <cstdint>

// The only code that reads the clock, which `build.py lint` enforces. Use
// Stopwatch for how long something takes, and Deadline for a time limit. The
// frame loop reads the time once per frame, and passes it on as `now`.
namespace timing {

using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
using Duration = Clock::duration;

// Only for the files that `build.py lint` lists.
[[nodiscard]] inline Time get_time() noexcept {
    return Clock::now();
}

// Seconds since 1970 by the computer's calendar, which somebody can change. Only
// for time that passes while the program does not run.
[[nodiscard]] inline std::int64_t get_calendar_seconds() {
    return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())
        .time_since_epoch()
        .count();
}

[[nodiscard]] constexpr double convert_to_seconds(Duration duration) {
    return std::chrono::duration<double>(duration).count();
}

[[nodiscard]] constexpr double convert_to_milliseconds(Duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

class Stopwatch {
public:
    [[nodiscard]] Duration get_elapsed() const noexcept {
        return get_time() - start_;
    }

private:
    Time start_ = get_time();
};

class Deadline {
public:
    // Has already passed.
    Deadline() = default;
    explicit Deadline(Duration left) noexcept : at_(get_time() + left) {}

    [[nodiscard]] bool has_passed() const noexcept {
        return get_time() >= at_;
    }

private:
    Time at_;
};

} // namespace timing
