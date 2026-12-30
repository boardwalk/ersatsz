#pragma once

#include "world/orientation.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>

namespace sim {

[[nodiscard]] inline JPH::Vec3 convert_to_jolt(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

[[nodiscard]] inline world::Vec3 convert_from_jolt(JPH::Vec3 value) {
    return {value.GetX(), value.GetY(), value.GetZ()};
}

[[nodiscard]] inline world::Orientation convert_from_jolt(JPH::Quat value) {
    return {.x = value.GetX(), .y = value.GetY(), .z = value.GetZ(), .w = value.GetW()};
}

[[nodiscard]] inline JPH::Quat convert_to_jolt(world::Orientation value) {
    return {value.x, value.y, value.z, value.w};
}

} // namespace sim
