#include "noise.h"

#include "chance/chance.h"
#include "grid.h"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace mapgen {

namespace {

struct Lean {
    float x = 0;
    float z = 0;
};
// The slope a corner of the lattice has: one of sixteen directions.
Lean lean_of(std::uint64_t pick) {
    const float turn = (static_cast<float>(pick & 15U) + 0.5F) * (std::numbers::pi_v<float> / 8.0F);
    return {.x = std::cos(turn), .z = std::sin(turn)};
}

// How much the corner at (x, z) of the lattice gives to a place that is
// (dx, dz) from it.
float corner(std::uint32_t x, std::uint32_t z, std::uint32_t period, std::uint64_t seed, float dx,
             float dz) {
    const std::uint64_t where =
        (std::uint64_t{z & (period - 1)} << 32U) | std::uint64_t{x & (period - 1)};
    const Lean lean = lean_of(chance::scrambled(where ^ seed));
    return (lean.x * dx) + (lean.z * dz);
}

float eased(float t) {
    return t * t * t * ((t * ((t * 6.0F) - 15.0F)) + 10.0F);
}

} // namespace

float noise(float x, float z, std::uint32_t period, std::uint64_t seed) {
    const float floor_x = std::floor(x);
    const float floor_z = std::floor(z);
    const auto cell_x = static_cast<std::uint32_t>(static_cast<std::int64_t>(floor_x));
    const auto cell_z = static_cast<std::uint32_t>(static_cast<std::int64_t>(floor_z));
    const float dx = x - floor_x;
    const float dz = z - floor_z;
    const float north =
        std::lerp(corner(cell_x, cell_z, period, seed, dx, dz),
                  corner(cell_x + 1, cell_z, period, seed, dx - 1.0F, dz), eased(dx));
    const float south =
        std::lerp(corner(cell_x, cell_z + 1, period, seed, dx, dz - 1.0F),
                  corner(cell_x + 1, cell_z + 1, period, seed, dx - 1.0F, dz - 1.0F), eased(dx));
    // Noise of this kind reaches about 0.7 either way.
    return std::lerp(north, south, eased(dz)) * 1.4F;
}

float layered(float u, float v, std::uint32_t waves, int layers, std::uint64_t seed, float fade) {
    float sum = 0;
    float strength = 1;
    float most = 0;
    std::uint32_t period = waves;
    for (int layer = 0; layer < layers; ++layer) {
        const auto scale = static_cast<float>(period);
        // Each layer is slid a different way, so that the lines of their
        // lattices do not fall on top of each other: noise is quietest along
        // those lines, and it would show.
        const std::uint64_t own = chance::scrambled(seed + static_cast<std::uint64_t>(layer));
        const float slid_east = static_cast<float>(own & 1023U) * (1.0F / 1024.0F);
        const float slid_south = static_cast<float>((own >> 10U) & 1023U) * (1.0F / 1024.0F);
        sum += strength * noise((u * scale) + slid_east, (v * scale) + slid_south, period, own);
        most += strength;
        strength *= fade;
        period *= 2;
    }
    // Layers seldom all peak together: this is nearer the range seen.
    return sum / (most * 0.6F);
}

} // namespace mapgen
