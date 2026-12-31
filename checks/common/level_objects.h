#pragma once

#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <variant>
#include <vector>

// Returns nothing if the object does not have the value, or it has another type.
template <typename T>
[[nodiscard]] const T* find_object_value(const world::LevelObject& object, std::string_view name) {
    const auto found =
        std::ranges::find(object.values, name, [](const auto& each) { return each.first; });
    return found != object.values.end() ? std::get_if<T>(&found->second) : nullptr;
}

[[nodiscard]] inline std::vector<world::Portal> find_portals(const world::Level& level) {
    std::vector<world::Portal> portals;
    for (const world::LevelObject& object : level.objects) {
        const auto* leads_to = find_object_value<world::Position>(object, "leads_to");
        const auto* exit = find_object_value<world::Orientation>(object, "exit_orientation");
        if (object.kind == "portal" && leads_to != nullptr) {
            portals.push_back({
                .position = object.position,
                .orientation = object.orientation,
                .to = *leads_to,
                .turn = exit != nullptr ? *exit * world::invert(object.orientation)
                                        : world::Orientation(),
            });
        }
    }
    return portals;
}

// Counts the level's pieces that a point is inside.
[[nodiscard]] inline std::ptrdiff_t count_solid_at(const world::Level& level,
                                                   const world::Position& point) {
    return std::ranges::count_if(level.pieces, [&point](const world::Piece& piece) {
        const world::Vec3 at =
            world::rotate_back(piece.rotation, world::get_offset(piece.position, point));
        const world::Vec3 size = piece.size;
        return at.x > 0.0F && at.x < size.x && at.z > 0.0F && at.z < size.z && at.y > 0.0F &&
               at.y < world::get_top_height(piece, at.x, at.z);
    });
}
