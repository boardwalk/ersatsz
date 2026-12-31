#include "sim/surroundings.h"

#include "sim/object.h"

#include <algorithm>
#include <variant>

namespace sim {

std::optional<world::Portal> make_portal(const Object& object) {
    const auto* leads_to = std::get_if<world::Position>(find_value(object.values, kLeadsTo));
    if (leads_to == nullptr) {
        return std::nullopt;
    }
    const auto* exit = std::get_if<world::Orientation>(find_value(object.values, kExitOrientation));
    return world::Portal{
        .position = object.position,
        .orientation = object.orientation,
        .to = *leads_to,
        .turn = exit != nullptr ? *exit * world::invert(object.orientation) : world::Orientation(),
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
