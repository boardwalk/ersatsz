#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <string_view>
#include <vector>

// The rooms that dungeons are built from, designed by hand. All measurements
// are in cells. docs/dungeons.md explains the parts of a design.
namespace dungeon {

// The size of the lattice.
constexpr std::int32_t kColumnCells = 40;
constexpr std::int32_t kFloorCells = 8;
constexpr std::int32_t kPassageHalfWidth = 3;
constexpr std::int32_t kPassageHeight = 9;
// The least distance from a doorway to the edge of its block, which leaves
// room for a ramp.
constexpr std::int32_t kDoorwayInset = 9;

constexpr world::Cell get_direction(world::Side side) {
    switch (side) {
    case world::Side::East:
        return {1, 0, 0};
    case world::Side::South:
        return {0, 0, 1};
    case world::Side::West:
        return {-1, 0, 0};
    default:
        return {0, 0, -1};
    }
}

constexpr world::Side get_opposite_side(world::Side side) {
    return static_cast<world::Side>((static_cast<std::uint8_t>(side) + 2U) % 4U);
}

struct RoomPart {
    world::Shape shape = world::Shape::Box;
    world::Box box;
    world::Side high_side = world::Side::East; // only for ramps
    world::Surface surface = world::Surface::Stone;
};

struct Doorway {
    // The middle of the bottom edge.
    world::Cell sill;
    world::Side side = world::Side::East;
    // A drop may come in one floor above this doorway.
    bool takes_drop = false;
};

struct RoomDesign {
    std::string_view name;
    // In columns and floors.
    world::Cell size;
    // Must not overlap.
    std::vector<world::Box> air;
    std::vector<RoomPart> parts;
    std::vector<Doorway> doorways;
    // A place to stand that every path leads to.
    world::Cell hub;
    // One for each doorway, from just inside it to the hub.
    std::vector<std::vector<world::Cell>> paths;
    std::vector<world::Cell> keys;
    // Used from the first on. A room may use only some of them.
    std::vector<world::Cell> spawners;
    // Only for goal rooms: from the hub to the foot of the plinth.
    std::vector<world::Cell> gold_path;
    bool can_be_start = false;
};

[[nodiscard]] const std::vector<RoomDesign>& get_room_designs();

// Rotates from east to south.
[[nodiscard]] RoomDesign rotate_design(const RoomDesign& design, std::uint32_t quarters);

} // namespace dungeon
