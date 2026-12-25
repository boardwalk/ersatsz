#pragma once

#include "world/level.h"

#include <algorithm>
#include <cmath>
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
