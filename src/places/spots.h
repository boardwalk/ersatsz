#pragma once

#include "dungeon/generator.h"
#include "places/rooms.h"
#include "places/trail.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Finds where a place could go, and what it would cost to place it there.
// assets/planner.luau chooses between them.
namespace places {

// A kind of object and a plan for it, with the ground that it needs.
struct Want {
    std::string kind;
    std::string plan;
    dungeon::Claim claim;
};

// Returns nothing if the kind brings no ground, or has no such plan.
[[nodiscard]] std::optional<Want> find_want(const dungeon::Generator& dungeons,
                                            std::string_view kind, std::string_view plan);

struct Spot {
    Want want;
    Room room;
    float noticed_seconds = 0.0F;
    // The top can be seen from the start of the search.
    bool is_in_sight = false;
    // The distance east from the start of the search to its middle, in cells.
    std::int32_t east = 0;
};

// Has a copy of all it needs, so that it can run on another thread.
struct SpotSearch {
    world::Land land;
    std::vector<Want> wants;
    world::Cell from;
    std::int32_t min_distance = 0;
    std::int32_t max_distance = 0;
    std::vector<world::Area> occupied;
    Viewpoints viewpoints;
    // Whoever searches does not care how much more than this a spot is noticed.
    float most_noticed_seconds = std::numeric_limits<float>::infinity();

    [[nodiscard]] std::vector<Spot> find_spots() const;
};

// Finds a walk to the entrance, round what is blocked there and `obstacles`, if there is
// one without a long detour.
[[nodiscard]] std::optional<std::vector<world::Position>>
find_way(const world::Land& land, world::Cell from, const dungeon::Outside& outside,
         const std::vector<world::Area>& obstacles);

} // namespace places
