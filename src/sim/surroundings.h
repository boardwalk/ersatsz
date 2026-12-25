#pragma once

#include "sim/ids.h"
#include "sim/objects.h"
#include "world/level.h"
#include "world/position.h"

#include <optional>
#include <vector>

// The objects that matter to nearby bodies because of their values: solid boxes
// and portals (kBox and kLeadsTo in sim/object.h).
namespace sim {

struct SolidBox {
    ObjectId id = 0;
    world::Position corner;
    world::Vec3 size;

    bool operator==(const SolidBox& other) const {
        return id == other.id && corner.sector == other.corner.sector &&
               corner.offset == other.corner.offset && size == other.size;
    }
};

// The objects near a column that matter to the bodies in it, lowest id first.
struct Surroundings {
    std::vector<SolidBox> boxes;
    std::vector<world::Portal> portals;
};

// Returns nothing if the object is not a portal.
[[nodiscard]] std::optional<world::Portal> make_portal(const Object& object);

[[nodiscard]] Surroundings find_surroundings_among(std::vector<const Object*> objects);

} // namespace sim
