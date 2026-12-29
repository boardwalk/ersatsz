#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Shares one buffer between many meshes.
namespace render {

struct BufferRange {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

// Uses the first free range that is large enough, and otherwise grows the
// buffer.
[[nodiscard]] std::uint32_t allocate_range(std::vector<BufferRange>& free_ranges, std::size_t& size,
                                           std::uint32_t count);

// Joins neighbouring free ranges.
void release_range(std::vector<BufferRange>& free_ranges, BufferRange range);

} // namespace render
