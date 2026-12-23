#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace sim {

// Never reused. Zero means no object.
using ObjectId = std::uint64_t;

// `end` is not in the range.
struct IdRange {
    ObjectId first = 0;
    ObjectId end = 0;

    [[nodiscard]] std::uint64_t get_size() const {
        return end - first;
    }
    bool operator==(const IdRange&) const = default;
};

// The ids that one partition has left to use. No other partition has them.
class IdPool {
public:
    // Returns zero if there are none left.
    [[nodiscard]] ObjectId take();
    [[nodiscard]] std::uint64_t count_left() const;
    void add(IdRange range);
    [[nodiscard]] const std::vector<IdRange>& get_ranges() const {
        return ranges_;
    }
    void restore(std::vector<IdRange> ranges);
    [[nodiscard]] std::vector<IdRange> take_all();

private:
    std::vector<IdRange> ranges_;
};

// Hands out ranges of ids to partitions, and reuses the ranges they return. It
// runs between ticks, so every machine gives out the same ids.
class IdAllocator {
public:
    static constexpr std::uint64_t kBlockSize = std::uint64_t{1} << 32U;
    // Pools with fewer ids than this get another range before the next tick,
    // so it is also the most objects a partition can make in one tick.
    static constexpr std::uint64_t kMinRange = std::uint64_t{1} << 16U;
    // Lower ids are for players' characters.
    static constexpr ObjectId kFirstId = kBlockSize;

    [[nodiscard]] IdRange allocate();
    // Returns the range that was added, if the pool needed one.
    std::optional<IdRange> refill(IdPool& ids);
    void release(const std::vector<IdRange>& ranges);

    [[nodiscard]] ObjectId get_next() const {
        return next_;
    }
    // The returned ranges, lowest first and joined where they touch.
    [[nodiscard]] const std::vector<IdRange>& get_free() const {
        return free_;
    }
    void restore(ObjectId next, std::vector<IdRange> free);

private:
    ObjectId next_ = kFirstId;
    std::vector<IdRange> free_;
};

} // namespace sim
