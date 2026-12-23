#pragma once

#include "world/position.h"

#include <bit>
#include <cstdint>

// The hash that machines compare to check that their simulations match: 64-bit
// FNV-1a, one byte at a time.
namespace sim {

inline constexpr std::uint64_t kHashStart = 0xcbf29ce484222325ULL;

// Hashes the lowest `byte_count` bytes of `value`, lowest first.
constexpr std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    constexpr std::uint64_t kPrime = 0x100000001b3ULL;
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kPrime;
    }
    return hash;
}

inline std::uint64_t hash_metres(std::uint64_t hash, world::Vec3 value) {
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.x), 4);
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.y), 4);
    return hash_bytes(hash, std::bit_cast<std::uint32_t>(value.z), 4);
}

} // namespace sim
