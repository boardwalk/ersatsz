// Numbers that look random: the same every time for the same seed, on every
// machine and with every compiler and library, so that what is made from a
// seed is made the same everywhere. Nothing here is fit for keys or secrets.
//
// One number is scrambled into another by SplitMix64's mix; a stream of them
// steps its state by the golden ratio and mixes each step.
#pragma once

#include <cstdint>

namespace chance {

// How far a stream's state steps each time: 2^64 over the golden ratio.
inline constexpr std::uint64_t kStep = 0x9e3779b97f4a7c15ULL;

// SplitMix64's mix of a number: each bit of it changes about half of those
// of the result.
[[nodiscard]] constexpr std::uint64_t mixed(std::uint64_t value) {
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

// A number that looks random, from one that does not.
[[nodiscard]] constexpr std::uint64_t scrambled(std::uint64_t value) {
    return mixed(value + kStep);
}

// A smaller one, for each crossing of a lattice: 32 bits from three numbers,
// by multiplying each by its own odd number and mixing.
[[nodiscard]] constexpr std::uint32_t scrambled32(std::uint32_t x, std::uint32_t z,
                                                  std::uint32_t which) {
    std::uint32_t bits = (x * 0x9E3779B1U) ^ (z * 0x85EBCA77U) ^ (which * 0xC2B2AE3DU);
    bits ^= bits >> 15U;
    bits *= 0x2C1B3C6DU;
    bits ^= bits >> 12U;
    bits *= 0x297A2D39U;
    bits ^= bits >> 15U;
    return bits;
}

// Numbers that look random, one after another, from a seed.
class Stream {
public:
    explicit constexpr Stream(std::uint64_t seed) : state_(seed) {}

    constexpr std::uint64_t next() {
        state_ += kStep;
        return mixed(state_);
    }

    // A whole number from nothing up to one less than `count`.
    constexpr std::uint32_t below(std::uint32_t count) {
        return static_cast<std::uint32_t>(((next() >> 32U) * count) >> 32U);
    }

    // A whole number from `low` to `high`, both of them included.
    constexpr std::int32_t between(std::int32_t low, std::int32_t high) {
        const auto count = static_cast<std::uint32_t>(static_cast<std::int64_t>(high) - low + 1);
        return static_cast<std::int32_t>(static_cast<std::int64_t>(low) + below(count));
    }

    // At least nothing and less than one, in 24 bits.
    constexpr float unit() {
        return static_cast<float>(next() >> 40U) * (1.0F / 16777216.0F);
    }

private:
    std::uint64_t state_;
};

} // namespace chance
