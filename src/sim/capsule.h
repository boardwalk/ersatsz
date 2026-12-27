#pragma once

#include "sim/body.h"
#include "sim/ids.h"
#include "sim/object.h"
#include "sim/objects.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <optional>

// Capsules that scripts describe, for hit shapes and for bodies.
namespace sim {

[[nodiscard]] bool is_valid(const Capsule& capsule);

// Reads `kBodyFrom` and the values with it. Returns nothing if one of them is missing or
// has the wrong type.
[[nodiscard]] std::optional<Capsule> read_body_capsule(const Objects& objects, ObjectId id);

struct CapsuleShape {
    JPH::Ref<JPH::Shape> shape; // upright, around its middle
    JPH::Vec3 middle;
    JPH::Quat turn;
};

[[nodiscard]] CapsuleShape make_capsule_shape(const Capsule& capsule);

} // namespace sim
