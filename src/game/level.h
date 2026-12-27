#pragma once

#include "land/map_land.h"
#include "script/scripts.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace game {

// The reach of the smallest land blocks, in cells. Each larger size reaches
// twice as far.
constexpr std::int32_t kLandReach = 768;

// The start of the first character: dry country with flat-topped hills and
// canyons, 16,347 km west and 7,197 km north of the middle.
constexpr world::Cell kWorldStart(-32'694'200, 0, -14'393'400);

// Describes how to build a level. The same recipe gives the same level on
// every machine, so hosts send the recipe instead of the level.
struct Recipe {
    std::string kind;
    std::vector<std::int64_t> parameters;
    std::string dungeon; // the kind of a generated dungeon

    bool operator==(const Recipe&) const = default;
};

[[nodiscard]] Recipe make_first_dungeon_recipe();
[[nodiscard]] Recipe make_generated_dungeon_recipe(std::string kind, std::uint64_t seed);
[[nodiscard]] Recipe make_trial_land_recipe(int levels);
[[nodiscard]] Recipe make_world_recipe(bool level, world::Cell start, int block, int levels);

// `map` must live as long as the level, whose land reads from it.
struct Level {
    world::Level level;
    std::shared_ptr<const land::MapLand> map;
};

// Returns nothing if the recipe is invalid or the map cannot be read.
[[nodiscard]] std::optional<Level> make_level(const Recipe& recipe, const std::string& map_path,
                                              const script::SharedScripts& scripts);

} // namespace game
