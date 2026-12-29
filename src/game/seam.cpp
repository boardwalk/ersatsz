#include "game/seam.h"

#include "game/level.h"

#include <optional>
#include <utility>

namespace game {

std::unique_ptr<FollowerWorld> create_follower_world(const session::HostMessage& message) {
    const auto* world = std::get_if<WorldInfo>(&message);
    return world != nullptr ? std::make_unique<FollowerWorld>(*world) : nullptr;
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
        // Clients only use the first, and each needs a map of 172 MB.
        if (std::exchange(has_world_, true)) {
            return false;
        }
        std::optional<world::Level> level = make_level(world->recipe, map_path_, world->scripts);
        if (!level) {
            return false;
        }
        world->level = std::move(*level);
        world->places = std::make_shared<SharedPlaces>(world->scripts_version, world->scripts,
                                                       world->level.land.value_or(world::Land{}));
    } else if (const auto* shown = std::get_if<PlaceShown>(&message)) {
        return places::is_valid(shown->placement);
    }
    return true;
}

} // namespace game
