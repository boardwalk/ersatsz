#pragma once

#include "chance/chance.h"
#include "dungeon/plan.h"
#include "dungeon/room_designs.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

// Puts the rooms and passages of a plan into a lattice of columns and floors.
// docs/dungeons.md explains how.
namespace dungeon {

constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

// The number of columns each way, and of floors.
struct Lattice {
    std::int32_t east = 0;
    std::int32_t south = 0;
    std::int32_t floors = 0;
};

// In floors. Leaves room for a start room three floors high.
constexpr std::int32_t kEntranceBelowTop = 3;

// A column and a floor of the lattice.
struct Spot {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t floor = 0;
};

struct PlacedRoom {
    const RoomDesign* rotated_design = nullptr;
    Spot spot;
    std::vector<bool> used_doorways;
    std::size_t entrance_doorway = kNone;

    [[nodiscard]] const RoomDesign& get_design() const {
        return *rotated_design;
    }
};

struct Route {
    std::size_t from_door = 0;
    std::size_t to_door = 0;
    std::vector<Spot> bends;
};

struct Layout {
    std::vector<PlacedRoom> rooms;
    std::vector<Route> routes;
};

// The column and floor of a room's doorway.
[[nodiscard]] Spot get_spot(const PlacedRoom& room, const Doorway& doorway);

// Returns nothing if this attempt does not work out. Another one might.
[[nodiscard]] std::optional<Layout> find_layout(const Plan& plan, Lattice lattice,
                                                chance::Stream& chance);

} // namespace dungeon
