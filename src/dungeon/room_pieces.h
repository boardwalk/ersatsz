#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <string_view>
#include <vector>

// The rooms that dungeons are made of: each one written out by hand, a
// shape of air with things standing in it and doorways in its walls.
//
// Dungeons are fitted on a lattice: columns 20 m square, and floors 4 m
// apart. A room piece takes up a block of that lattice, so many columns east
// and south and so many floors high, and everything of it is measured in
// cells from the north-west corner of the block's lowest floor. A doorway is
// a point on one of the room's walls, on the line through the middle of a
// column and on a floor of the lattice, so that a passage that follows the
// lattice comes to it squarely. A piece may be turned by quarter turns.
//
// A piece also says how it is got about in: a hub, which is a place to
// stand, and for each doorway the places that lead from just inside it to
// the hub, in order. Whoever follows those crosses whatever the room has in
// it: gaps to jump, steps to climb. Going out is the same places the other
// way, so every path has to be one that can be walked both ways. Keys lie at
// places that are straight across the floor from the hub. In a room that a
// dungeon ends in, another path leads from the hub to where the gold is.
namespace dungeon {

// The lattice, in cells.
constexpr std::int32_t kColumnCells = 40;
constexpr std::int32_t kFloorCells = 8;
// A passage is this far across from its middle to its wall, and this high:
// what a full jump needs.
constexpr std::int32_t kPassageReach = 3;
constexpr std::int32_t kPassageHigh = 9;
// A doorway is at least this far in from the edge of its piece's block, so
// that a passage between two doorways that face each other has room for a
// ramp from one floor to the next with some level floor at each end of it.
constexpr std::int32_t kDoorwayInset = 9;

// One column in the direction of a side.
constexpr world::Cell toward(world::Side side) {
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

constexpr world::Side opposite(world::Side side) {
    return static_cast<world::Side>((static_cast<std::uint8_t>(side) + 2U) % 4U);
}

// Something standing in a room.
struct RoomThing {
    world::Shape shape = world::Shape::Box;
    world::Box box;
    world::Side high = world::Side::East; // for a ramp
    world::Surface surface = world::Surface::Stone;
};

struct Doorway {
    // The middle of its sill: on the wall, on the floor.
    world::Cell sill;
    // The way it leads out.
    world::Side out = world::Side::East;
    // Whether a passage may come to it one floor up, for a drop into the
    // room: the room is high enough over it, and nothing is under it but
    // floor.
    bool takes_drop = false;
};

struct RoomPiece {
    std::string_view name;
    // How many columns it takes up eastwards, how many floors, and how many
    // columns southwards.
    world::Cell size;
    // Its air: boxes that share no space.
    std::vector<world::Box> air;
    std::vector<RoomThing> things;
    std::vector<Doorway> doorways;
    // Where to stand in it, feet on the floor.
    world::Cell hub;
    // For each doorway, the places from just inside it to the hub.
    std::vector<std::vector<world::Cell>> paths;
    // Where keys can lie.
    std::vector<world::Cell> keys;
    // In a room for the goal, the places from the hub to the gold. The last
    // is where the slab of gold stands: its middle, at its foot.
    std::vector<world::Cell> gold;
    // Whether a dungeon can start in it.
    bool start = false;
};

// Every piece there is.
[[nodiscard]] const std::vector<RoomPiece>& room_pieces();

// A piece turned by so many quarter turns, east to south.
[[nodiscard]] RoomPiece turned(const RoomPiece& piece, std::uint32_t quarters);

} // namespace dungeon
