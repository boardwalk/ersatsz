#pragma once

#include "chance/chance.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// The rooms of a dungeon and the passages between them, without positions or
// sizes. docs/dungeons.md explains the rules.
namespace dungeon {

enum class RoomKind : std::uint8_t {
    Start,
    Plain,
    Goal,
};

enum class PassageKind : std::uint8_t {
    Open,
    // Too high to jump back up, so it only goes from `from` to `to`.
    Drop,
};

constexpr std::size_t kNoLock = std::numeric_limits<std::size_t>::max();

struct Passage {
    std::size_t from = 0;
    std::size_t to = 0;
    PassageKind kind = PassageKind::Open;
    // The index of the key that opens its door. The door is at `from`, and
    // only open passages have one.
    std::size_t lock = kNoLock;

    friend constexpr auto operator<=>(const Passage&, const Passage&) = default;
};

struct Plan {
    // Starts with kStartRoom and kGoalRoom.
    std::vector<RoomKind> rooms;
    std::vector<Passage> passages;
    // The room that each key lies in.
    std::vector<std::size_t> keys;

    friend bool operator==(const Plan&, const Plan&) = default;
};

constexpr std::size_t kStartRoom = 0;
constexpr std::size_t kGoalRoom = 1;
constexpr std::size_t kMaxLocks = 3;

[[nodiscard]] Plan make_smallest_plan();

constexpr std::size_t kDefaultMaxRooms = 12;

[[nodiscard]] Plan generate_plan(std::uint64_t seed, std::size_t max_rooms = kDefaultMaxRooms);

// Checks that the player can never get stuck, whichever keys they pick up or
// leave behind.
[[nodiscard]] bool is_solvable(const Plan& plan);

// Walking through a passage.
struct Step {
    std::size_t passage = 0;
    bool forwards = true;
};

[[nodiscard]] std::size_t get_room_before(const Plan& plan, Step step);
[[nodiscard]] std::size_t get_room_after(const Plan& plan, Step step);

// Finds a walk that ends at the goal and takes every passage, if possible.
// Picks up every key on the way. Returns nothing if the plan is not solvable.
[[nodiscard]] std::vector<Step> find_tour(const Plan& plan);

[[nodiscard]] bool has_complete_tour(const Plan& plan);

} // namespace dungeon
