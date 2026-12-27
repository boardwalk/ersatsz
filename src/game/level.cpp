#include "game/level.h"
#include "dungeon/first.h"

#include "dungeon/generator.h"
#include "land/land.h"
#include "land/map.h"

#include <bit>
#include <utility>

namespace game {

namespace {

constexpr const char* kFirstDungeon = "dungeon";
constexpr const char* kGeneratedDungeon = "made";
constexpr const char* kTrialLand = "land";
constexpr const char* kWorld = "world";

// In metres above the sea.
constexpr std::int16_t kFlatLandHeight = 100;

// Recipes come from other machines, so every number is checked.
bool is_between(std::int64_t given, std::int64_t least, std::int64_t most) {
    return given >= least && given <= most;
}

std::optional<Level> make_generated_dungeon(const Recipe& recipe,
                                            const script::SharedScripts& scripts) {
    const dungeon::Generator dungeons(scripts);
    const dungeon::Kind* kind = dungeons.find_kind(recipe.dungeon);
    if (recipe.parameters.size() != 1 || kind == nullptr) {
        return std::nullopt;
    }
    const auto seed = std::bit_cast<std::uint64_t>(recipe.parameters[0]);
    const world::Box envelope = dungeon::make_envelope(*kind, dungeon::kFirstDungeonBase);
    return Level{
        .level = dungeons.generate(kind->name, seed, envelope).level,
        .map = nullptr,
    };
}

std::optional<Level> make_world_land(const std::vector<std::int64_t>& with,
                                     const std::string& map_path) {
    constexpr std::int64_t kHalfWorld =
        std::int64_t{world::kWorldSectors / 2} * world::kSectorCells;
    constexpr std::int64_t kBiggestBlock = 16;
    if (with.size() != 5 || !is_between(with[1], -kHalfWorld, kHalfWorld) ||
        !is_between(with[2], -kHalfWorld, kHalfWorld) || !is_between(with[3], 1, kBiggestBlock) ||
        !is_between(with[4], 1, land::kMaxLandLevels)) {
        return std::nullopt;
    }
    std::optional<land::Map> read = land::load_map(map_path.c_str());
    if (!read || !land::can_make_land(*read)) {
        return std::nullopt;
    }
    if (with[0] != 0) {
        read = land::flatten(std::move(*read), kFlatLandHeight);
    }
    auto map = std::make_shared<const land::MapLand>(std::move(*read));
    const world::Cell start(static_cast<std::int32_t>(with[1]), 0,
                            static_cast<std::int32_t>(with[2]));
    world::Level level =
        land::make_map_level(*map, start, kLandReach, static_cast<std::int32_t>(with[3]),
                             static_cast<std::int32_t>(with[4]));
    if (!level.land) {
        return std::nullopt;
    }
    return Level{.level = std::move(level), .map = std::move(map)};
}

} // namespace

Recipe make_first_dungeon_recipe() {
    return {.kind = kFirstDungeon, .parameters = {}, .dungeon = {}};
}

Recipe make_generated_dungeon_recipe(std::string kind, std::uint64_t seed) {
    return {
        .kind = kGeneratedDungeon,
        .parameters = {std::bit_cast<std::int64_t>(seed)},
        .dungeon = std::move(kind),
    };
}

Recipe make_trial_land_recipe(int levels) {
    return {.kind = kTrialLand, .parameters = {levels}, .dungeon = {}};
}

Recipe make_world_recipe(bool level, world::Cell start, int block, int levels) {
    return {
        .kind = kWorld,
        .parameters = {level ? 1 : 0, start.x, start.z, block, levels},
        .dungeon = {},
    };
}

std::optional<Level> make_level(const Recipe& recipe, const std::string& map_path,
                                const script::SharedScripts& scripts) {
    if (recipe.kind == kFirstDungeon && recipe.parameters.empty()) {
        return Level{
            .level = dungeon::make_first_dungeon(dungeon::kFirstDungeonBase),
            .map = nullptr,
        };
    }
    if (recipe.kind == kGeneratedDungeon) {
        return make_generated_dungeon(recipe, scripts);
    }
    if (recipe.kind == kTrialLand && recipe.parameters.size() == 1 &&
        is_between(recipe.parameters[0], 1, land::kMaxLandLevels)) {
        // An arbitrary position.
        const auto levels = static_cast<std::int32_t>(recipe.parameters[0]);
        return Level{
            .level =
                land::make_trial_level(world::Cell(6000, 0, 2000), levels == 1 ? 192 : kLandReach,
                                       land::kLandBlock, levels),
            .map = nullptr,
        };
    }
    if (recipe.kind == kWorld) {
        return make_world_land(recipe.parameters, map_path);
    }
    return std::nullopt;
}

} // namespace game
