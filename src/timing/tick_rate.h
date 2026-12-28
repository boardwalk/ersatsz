#pragma once

#include "record/fields.h"
#include "timing/timing.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <compare>
#include <cstdint>
#include <format>

namespace timing {

// The number of a tick of a simulation, counted from the start of its world. It names a
// step, whatever the tick rate is.
struct Tick {
    std::uint64_t value = 0;

    constexpr auto operator<=>(const Tick&) const = default;
    // The tick that many after this one.
    constexpr Tick operator+(std::uint64_t count) const {
        return {value + count};
    }
    // The count of ticks since an earlier one.
    constexpr std::uint64_t operator-(Tick earlier) const {
        return value - earlier.value;
    }
};

// Saved and sent as its number.
[[nodiscard]] inline record::Value encode(Tick tick) {
    return record::make_value(tick.value);
}

[[nodiscard]] inline bool decode(const record::Value& value, Tick& tick) {
    return record::read_value(value, tick.value);
}

// The ticks of a simulation in a second. Each world has its own, which can
// change while it runs. Keep times in seconds, and convert them here.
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

// Written as its number.
template <> struct std::formatter<timing::Tick> : std::formatter<std::uint64_t> {
    auto format(timing::Tick tick, std::format_context& context) const {
        return std::formatter<std::uint64_t>::format(tick.value, context);
    }
};
