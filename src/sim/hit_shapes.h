#pragma once

#include "sim/capsule.h"
#include "sim/ids.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <map>
#include <vector>

namespace sim {

// The hit shapes of the objects in one physics system. Their bodies are never
// added to its world, so nothing collides with them.
class HitShapes {
public:
    explicit HitShapes(JPH::PhysicsSystem& physics) : physics_(physics) {}

    void clear();
    // `at` is the object's position in the physics system.
    void add(ObjectId id, const Capsule& capsule, JPH::RVec3Arg at);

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
