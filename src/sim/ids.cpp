#include "sim/ids.h"

#include <algorithm>
#include <utility>

namespace sim {

ObjectId Ids::take() {
    while (!ranges_.empty() && ranges_.front().size() == 0) {
        ranges_.erase(ranges_.begin());
    }
    if (ranges_.empty()) {
        return 0;
    }
    return ranges_.front().first++;
}

std::uint64_t Ids::left() const {
    std::uint64_t left = 0;
    for (const IdRange& range : ranges_) {
        left += range.size();
    }
    return left;
}

void Ids::add(IdRange range) {
    if (range.size() > 0) {
        ranges_.push_back(range);
    }
}

void Ids::restore(std::vector<IdRange> ranges) {
    ranges_ = std::move(ranges);
}

std::vector<IdRange> Ids::give_back() {
    std::erase_if(ranges_, [](const IdRange& range) { return range.size() == 0; });
    return std::exchange(ranges_, {});
}

IdRange IdAllocator::grant() {
    const auto big_enough =
        std::ranges::find_if(free_, [](const IdRange& range) { return range.size() >= kLeast; });
    if (big_enough != free_.end()) {
        const IdRange range = *big_enough;
        free_.erase(big_enough);
        return range;
    }
    const IdRange fresh{.first = next_, .end = next_ + kBlock};
    next_ = fresh.end;
    return fresh;
}

std::optional<IdRange> IdAllocator::refill(Ids& ids) {
    if (ids.left() >= kLeast) {
        return std::nullopt;
    }
    const IdRange range = grant();
    ids.add(range);
    return range;
}

void IdAllocator::take_back(const std::vector<IdRange>& ranges) {
    for (const IdRange& range : ranges) {
        if (range.size() == 0) {
            continue;
        }
        // Where it goes among those given back, lowest first; and joined
        // to the one below and the one above where they touch.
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
    // What reaches up to the first id never handed out is not handed out
    // yet.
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
