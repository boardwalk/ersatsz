#pragma once

#include "choices.h"
#include "map.h"
#include "routes.h"

#include <cstddef>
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

struct Played {
    // The hurried one is first. Empty if the dungeon cannot be finished.
    std::vector<Player> players;
    std::vector<OtherWay> other_ways;
    Explored explored;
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
