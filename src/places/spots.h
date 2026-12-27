#pragma once

#include "dungeon/generator.h"
#include "places/rooms.h"
#include "places/trail.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// Finds where a place could go, and what it would cost to place it there.
// assets/planner.luau chooses between them.
namespace places {

// Sizes are in cells, and `max_unevenness` is in steps.
struct PlaceKind {
    dungeon::Kind dungeon;
    world::Cell room_size;
    std::int32_t max_unevenness = 0;
    std::int32_t height = 0;
    bool has_west_entrance = false;
};

[[nodiscard]] std::optional<PlaceKind> find_kind(const dungeon::Generator& dungeons,
                                                 std::string_view name);

struct Spot {
    PlaceKind kind;
    Room room;
    float noticed_seconds = 0.0F;
    // The top can be seen from the start of the search.
    bool is_in_sight = false;
    // The entrance is on that side.
    bool is_facing = false;
};

// Has a copy of all it needs, so that it can run on another thread.
struct SpotSearch {
    world::Land land;
    std::vector<PlaceKind> kinds;
    world::Cell from;
    std::int32_t min_distance = 0;
    std::int32_t max_distance = 0;
    std::vector<world::Box> occupied;
    Viewpoints viewpoints;

    [[nodiscard]] std::vector<Spot> find_spots() const;
};

} // namespace places
