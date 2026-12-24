#include "sim/hash.h"

#define XXH_INLINE_ALL
#include <xxhash.h>

namespace sim {

std::uint64_t hash_block(std::uint64_t seed, std::string_view bytes) {
    return XXH3_64bits_withSeed(bytes.data(), bytes.size(), seed);
}

} // namespace sim
