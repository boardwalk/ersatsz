#pragma once

#include <cstdint>

namespace mapgen {

// Smooth noise over the plane that repeats every `period` whole numbers each
// way, so that it can go round the world and meet itself. A power of two.
// Between about minus one and one.
[[nodiscard]] float noise(float x, float z, std::uint32_t period, std::uint64_t seed);

// Noise of several sizes added together, over the world: `u` and `v` are how
// far east and south a place is, as parts of the way round. The broadest has
// `waves` rises and falls round the world, a power of two; each layer after
// it has twice as many and is `fade` times as strong. Between about minus
// one and one.
[[nodiscard]] float layered(float u, float v, std::uint32_t waves, int layers, std::uint64_t seed,
                            float fade = 0.5F);

} // namespace mapgen
