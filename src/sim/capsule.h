#pragma once

#include "sim/ids.h"
#include "sim/object.h"
#include "sim/objects.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <optional>
#include <string_view>

// Capsules that scripts describe with values, for hit shapes and for bodies.
namespace sim {

// Around the line between two offsets from an object's position.
struct Capsule {
    world::Vec3 from;
    world::Vec3 to;
    float radius = 0.0F;
};

// The names of the values that describe one.
struct CapsuleNames {
    std::string_view from;
    std::string_view to;
    std::string_view radius;
};

inline constexpr CapsuleNames kHitCapsule{.from = kHitFrom, .to = kHitTo, .radius = kHitRadius};
inline constexpr CapsuleNames kBodyCapsule{.from = kBodyFrom, .to = kBodyTo, .radius = kBodyRadius};

// Returns nothing if one of the values is missing or has the wrong type.
[[nodiscard]] std::optional<Capsule> read_capsule(const Objects& objects, ObjectId id,
                                                  const CapsuleNames& names);

struct CapsuleShape {
    JPH::Ref<JPH::Shape> shape; // upright, around its middle
    JPH::Vec3 middle;
    JPH::Quat turn;
};

[[nodiscard]] CapsuleShape make_capsule_shape(const Capsule& capsule);

} // namespace sim
