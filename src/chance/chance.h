// Random numbers that are the same on every machine for the same seed. Not for
// keys or secrets. The method is SplitMix64.
#pragma once

#include <cstdint>

namespace chance {

// 2^64 divided by the golden ratio.
inline constexpr std::uint64_t kStep = 0x9e3779b97f4a7c15ULL;

[[nodiscard]] constexpr std::uint64_t mix_bits(std::uint64_t value) {
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

[[nodiscard]] constexpr std::uint64_t scramble(std::uint64_t value) {
    return mix_bits(value + kStep);
}

// Hashes a cell of a lattice, for generating land.
[[nodiscard]] constexpr std::uint32_t hash_cell(std::uint32_t x, std::uint32_t z,
                                                std::uint32_t which) {
    std::uint32_t bits = (x * 0x9E3779B1U) ^ (z * 0x85EBCA77U) ^ (which * 0xC2B2AE3DU);
    bits ^= bits >> 15U;
    bits *= 0x2C1B3C6DU;
    bits ^= bits >> 12U;
    bits *= 0x297A2D39U;
    bits ^= bits >> 15U;
    return bits;
}

class Stream {
public:
    explicit constexpr Stream(std::uint64_t seed) : state_(seed) {}

    constexpr std::uint64_t get_next() {
        state_ += kStep;
        return mix_bits(state_);
    }

    // From 0 to count - 1.
    constexpr std::uint32_t choose_below(std::uint32_t count) {
        return static_cast<std::uint32_t>(((get_next() >> 32U) * count) >> 32U);
    }

    // Includes both ends.
    constexpr std::int32_t choose_between(std::int32_t low, std::int32_t high) {
        const auto count = static_cast<std::uint32_t>(static_cast<std::int64_t>(high) - low + 1);
        return static_cast<std::int32_t>(static_cast<std::int64_t>(low) + choose_below(count));
    }

    // At least 0 and less than 1.
    constexpr float choose_fraction() {
        return static_cast<float>(get_next() >> 40U) * (1.0F / 16777216.0F);
    }

private:
    std::uint64_t state_;
};

} // namespace chance
