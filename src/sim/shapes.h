#pragma once

#include "sim/body.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

// The physics engine's shapes for what scripts describe.
namespace sim {

// Measured from the object's position. Something without a size becomes a tiny ball.
[[nodiscard]] JPH::RefConst<JPH::Shape> make_shape(const BodyShape& shape);

// A capsule around a shape, in the world's directions, for whoever needs only its size.
[[nodiscard]] Capsule make_outline(const BodyShape& shape, world::Orientation orientation);

} // namespace sim
