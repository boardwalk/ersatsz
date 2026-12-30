#pragma once

#include "sim/ids.h"
#include "sim/objects.h"
#include "world/level.h"
#include "world/position.h"

#include <functional>
#include <optional>
#include <vector>

// The objects that matter to nearby bodies: solid boxes, and portals (kLeadsTo in
// sim/object.h).
namespace sim {

struct SolidBox {
    ObjectId id;
    world::Position position;
    world::Orientation orientation;
    BodyBox box;

    bool operator==(const SolidBox&) const = default;
};

// The objects near a column that matter to the bodies in it, lowest id first.
struct Surroundings {
    std::vector<SolidBox> boxes;
    std::vector<world::Portal> portals;
};

// Returns nothing if the object is not a portal.
[[nodiscard]] std::optional<world::Portal> make_portal(const Object& object);

[[nodiscard]] Surroundings find_surroundings_among(
    std::vector<const Object*> objects,
    const std::function<std::optional<BodyShape>(const Object&)>& find_body_shape);

} // namespace sim
