#pragma once

#include "sim/ids.h"
#include "sim/objects.h"
#include "world/level.h"
#include "world/position.h"

#include <functional>
#include <optional>
#include <vector>

// The objects that matter to nearby bodies: those with bodies that stand still, and portals
// (kLeadsTo in sim/object.h).
namespace sim {

struct StillBody {
    ObjectId id;
    world::Position position;
    world::Orientation orientation;
    BodyDescription description;

    bool operator==(const StillBody&) const = default;
};

// The objects near a column that matter to the bodies in it, lowest id first.
struct Surroundings {
    std::vector<StillBody> bodies;
    std::vector<world::Portal> portals;
};

// Returns nothing if the object is not a portal.
[[nodiscard]] std::optional<world::Portal> make_portal(const Object& object);

[[nodiscard]] Surroundings find_surroundings_among(
    std::vector<const Object*> objects,
    const std::function<std::optional<BodyDescription>(const Object&)>& find_description);

} // namespace sim
