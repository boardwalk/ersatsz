#include "render/buffer_ranges.h"

#include <algorithm>

namespace render {

std::uint32_t allocate_range(std::vector<BufferRange>& free_ranges, std::size_t& size,
                             std::uint32_t count) {
    for (std::size_t i = 0; i < free_ranges.size(); ++i) {
        if (free_ranges[i].count >= count) {
            const std::uint32_t first = free_ranges[i].first;
            free_ranges[i].first += count;
            free_ranges[i].count -= count;
            if (free_ranges[i].count == 0) {
                free_ranges.erase(free_ranges.begin() + static_cast<std::ptrdiff_t>(i));
            }
            return first;
        }
    }
    const auto first = static_cast<std::uint32_t>(size);
    size += count;
    return first;
}

void release_range(std::vector<BufferRange>& free_ranges, BufferRange range) {
    if (range.count == 0) {
        return;
    }
    const auto after = std::ranges::lower_bound(free_ranges, range.first, {}, &BufferRange::first);
    const auto at = free_ranges.insert(after, range);
    const auto next = at + 1;
    if (next != free_ranges.end() && at->first + at->count == next->first) {
        at->count += next->count;
        free_ranges.erase(next);
    }
    if (at != free_ranges.begin()) {
        const auto before = at - 1;
        if (before->first + before->count == at->first) {
            before->count += at->count;
            free_ranges.erase(at);
        }
    }
}

} // namespace render
