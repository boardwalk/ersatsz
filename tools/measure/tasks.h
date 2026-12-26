#pragma once

#include "map.h"
#include "routes.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// Finds out what a dungeon asks of its players, and what it offers besides.
namespace measure {

// Everything that has to be done to get out, in order, as in "key, door, exit".
// Keys that can be taken in any order are counted together.
[[nodiscard]] std::string describe_tasks(const Map& map);

// The way to one chest and on to the exit, compared with the fastest way.
struct Detour {
    double seconds = 0.0;
    int baddies = 0;
};

struct Offers {
    // One for each chest that is not on the fastest way.
    std::vector<Detour> detours;
    // The rooms that the fastest way leaves out, and those of them that have nothing
    // to take.
    std::size_t skipped_rooms = 0;
    std::size_t empty_rooms = 0;
};
[[nodiscard]] Offers find_offers(const Map& map, const Route& fastest);

} // namespace measure
