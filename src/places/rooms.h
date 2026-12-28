#pragma once

#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <vector>

// Finds room on the land for something to be placed. docs/world.md explains
// the search.
namespace places {

// The least distance between places, in cells.
constexpr std::int32_t kMinGap = 16;
// Rooms start on the corners of blocks of this many cells.
constexpr std::int32_t kAlign = 8;

// Distances and sizes are in cells, and `max_unevenness` is in steps.
struct RoomQuery {
    world::Cell from;
    std::int32_t min_distance = 0;
    std::int32_t max_distance = 0;
    world::FlatCell size;
    std::int32_t max_unevenness = 0;
};

// A rectangle of land, with the lowest and highest ground in it, in steps.
struct Room {
    world::Area area;
    std::int32_t lowest = 0;
    std::int32_t highest = 0;
};

// Returns the most level rooms first. Rooms may overlap each other, but not
// what is occupied.
[[nodiscard]] std::vector<Room> find_rooms(const world::Land& land, const RoomQuery& query,
                                           const std::vector<world::Area>& occupied);

} // namespace places
