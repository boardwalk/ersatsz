#include "game/seam.h"

#include "game/level.h"

#include <optional>
#include <utility>

namespace game {

std::unique_ptr<FollowerWorld> create_follower_world(const session::HostMessage& message) {
    const auto* world = std::get_if<WorldInfo>(&message);
    return world != nullptr
               ? std::make_unique<FollowerWorld>(world->level, world->scripts,
                                                 world->scripts_version,
                                                 timing::TickRate(world->ticks_per_second))
               : nullptr;
}

void prepare_follower_world(FollowerWorld& world, const session::HostMessage& message) {
    if (const auto* coming = std::get_if<ScriptsComing>(&message)) {
        world.add_scripts(coming->version, coming->scripts);
    }
}

bool can_encode(const session::HostMessage& message) {
    const auto* world = std::get_if<WorldInfo>(&message);
    return world == nullptr || !world->recipe.kind.empty();
}

MessageRestorer::MessageRestorer(std::string map_path) : map_path_(std::move(map_path)) {}

bool MessageRestorer::restore(session::HostMessage& message) {
    if (auto* world = std::get_if<WorldInfo>(&message)) {
        std::optional<Level> level = make_level(world->recipe, map_path_, world->scripts);
        if (!level) {
            return false;
        }
        map_ = std::move(level->map);
        world->level = std::move(level->level);
    } else if (const auto* shown = std::get_if<SiteShown>(&message)) {
        return places::is_valid(shown->placement.site);
    }
    return true;
}

} // namespace game
