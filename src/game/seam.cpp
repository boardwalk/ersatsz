#include "game/seam.h"

#include "game/level.h"
#include "game/object_messages.h"

#include <optional>
#include <utility>

namespace game {

std::unique_ptr<FollowerWorld> create_follower_world(const session::HostMessage& message) {
    const auto* world = std::get_if<WorldInfo>(&message);
    return world != nullptr ? std::make_unique<FollowerWorld>(world->level, load_kinds()) : nullptr;
}

std::unique_ptr<FollowerWorld> create_follower_world(const session::HostMessage& message,
                                                     sim::Kinds kinds) {
    const auto* world = std::get_if<WorldInfo>(&message);
    return world != nullptr ? std::make_unique<FollowerWorld>(world->level, std::move(kinds))
                            : nullptr;
}

bool can_encode(const session::HostMessage& message) {
    const auto* world = std::get_if<WorldInfo>(&message);
    return world == nullptr || !world->recipe.kind.empty();
}

MessageRestorer::MessageRestorer(std::string map_path) : map_path_(std::move(map_path)) {}

bool MessageRestorer::restore(session::HostMessage& message) {
    if (auto* world = std::get_if<WorldInfo>(&message)) {
        std::optional<Level> level = make_level(world->recipe, map_path_);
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
