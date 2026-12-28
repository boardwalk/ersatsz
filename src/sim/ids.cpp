#include "sim/ids.h"

#include <algorithm>
#include <utility>

namespace sim {

ObjectId IdPool::take() {
    while (!ranges_.empty() && ranges_.front().get_size() == 0) {
        ranges_.erase(ranges_.begin());
    }
    if (ranges_.empty()) {
        return {};
    }
    const ObjectId taken = ranges_.front().first;
    ranges_.front().first = taken + 1;
    return taken;
}

std::uint64_t IdPool::count_left() const {
    std::uint64_t left = 0;
    for (const IdRange& range : ranges_) {
        left += range.get_size();
    }
    return left;
}

void IdPool::add(IdRange range) {
    if (range.get_size() > 0) {
        ranges_.push_back(range);
    }
}

void IdPool::restore(std::vector<IdRange> ranges) {
    ranges_ = std::move(ranges);
}

std::vector<IdRange> IdPool::take_all() {
    std::erase_if(ranges_, [](const IdRange& range) { return range.get_size() == 0; });
    return std::exchange(ranges_, {});
}

IdRange IdAllocator::allocate() {
    const auto big_enough = std::ranges::find_if(
        free_, [](const IdRange& range) { return range.get_size() >= kMinRange; });
    if (big_enough != free_.end()) {
        const IdRange range = *big_enough;
        free_.erase(big_enough);
        return range;
    }
    const IdRange fresh{.first = next_, .end = next_ + kBlockSize};
    next_ = fresh.end;
    return fresh;
}

std::optional<IdRange> IdAllocator::refill(IdPool& ids) {
    if (ids.count_left() >= kMinRange) {
        return std::nullopt;
    }
    const IdRange range = allocate();
    ids.add(range);
    return range;
}

void IdAllocator::release(const std::vector<IdRange>& ranges) {
    for (const IdRange& range : ranges) {
        if (range.get_size() == 0) {
            continue;
        }
        // Join it to the ranges on either side if they touch.
        auto at = std::ranges::lower_bound(free_, range.first, {}, &IdRange::first);
        at = free_.insert(at, range);
        if (at != free_.begin() && std::prev(at)->end == at->first) {
            std::prev(at)->end = at->end;
            at = std::prev(free_.erase(at));
        }
        if (std::next(at) != free_.end() && at->end == std::next(at)->first) {
            at->end = std::next(at)->end;
            free_.erase(std::next(at));
        }
    }
    // A range that ends at the next new id can be handed out as new again.
    if (!free_.empty() && free_.back().end == next_) {
        next_ = free_.back().first;
        free_.pop_back();
    }
}

void IdAllocator::restore(ObjectId next, std::vector<IdRange> free) {
    next_ = next;
    free_ = std::move(free);
}

} // namespace sim
