#pragma once

#include "sim/ids.h"
#include "sim/object.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <map>
#include <optional>
#include <vector>

namespace sim {

// A capsule around the line between two offsets from an object's position.
struct HitShape {
    ObjectId id = 0;
    world::Vec3 from;
    world::Vec3 to;
    float radius = 0.0F;
};

// Returns nothing if one of the values is missing or has the wrong type.
[[nodiscard]] std::optional<HitShape> make_hit_shape(ObjectId id, const Value* from,
                                                     const Value* to, const Value* radius);

// The hit shapes of the objects in one physics system. Their bodies are never
// added to its world, so nothing collides with them.
class HitShapes {
public:
    explicit HitShapes(JPH::PhysicsSystem& physics) : physics_(physics) {}

    void clear();
    // `at` is the object's position in the physics system.
    void add(const HitShape& shape, JPH::RVec3Arg at);

    // Returns zero if the body is not a hit shape.
    [[nodiscard]] ObjectId find_object(JPH::BodyID body) const;

    // Returns the others that the object's hit shape touches, lowest id first.
    [[nodiscard]] std::vector<ObjectId>
    find_touched(ObjectId id,
                 const std::map<ObjectId, JPH::Ref<JPH::CharacterVirtual>>& others) const;

private:
    JPH::PhysicsSystem& physics_;
    std::map<ObjectId, JPH::BodyID> bodies_;
};

} // namespace sim
