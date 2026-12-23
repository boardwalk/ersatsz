#include "noise.h"

#include "chance/chance.h"
#include "grid.h"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace mapgen {

namespace {

struct Gradient {
    float x = 0;
    float z = 0;
};
// Picks one of sixteen directions.
Gradient get_gradient(std::uint64_t pick) {
    const float turn = (static_cast<float>(pick & 15U) + 0.5F) * (std::numbers::pi_v<float> / 8.0F);
    return {.x = std::cos(turn), .z = std::sin(turn)};
}

// The contribution of the lattice corner at (x, z) to a point (dx, dz) from it.
float compute_corner(std::uint32_t x, std::uint32_t z, std::uint32_t period, std::uint64_t seed,
                     float dx, float dz) {
    const std::uint64_t where =
        (std::uint64_t{z & (period - 1)} << 32U) | std::uint64_t{x & (period - 1)};
    const Gradient lean = get_gradient(chance::scramble(where ^ seed));
    return (lean.x * dx) + (lean.z * dz);
}

float ease(float t) {
    return t * t * t * ((t * ((t * 6.0F) - 15.0F)) + 10.0F);
}

} // namespace

float compute_noise(float x, float z, std::uint32_t period, std::uint64_t seed) {
    const float floor_x = std::floor(x);
    const float floor_z = std::floor(z);
    const auto cell_x = static_cast<std::uint32_t>(static_cast<std::int64_t>(floor_x));
    const auto cell_z = static_cast<std::uint32_t>(static_cast<std::int64_t>(floor_z));
    const float dx = x - floor_x;
    const float dz = z - floor_z;
    const float north =
        std::lerp(compute_corner(cell_x, cell_z, period, seed, dx, dz),
                  compute_corner(cell_x + 1, cell_z, period, seed, dx - 1.0F, dz), ease(dx));
    const float south = std::lerp(
        compute_corner(cell_x, cell_z + 1, period, seed, dx, dz - 1.0F),
        compute_corner(cell_x + 1, cell_z + 1, period, seed, dx - 1.0F, dz - 1.0F), ease(dx));
    // Scaled up, since this noise only reaches about 0.7.
    return std::lerp(north, south, ease(dz)) * 1.4F;
}

float compute_layered_noise(float u, float v, std::uint32_t waves, int layers, std::uint64_t seed,
                            float fade) {
    float sum = 0;
    float strength = 1;
    float most = 0;
    std::uint32_t period = waves;
    for (int layer = 0; layer < layers; ++layer) {
        const auto scale = static_cast<float>(period);
        // Each layer is shifted, or the quiet lines of their lattices would
        // line up and show.
        const std::uint64_t own = chance::scramble(seed + static_cast<std::uint64_t>(layer));
        const float slid_east = static_cast<float>(own & 1023U) * (1.0F / 1024.0F);
        const float slid_south = static_cast<float>((own >> 10U) & 1023U) * (1.0F / 1024.0F);
        sum += strength *
               compute_noise((u * scale) + slid_east, (v * scale) + slid_south, period, own);
        most += strength;
        strength *= fade;
        period *= 2;
    }
    // Layers rarely peak together.
    return sum / (most * 0.6F);
}

} // namespace mapgen
