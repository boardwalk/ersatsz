#include "game/level.h"

#include "world/land.h"
#include "world/made_dungeon.h"
#include "world/map.h"

#include <bit>
#include <utility>

namespace game {

namespace {

constexpr const char* kFirst = "dungeon";
constexpr const char* kMade = "made";
constexpr const char* kTrial = "land";
constexpr const char* kWorld = "world";

// How high the land of the map is when it is made level, in metres above
// the sea.
constexpr std::int16_t kLevelLand = 100;

// Whether a number a recipe gives is one of these, which a level is made
// with: a recipe comes from another machine, and nothing is made from one
// that asks for what this build does not make.
bool within(std::int64_t given, std::int64_t least, std::int64_t most) {
    return given >= least && given <= most;
}

std::optional<Level> made_dungeon(const std::vector<std::int64_t>& with) {
    if (with.size() != 4 || !within(with[1], 2, world::kMostEnvelopeColumns) ||
        !within(with[2], 5, world::kMostEnvelopeFloors) ||
        !within(with[3], 1, world::kMostEnvelopeColumns)) {
        return std::nullopt;
    }
    const auto seed = std::bit_cast<std::uint64_t>(with[0]);
    const world::Cell shape(static_cast<std::int32_t>(with[1]), static_cast<std::int32_t>(with[2]),
                            static_cast<std::int32_t>(with[3]));
    // Where the first dungeon is, for no reason but to be somewhere.
    const world::Cell size(shape.x * world::kColumnCells, shape.y * world::kFloorCells,
                           shape.z * world::kColumnCells);
    const world::Box envelope = {.low = world::kFirstDungeonBase, .size = size};
    return Level{.level = world::made_dungeon(seed, envelope).dungeon, .map = nullptr};
}

std::optional<Level> world_land(const std::vector<std::int64_t>& with,
                                const std::string& map_path) {
    // Somewhere in the world, with blocks of a size and as many sizes of
    // them as land is made with.
    constexpr std::int64_t kHalfWorld =
        std::int64_t{world::kWorldSectors / 2} * world::kSectorCells;
    constexpr std::int64_t kBiggestBlock = 16;
    if (with.size() != 5 || !within(with[1], -kHalfWorld, kHalfWorld) ||
        !within(with[2], -kHalfWorld, kHalfWorld) || !within(with[3], 1, kBiggestBlock) ||
        !within(with[4], 1, world::kMostLandLevels)) {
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
    if (recipe.kind == kTrial && recipe.with.size() == 1 &&
        within(recipe.with[0], 1, world::kMostLandLevels)) {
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

} // namespace game
