#include "sim/capsule.h"

#include "sim/convert.h"

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <cmath>

namespace sim {

namespace {

bool is_finite(world::Vec3 offset) {
    return std::isfinite(offset.x) && std::isfinite(offset.y) && std::isfinite(offset.z);
}

} // namespace

bool is_valid(const Capsule& capsule) {
    return is_finite(capsule.from) && is_finite(capsule.to) && std::isfinite(capsule.radius) &&
           capsule.radius > 0.0F;
}

CapsuleShape make_capsule_shape(const Capsule& capsule) {
    // Jolt does not allow a capsule without a length.
    constexpr float kShortest = 0.001F;
    const JPH::Vec3 along = convert_to_jolt(capsule.to - capsule.from);
    const float length = along.Length();
    const JPH::Vec3 middle = convert_to_jolt((capsule.from + capsule.to) * 0.5F);
    if (length < kShortest) {
        return {
            .shape = new JPH::SphereShape(capsule.radius),
            .middle = middle,
            .turn = JPH::Quat::sIdentity(),
        };
    }
    return {
        .shape = new JPH::CapsuleShape(length * 0.5F, capsule.radius),
        .middle = middle,
        .turn = JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), along / length),
    };
}

JPH::Ref<JPH::Shape> make_body_shape(const Capsule& capsule) {
    constexpr float kTiny = 0.01F; // metres
    Capsule solid = capsule;
    solid.radius = std::max(capsule.radius, kTiny);
    if (capsule.radius <= 0.0F) {
        solid.to = solid.from;
    }
    const CapsuleShape made = make_capsule_shape(solid);
    return JPH::RotatedTranslatedShapeSettings(made.middle, made.turn, made.shape).Create().Get();
}

} // namespace sim
