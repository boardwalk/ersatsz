#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// What a dungeon is before it has a shape: its rooms, and the ways between
// them. A plan says nothing of where anything is or how big; fitting it into
// the rock is another matter (world/made_dungeon.h).
//
// The goal is where a dungeon ends: there is a way out of the dungeon in it,
// which whoever comes to it takes. So the goal has one way, into it, and
// nothing is beyond it.
//
// A way may have a door on it that is locked. Each lock has a key of its
// own, which lies in a room, and whoever has picked that key up can go
// through that door and no other. Keys are kept: one that is held is held
// for good, and a door that can be opened can be opened from then on.
//
// A plan is grown from the smallest one there is, a way from the start to
// the goal. Rules are then applied to it, a few times over, each of which is
// an idea about dungeons: a way made longer, a room off to one side, two
// ways round, a drop from further in to nearer the start, a locked door with
// its key somewhere that can be got to without it.
//
// Sound means that wherever the player has got to and whatever keys they
// have or have left lying, the goal can still be reached: no way of playing
// leaves them stuck. A drop can break that, by leading down past a key to
// where its door is the only way on. So every rule's result is checked, by
// going through every room with every set of keys that could be held there,
// and a rule whose result is not sound is not applied. Nor is one that
// leaves a plan with no walk that takes every way of it, so that the whole
// of any dungeon can be gone through on one visit, by a player or by a
// test.
namespace world {

// Numbers that look random, the same every time for the same seed and on
// every machine.
class Chance {
public:
    explicit constexpr Chance(std::uint64_t seed) : state_(seed) {}

    constexpr std::uint64_t next() {
        state_ += 0x9e3779b97f4a7c15ULL;
        std::uint64_t value = state_;
        value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
        return value ^ (value >> 31U);
    }

    // A whole number from nothing up to one less than `count`.
    constexpr std::uint32_t below(std::uint32_t count) {
        return static_cast<std::uint32_t>(((next() >> 32U) * count) >> 32U);
    }

private:
    std::uint64_t state_;
};

enum class RoomKind : std::uint8_t {
    Start, // where the way in from outside comes to
    Plain,
    Goal, // where the way out is
};

enum class WayKind : std::uint8_t {
    Open, // walked either way
    Drop, // down a height that cannot be jumped back up: from one end to the other only
};

// The lock of a way that has none.
constexpr std::size_t kNoLock = std::numeric_limits<std::size_t>::max();

// A way between two rooms. A drop goes from the first to the second.
struct PlanWay {
    std::size_t from = 0;
    std::size_t to = 0;
    WayKind kind = WayKind::Open;
    // Which lock its door has, if it has a door: the number of the key that
    // opens it. The door is at the way's first room. Only an open way has
    // one.
    std::size_t lock = kNoLock;

    friend constexpr auto operator<=>(const PlanWay&, const PlanWay&) = default;
};

struct Plan {
    // The first room is the start and the second the goal.
    std::vector<RoomKind> rooms;
    std::vector<PlanWay> ways;
    // The room each key lies in. There is one lock for each key, and never
    // more than `kMostLocks`.
    std::vector<std::size_t> keys;

    friend bool operator==(const Plan&, const Plan&) = default;
};

constexpr std::size_t kPlanStart = 0;
constexpr std::size_t kPlanGoal = 1;
constexpr std::size_t kMostLocks = 3;

// The smallest plan: the start, the goal, and a way from one to the other.
[[nodiscard]] Plan first_plan();

// The most rooms a plan is grown to unless it is told otherwise.
constexpr std::size_t kPlanRooms = 12;

// A plan grown from the smallest by rules chosen by chance, to `most_rooms`
// rooms at most: a third to two thirds as many rules as that, and one lock
// at most for every four rooms. With fewer than three rooms allowed it is
// the smallest plan.
[[nodiscard]] Plan made_plan(std::uint64_t seed, std::size_t most_rooms = kPlanRooms);

// Whether the goal can be reached from the start and from everywhere that
// can be reached from the start, with whatever keys could be held there;
// nothing leads on from it; and every lock has one door and one key.
[[nodiscard]] bool sound(const Plan& plan);

// One way, walked from its first room to its second or the other way.
struct PlanStep {
    std::size_t way = 0;
    bool forwards = true;
};

// The room a step leaves, and the room it comes to.
[[nodiscard]] std::size_t left_by(const Plan& plan, PlanStep step);
[[nodiscard]] std::size_t come_to(const Plan& plan, PlanStep step);

// A walk from the start that comes to the goal last, by someone who picks up
// the keys of every room they come to: each step a way taken in a direction
// it can be taken, with the key for its door in hand if it has one. It takes
// every way, if it can find how to: it goes to the nearest way not yet
// taken, but not by one that would leave it unable to get back to another,
// as a drop taken before a key was fetched can. A plan that is made is
// always one whose tour takes every way; one put together by hand may not
// be, and its tour then takes what it can. Nothing if the plan is not sound.
[[nodiscard]] std::vector<PlanStep> tour(const Plan& plan);

// Whether a plan's tour takes every way of it.
[[nodiscard]] bool toured_whole(const Plan& plan);

} // namespace world
