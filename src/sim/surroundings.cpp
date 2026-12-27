#include "sim/surroundings.h"

#include "sim/object.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>
#include <variant>

namespace sim {

namespace {

template <typename T> const T* find_value_of(const Object& object, std::string_view name) {
    const Value* value = find_value(object.values, name);
    return value != nullptr ? std::get_if<T>(value) : nullptr;
}

// Scripts can give any number. The sine of a huge one is not the same on every
// machine, so this stays within one full turn.
float convert_to_turn(const double* radians) {
    if (radians == nullptr || !std::isfinite(*radians)) {
        return 0.0F;
    }
    return static_cast<float>(std::fmod(*radians, 2.0 * std::numbers::pi));
}

// Makes it level and one metre long. Without a direction, it is east.
world::Vec3 convert_to_facing(const world::Vec3* way) {
    if (way != nullptr) {
        const float length = std::sqrt((way->x * way->x) + (way->z * way->z));
        if (length > 1.0e-3F && std::isfinite(length)) {
            return {way->x / length, 0.0F, way->z / length};
        }
    }
    return {1.0F, 0.0F, 0.0F};
}

} // namespace

std::optional<world::Portal> make_portal(const Object& object) {
    const auto* leads_to = find_value_of<world::Position>(object, kLeadsTo);
    if (leads_to == nullptr) {
        return std::nullopt;
    }
    return world::Portal{
        .position = object.position,
        .facing = convert_to_facing(find_value_of<world::Vec3>(object, kFacing)),
        .to = *leads_to,
        .turn = convert_to_turn(find_value_of<double>(object, kTurn)),
    };
}

Surroundings find_surroundings_among(std::vector<const Object*> objects) {
    std::ranges::sort(objects, {}, &Object::id);
    Surroundings surroundings;
    for (const Object* object : objects) {
        if (const auto* size = find_value_of<world::Vec3>(*object, kBox)) {
            surroundings.boxes.push_back(
                {.id = object->id, .corner = object->position, .size = *size});
        }
        if (const std::optional<world::Portal> portal = make_portal(*object)) {
            surroundings.portals.push_back(*portal);
        }
    }
    return surroundings;
}

} // namespace sim
