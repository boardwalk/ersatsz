#include "sim/sim.h"

#include <bit>

namespace sim {

namespace {

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

} // namespace

void step(World& world, const Input& input) {
    // A multiply followed by an add is the pattern a compiler may fuse into one
    // instruction, which rounds differently. The build forbids that, and this
    // line is here so the checksum would show it if it ever happened.
    world.phase = (world.phase * 1.0001F) + 0.37F + static_cast<float>(input.buttons);
    world.tick += 1;
}

std::uint64_t checksum(const World& world) {
    std::uint64_t hash = kFnvOffset;
    hash = hash_bytes(hash, world.tick, 8);
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(world.phase), 4);
    return hash;
}

} // namespace sim
