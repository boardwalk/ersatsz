#pragma once

#include <cstdint>

namespace mapgen {

// Smooth noise from about -1 to 1. It repeats every `period`, a power of two,
// so that it wraps around the world.
[[nodiscard]] float compute_noise(float x, float z, std::uint32_t period, std::uint64_t seed);

// Adds `layers` sizes of noise, to about -1 to 1. `u` and `v` go from 0 to 1
// around the world, and `waves` is a power of two.
[[nodiscard]] float compute_layered_noise(float u, float v, std::uint32_t waves, int layers,
                                          std::uint64_t seed, float fade = 0.5F);

} // namespace mapgen
