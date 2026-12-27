#pragma once

#include "timing/timing.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace timing {

// The ticks of a simulation in a second. A host chooses it at startup, and its
// followers use the same one. Keep times in seconds, and convert them here.
class TickRate {
public:
    static constexpr std::uint32_t kLowest = 15;
    static constexpr std::uint32_t kHighest = 120;
    static constexpr std::uint32_t kDefault = 60;

    constexpr TickRate() = default;
    // Uses the nearest rate that is allowed, because hosts send this number.
    constexpr explicit TickRate(std::uint32_t per_second)
        : per_second_(std::clamp(per_second, kLowest, kHighest)) {}

    [[nodiscard]] constexpr std::uint32_t get_per_second() const {
        return per_second_;
    }

    // Of one tick, in seconds.
    [[nodiscard]] constexpr double get_seconds() const {
        return 1.0 / static_cast<double>(per_second_);
    }
    [[nodiscard]] constexpr Duration get_length() const {
        return Duration(std::chrono::seconds(1)) / per_second_;
    }

    [[nodiscard]] constexpr double convert_to_seconds(std::uint64_t ticks) const {
        return static_cast<double>(ticks) / static_cast<double>(per_second_);
    }
    // Returns the nearest whole number.
    [[nodiscard]] std::uint64_t convert_to_ticks(double seconds) const {
        return static_cast<std::uint64_t>(std::llround(seconds * static_cast<double>(per_second_)));
    }

    bool operator==(const TickRate&) const = default;

private:
    std::uint32_t per_second_ = kDefault;
};

} // namespace timing
