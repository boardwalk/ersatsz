#include "sim/surroundings.h"

#include "sim/object.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>
#include <variant>

namespace sim {

namespace {

template <typename T> const T* find_value_of(const Object& object, std::string_view name) {
    const Value* value = find_value(object.values, name);
    return value != nullptr ? std::get_if<T>(value) : nullptr;
}

// Scripts can give any number.
std::uint8_t convert_to_quarter_turns(const double* number) {
    if (number == nullptr || !(std::abs(*number) < 1.0e9)) {
        return 0;
    }
    const double turns = std::fmod(std::floor(*number), 4.0);
    return static_cast<std::uint8_t>(turns < 0.0 ? turns + 4.0 : turns);
}

} // namespace

std::optional<world::Portal> make_portal(const Object& object) {
    const auto* leads_to = find_value_of<world::Position>(object, kLeadsTo);
    if (leads_to == nullptr) {
        return std::nullopt;
    }
    const auto* way = find_value_of<world::Vec3>(object, kFacing);
    // It is the same from both sides.
    const bool faces_east = way == nullptr || std::abs(way->x) >= std::abs(way->z);
    return world::Portal{
        .position = object.position,
        .facing = faces_east ? std::uint8_t{0} : std::uint8_t{1},
        .to = *leads_to,
        .quarter_turns = convert_to_quarter_turns(find_value_of<double>(object, kQuarterTurns)),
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
