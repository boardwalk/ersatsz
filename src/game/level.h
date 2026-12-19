#pragma once

#include "world/dungeon.h"
#include "world/map_land.h"
#include "world/position.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace game {

// How far the finest blocks of a land are drawn from what the camera looks
// at, in cells: 384 m. Each size after reaches twice as far.
constexpr std::int32_t kLandReach = 768;

// Where the first character comes into the world, and the land of the
// world scene is made round, when nobody says where: in dry country of
// flat-topped hills and canyons on the world that is kept in assets,
// 16,347 km west and 7,197 km north of its middle.
constexpr world::Cell kWorldStart(-32'694'200, 0, -14'393'400);

// What a level is made from: which kind of level it is, and the numbers
// that kind is made with. A level made from the same recipe is the same
// wherever it is made, so a host tells a client on another machine the
// recipe and not the level. Only what makes levels knows what the numbers
// mean; everything else passes a recipe on as it is.
struct Recipe {
    std::string kind;
    std::vector<std::int64_t> with;

    bool operator==(const Recipe&) const = default;
};

// The first dungeon; a dungeon made by rule from a seed, in an envelope of
// so many columns eastwards, floors, and columns southwards; a made-up
// stretch of land drawn in so many sizes of block; and the land of the map
// of the world, level everywhere or as the map makes it, round `start`,
// in blocks of `block` cells drawn in `levels` sizes.
[[nodiscard]] Recipe first_dungeon_recipe();
[[nodiscard]] Recipe made_dungeon_recipe(std::uint64_t seed, world::Cell shape);
[[nodiscard]] Recipe trial_land_recipe(int levels);
[[nodiscard]] Recipe world_recipe(bool level, world::Cell start, int block, int levels);

// A level, and the land of a map that its own land is made from, if it is:
// that has to be kept for as long as the level is.
struct Level {
    world::Dungeon level;
    std::shared_ptr<const world::MapLand> map;
};

// Makes the level a recipe is of, with the map of the world read from
// `map_path` if it is made from one. Nothing if the recipe is of no kind
// there is, or its numbers will not do, or the map cannot be read.
[[nodiscard]] std::optional<Level> make_level(const Recipe& recipe, const std::string& map_path);

} // namespace game
