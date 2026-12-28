#pragma once

#include "record/fields.h"

#include <compare>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

namespace sim {

// The id of an object, which is never reused. Zero means no object, and tests as false.
struct ObjectId {
    std::uint64_t value = 0;

    constexpr auto operator<=>(const ObjectId&) const = default;
    explicit constexpr operator bool() const {
        return value != 0;
    }
    // The id that many after this one, for ranges of ids.
    constexpr ObjectId operator+(std::uint64_t count) const {
        return {value + count};
    }
};

// The id of a player's character, which the host chooses. A character is an object too,
// so this is its object id as well. It is also the number that a player's record has.
struct CharacterId {
    std::uint64_t value = 0;

    constexpr auto operator<=>(const CharacterId&) const = default;
    explicit constexpr operator bool() const {
        return value != 0;
    }
    // NOLINTNEXTLINE(misc-explicit-constructor): every character is an object.
    constexpr operator ObjectId() const {
        return {value};
    }
    constexpr CharacterId operator+(std::uint64_t count) const {
        return {value + count};
    }
};

// Both are saved and sent as their numbers.
[[nodiscard]] inline record::Value encode(ObjectId id) {
    return record::make_value(id.value);
}

[[nodiscard]] inline bool decode(const record::Value& value, ObjectId& id) {
    return record::read_value(value, id.value);
}

[[nodiscard]] inline record::Value encode(CharacterId id) {
    return record::make_value(id.value);
}

[[nodiscard]] inline bool decode(const record::Value& value, CharacterId& id) {
    return record::read_value(value, id.value);
}

// `end` is not in the range.
struct IdRange {
    ObjectId first;
    ObjectId end;

    [[nodiscard]] std::uint64_t get_size() const {
        return end.value - first.value;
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
    static constexpr ObjectId kFirstId{kBlockSize};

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

// Both are written as their numbers.
template <> struct std::formatter<sim::ObjectId> : std::formatter<std::uint64_t> {
    auto format(sim::ObjectId id, std::format_context& context) const {
        return std::formatter<std::uint64_t>::format(id.value, context);
    }
};

template <> struct std::formatter<sim::CharacterId> : std::formatter<std::uint64_t> {
    auto format(sim::CharacterId id, std::format_context& context) const {
        return std::formatter<std::uint64_t>::format(id.value, context);
    }
};
