#pragma once

#include "abilities.h"
#include "dungeon/generator.h"
#include "map.h"
#include "players.h"
#include "walk.h"

#include <cstdint>
#include <string>
#include <vector>

// Measures many dungeons of one kind at once.
namespace measure {

struct Measured {
    std::uint64_t seed = 0;
    dungeon::GeneratedDungeon made;
    Map map;
    Played played;
    // For each player, if asked for.
    std::vector<Walked> walks;
};

struct Results {
    std::string kind;
    std::vector<Measured> dungeons;
    // The seeds of those that cannot be finished.
    std::vector<std::uint64_t> impossible;
    // The share of rooms that still look new in the first of ten dungeons in a row, in
    // the second, and so on. Empty with fewer than ten.
    std::vector<double> new_in_row;
};

// A plan for a dungeon, and the kind of object that knows it.
struct Plan {
    std::string kind;
    std::string name;
};

[[nodiscard]] Measured measure_dungeon(const Plan& plan, std::uint64_t seed,
                                       const Abilities& abilities, bool walks);

// Measures the seeds from 1 to `seeds`.
[[nodiscard]] Results measure_kind(const Plan& plan, std::uint64_t seeds,
                                   const Abilities& abilities, bool walks);

} // namespace measure
