#include "host/level.h"

#include "host/host.h"
#include "world/land.h"
#include "world/made_dungeon.h"
#include "world/map.h"

#include <bit>
#include <utility>

namespace host {

namespace {

constexpr const char* kFirst = "dungeon";
constexpr const char* kMade = "made";
constexpr const char* kTrial = "land";
constexpr const char* kWorld = "world";

// How high the land of the map is when it is made level, in metres above
// the sea.
constexpr std::int16_t kLevelLand = 100;

std::optional<Level> made_dungeon(const std::vector<std::int64_t>& with) {
    if (with.size() != 4) {
        return std::nullopt;
    }
    const auto seed = std::bit_cast<std::uint64_t>(with[0]);
    const world::Cell shape(static_cast<std::int32_t>(with[1]), static_cast<std::int32_t>(with[2]),
                            static_cast<std::int32_t>(with[3]));
    if (shape.x < 2 || shape.y < 5 || shape.z < 1 || shape.y > world::kMostEnvelopeFloors) {
        return std::nullopt;
    }
    // Where the first dungeon is, for no reason but to be somewhere.
    const world::Cell size(shape.x * world::kColumnCells, shape.y * world::kFloorCells,
                           shape.z * world::kColumnCells);
    const world::Box envelope = {.low = world::kFirstDungeonBase, .size = size};
    return Level{.level = world::made_dungeon(seed, envelope).dungeon, .map = nullptr};
}

std::optional<Level> world_land(const std::vector<std::int64_t>& with,
                                const std::string& map_path) {
    if (with.size() != 5) {
        return std::nullopt;
    }
    std::optional<world::Map> read = world::load_map(map_path.c_str());
    if (!read || !world::makes_land(*read)) {
        return std::nullopt;
    }
    if (with[0] != 0) {
        read = world::flattened(std::move(*read), kLevelLand);
    }
    auto map = std::make_shared<const world::MapLand>(std::move(*read));
    const world::Cell start(static_cast<std::int32_t>(with[1]), 0,
                            static_cast<std::int32_t>(with[2]));
    world::Dungeon level =
        world::mapped_land(*map, start, kLandReach, static_cast<std::int32_t>(with[3]),
                           static_cast<std::int32_t>(with[4]));
    if (!level.land) {
        return std::nullopt;
    }
    return Level{.level = std::move(level), .map = std::move(map)};
}

} // namespace

Recipe first_dungeon_recipe() {
    return {.kind = kFirst, .with = {}};
}

Recipe made_dungeon_recipe(std::uint64_t seed, world::Cell shape) {
    return {.kind = kMade, .with = {std::bit_cast<std::int64_t>(seed), shape.x, shape.y, shape.z}};
}

Recipe trial_land_recipe(int levels) {
    return {.kind = kTrial, .with = {levels}};
}

Recipe world_recipe(bool level, world::Cell start, int block, int levels) {
    return {.kind = kWorld, .with = {level ? 1 : 0, start.x, start.z, block, levels}};
}

std::optional<Level> make_level(const Recipe& recipe, const std::string& map_path) {
    if (recipe.kind == kFirst && recipe.with.empty()) {
        return Level{.level = world::first_dungeon(world::kFirstDungeonBase), .map = nullptr};
    }
    if (recipe.kind == kMade) {
        return made_dungeon(recipe.with);
    }
    if (recipe.kind == kTrial && recipe.with.size() == 1) {
        // Three kilometres east of home and one south, for no reason but to
        // be somewhere.
        const auto levels = static_cast<std::int32_t>(recipe.with[0]);
        return Level{
            .level = world::trial_land(world::Cell(6000, 0, 2000), levels == 1 ? 192 : kLandReach,
                                       world::kLandBlock, levels),
            .map = nullptr,
        };
    }
    if (recipe.kind == kWorld) {
        return world_land(recipe.with, map_path);
    }
    return std::nullopt;
}

} // namespace host
