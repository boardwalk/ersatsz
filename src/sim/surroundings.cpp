#include "sim/surroundings.h"

#include "sim/object.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <variant>

namespace sim {

namespace {

// Scripts can give any number. The sine of a huge one is not the same on every
// machine, so this stays within one full turn.
float convert_to_turn(const double* radians) {
    if (radians == nullptr || !std::isfinite(*radians)) {
        return 0.0F;
    }
    return static_cast<float>(std::fmod(*radians, 2.0 * std::numbers::pi));
}

} // namespace

std::optional<world::Portal> make_portal(const Object& object) {
    const auto* leads_to = std::get_if<world::Position>(find_value(object.values, kLeadsTo));
    if (leads_to == nullptr) {
        return std::nullopt;
    }
    return world::Portal{
        .position = object.position,
        .facing = world::get_level_forward(object.orientation),
        .to = *leads_to,
        .turn = convert_to_turn(std::get_if<double>(find_value(object.values, kTurn))),
    };
}

Surroundings find_surroundings_among(
    std::vector<const Object*> objects,
    const std::function<std::optional<BodyDescription>(const Object&)>& find_description) {
    std::ranges::sort(objects, {}, &Object::id);
    Surroundings surroundings;
    for (const Object* object : objects) {
        const std::optional<BodyDescription> description = find_description(*object);
        if (description && description->motion == Motion::Still && description->is_solid) {
            surroundings.bodies.push_back({
                .id = object->id,
                .position = object->position,
                .orientation = object->orientation,
                .description = *description,
            });
        }
        if (const std::optional<world::Portal> portal = make_portal(*object)) {
            surroundings.portals.push_back(*portal);
        }
    }
    return surroundings;
}

} // namespace sim
