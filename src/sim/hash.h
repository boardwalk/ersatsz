// The hash the simulation's state is checked by, from tick to tick and from
// machine to machine: 64-bit FNV-1a, a byte at a time.
#pragma once

#include "world/position.h"

#include <bit>
#include <cstdint>

namespace sim {

// What a hash begins as.
inline constexpr std::uint64_t kHashBegun = 0xcbf29ce484222325ULL;

// The hash taken on over the lowest `byte_count` bytes of `value`, lowest
// first.
constexpr std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    constexpr std::uint64_t kPrime = 0x100000001b3ULL;
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kPrime;
    }
    return hash;
}

// The hash taken on over the bits of each of x, y and z.
inline std::uint64_t hash_metres(std::uint64_t hash, world::Vec3 value) {
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.x), 4);
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.y), 4);
    return hash_bytes(hash, std::bit_cast<std::uint32_t>(value.z), 4);
}

} // namespace sim
