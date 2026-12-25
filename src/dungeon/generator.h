#pragma once

#include "world/level.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Makes a dungeon from a seed, inside a box of the world: its envelope. The scripts in
// assets/dungeon design the inside, and this cuts it out of the rock (docs/dungeons.md). Works on
// any thread.
namespace dungeon {

constexpr std::int32_t kColumnCells = 40;
constexpr std::int32_t kFloorCells = 8;

struct GeneratedDungeon {
    world::Level level;
    // The number of the attempt that worked, from 0.
    std::uint32_t attempt = 0;
    std::vector<std::string> room_names;
    // For tests: places to stand below and above each drop, and beside each door.
    std::vector<std::array<world::Position, 2>> drops;
    std::vector<std::array<world::Position, 2>> doors;
};

[[nodiscard]] constexpr world::Box make_default_envelope(world::Cell low) {
    return {.low = low, .size = {4 * kColumnCells, 8 * kFloorCells, 4 * kColumnCells}};
}

constexpr std::int32_t kMaxEnvelopeFloors = 31;
constexpr std::int32_t kMaxEnvelopeColumns = 8;

// Puts a field over the dungeon. Throws if the size is unsuitable.
[[nodiscard]] GeneratedDungeon generate_dungeon(std::uint64_t seed, const world::Box& envelope);

constexpr std::int32_t kCuttingStep = 8; // in cells

// A way down to a dungeon under the land. Heights are in cells of the world.
struct Cutting {
    // A multiple of kCuttingStep, and at least twice the height of the ramp.
    std::int32_t length = 0;
    std::int32_t ramp_top = 0;
    // One for each kCuttingStep, from west to east.
    std::vector<std::int32_t> wall_tops;
    std::int32_t back_top = 0;
    world::Cell exit;         // on the ground
    world::Position approach; // for tests, so not compared

    bool operator==(const Cutting& other) const {
        return length == other.length && ramp_top == other.ramp_top &&
               wall_tops == other.wall_tops && back_top == other.back_top && exit == other.exit;
    }
};

[[nodiscard]] world::Box get_cutting_air(const world::Box& envelope, const Cutting& cutting);

// Puts a cutting beside the dungeon. Throws if it is too steep or too low.
[[nodiscard]] GeneratedDungeon generate_dungeon(std::uint64_t seed, const world::Box& envelope,
                                                const Cutting& cutting,
                                                std::uint32_t first_attempt = 0);

// Makes only what generate_dungeon() puts outside the envelope.
[[nodiscard]] world::Level make_exterior(const world::Box& envelope, const Cutting& cutting);

// The middle of the bottom edge of the entrance.
[[nodiscard]] world::Position get_entrance(const world::Box& envelope);

// A room in a block of rock, with a circuit along all its paths.
struct RoomSample {
    std::string name;
    world::Level level;
};
// Returns one of each design, for tests.
[[nodiscard]] std::vector<RoomSample> make_room_samples(world::Cell low);

} // namespace dungeon
