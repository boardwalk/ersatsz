#pragma once

#include "choices.h"
#include "looks.h"
#include "map.h"
#include "routes.h"
#include "sights.h"
#include "tasks.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Plays a dungeon as players with different wishes, and measures how much they
// differ.
namespace measure {

struct Player {
    std::string_view name;
    Route route;
    Traits traits;
    // The share of its time that it spends apart from the hurried player.
    double apart = 0.0;
};

// A room, in the order that the fighter first enters them.
struct SeenRoom {
    std::size_t room = 0;
    Look look;
    // From the most similar room before it, and from the most similar of the last few.
    float difference = 0.0F;
    float difference_from_last = 0.0F;
};

struct Played {
    // The hurried one is first. Empty if the dungeon cannot be finished.
    std::vector<Player> players;
    std::vector<OtherWay> other_ways;
    Explored explored;
    std::vector<SeenRoom> rooms;
    // Every way to the exit has a jump over a pit.
    bool needs_deadly_jump = false;
    Sights sights;
    std::string tasks;
    Offers offers;
};

[[nodiscard]] Played play(const Map& map);

struct Measure {
    std::string_view name;
    std::string_view unit;
    double value = 0.0;
};
// The same measures in the same order for every dungeon.
[[nodiscard]] std::vector<Measure> make_measures(const Map& map, const Played& played);

} // namespace measure
