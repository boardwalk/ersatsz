#pragma once

#include "sim/body.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

// Capsules that scripts describe, for hit shapes and for bodies.
namespace sim {

[[nodiscard]] bool is_valid(const Capsule& capsule);

struct CapsuleShape {
    JPH::Ref<JPH::Shape> shape; // upright, around its middle
    JPH::Vec3 middle;
    JPH::Quat turn;
};

[[nodiscard]] CapsuleShape make_capsule_shape(const Capsule& capsule);

// For the physics engine, which measures it from the body's position. One that nothing touches
// becomes a tiny ball.
[[nodiscard]] JPH::Ref<JPH::Shape> make_body_shape(const Capsule& capsule);

} // namespace sim
