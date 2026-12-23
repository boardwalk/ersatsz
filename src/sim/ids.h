#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace sim {

// Which object: a number no other object in the simulation has, or ever had.
// Nought is no object.
using ObjectId = std::uint64_t;

// A run of ids, from `first` up to but not `end`.
struct IdRange {
    ObjectId first = 0;
    ObjectId end = 0;

    [[nodiscard]] std::uint64_t size() const {
        return end - first;
    }
    bool operator==(const IdRange&) const = default;
};

// The ids one maker of objects has to give out: a partition's, or the
// world's. It is given ranges that are nobody else's, and takes ids from
// them one after another with nothing shared, so that whoever makes an
// object knows its id at once, and makers that step side by side never give
// the same one. When it is done with, what it did not use goes back.
class Ids {
public:
    // The next id. Nought if there is none left, which there always is for
    // a maker that is given more whenever it runs low (IdAllocator).
    [[nodiscard]] ObjectId take();
    // How many are left to take.
    [[nodiscard]] std::uint64_t left() const;
    // Another range to take from, after those it has.
    void add(IdRange range);
    // What has not been taken, in the order it was given, for saving and
    // for giving back; and having them be these.
    [[nodiscard]] const std::vector<IdRange>& ranges() const {
        return ranges_;
    }
    void restore(std::vector<IdRange> ranges);
    // Gives back all it has left, and has none.
    [[nodiscard]] std::vector<IdRange> give_back();

private:
    std::vector<IdRange> ranges_;
};

// The ids of a whole simulation: it hands ranges of them to each maker of
// objects, and takes back what a maker did not use, as a store of memory
// hands out and takes back blocks. An id that has been given to an object is
// never given again; only what was never taken comes back.
//
// It is part of what the simulation is, and hands out ranges only between
// ticks, in an order that does not depend on the machine: so every machine
// that steps the same simulation gives the same objects the same ids.
class IdAllocator {
public:
    // How many ids a fresh range has, and the fewest a range may have to
    // be worth handing out: a maker with fewer than that left is given
    // another before the next tick, so it is also the most objects one
    // maker may make in a tick.
    static constexpr std::uint64_t kBlock = std::uint64_t{1} << 32U;
    static constexpr std::uint64_t kLeast = std::uint64_t{1} << 16U;
    // The first id it hands out. Those below are the world's to give, to
    // what it puts in the simulation itself: the players' characters.
    static constexpr ObjectId kFirst = kBlock;

    // A range nobody has: the first that was given back and is big
    // enough, or else a fresh one.
    [[nodiscard]] IdRange grant();
    // Gives a maker another range if it is running low: the range, if it
    // was given one.
    std::optional<IdRange> refill(Ids& ids);
    // Takes back ranges that were not used: each joins what lies beside
    // it.
    void take_back(const std::vector<IdRange>& ranges);

    // What it is, for saving: the first id never yet handed out, and the
    // ranges given back, lowest first, none touching another.
    [[nodiscard]] ObjectId next() const {
        return next_;
    }
    [[nodiscard]] const std::vector<IdRange>& free() const {
        return free_;
    }
    void restore(ObjectId next, std::vector<IdRange> free);

private:
    ObjectId next_ = kFirst;
    std::vector<IdRange> free_;
};

} // namespace sim
