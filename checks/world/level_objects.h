#pragma once

#include "dungeon/generator.h"
#include "dungeon/plan.h"
#include "world/level.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
        const auto* facing = find_object_value<world::Vec3>(object, "facing");
        if (object.kind == "portal" && leads_to != nullptr && facing != nullptr) {
            portals.push_back({
                .position = object.position,
                .facing = std::abs(facing->x) > 0.5F ? std::uint8_t{0} : std::uint8_t{1},
                .to = *leads_to,
            });
        }
    }
    return portals;
}

// Returns true if every room but the start has a spawner. The spaces start with
// the rooms.
[[nodiscard]] inline bool has_spawners(const dungeon::GeneratedDungeon& made) {
    for (std::size_t room = 0; room < made.plan.rooms.size(); ++room) {
        const bool found =
            std::ranges::any_of(made.level.objects, [&](const world::LevelObject& object) {
                return object.kind == "spawner" &&
                       world::is_inside(made.level.spaces.at(room),
                                        world::add_offset(object.position, {0.0F, 0.8F, 0.0F}));
            });
        if (found == (room == dungeon::kStartRoom)) {
            return false;
        }
    }
    return true;
}
