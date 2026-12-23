#include "game/seam.h"

#include "game/contents.h"
#include "game/level.h"

#include <exception>
#include <optional>
#include <utility>

namespace game {

std::unique_ptr<Following> begins(const session::Told& told) {
    const auto* world = std::get_if<World>(&told);
    return world != nullptr ? std::make_unique<Following>(world->level, kinds()) : nullptr;
}

std::unique_ptr<Following> begins(const session::Told& told, sim::Kinds kinds) {
    const auto* world = std::get_if<World>(&told);
    return world != nullptr ? std::make_unique<Following>(world->level, std::move(kinds)) : nullptr;
}

bool goes_as_bytes(const session::Told& told) {
    // Nothing that makes a level makes one from no recipe.
    const auto* world = std::get_if<World>(&told);
    return world == nullptr || !world->made_from.kind.empty();
}

Arrival::Arrival(std::string map_path) : map_path_(std::move(map_path)) {}

bool Arrival::arrived(session::Told& told) {
    if (auto* world = std::get_if<World>(&told)) {
        std::optional<Level> made = make_level(world->made_from, map_path_);
        if (!made) {
            return false;
        }
        map_ = std::move(made->map);
        world->level = std::move(made->level);
    } else if (auto* placed = std::get_if<Placed>(&told)) {
        try {
            const places::PlacedSite& told_of = placed->site;
            placed->site = told_of.whole
                               ? places::placed(told_of.number, told_of.placement)
                               : places::placed_outside(told_of.number, told_of.placement);
        } catch (const std::exception&) {
            // Its dungeon cannot be made in it: not a site this build
            // places.
            return false;
        }
    }
    return true;
}

} // namespace game
