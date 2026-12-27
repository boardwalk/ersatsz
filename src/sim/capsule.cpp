#include "sim/capsule.h"

#include "sim/convert.h"

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <cmath>
#include <variant>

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

std::optional<Capsule> read_body_capsule(const Objects& objects, ObjectId id) {
    const Value* const from = objects.get_value(id, kBodyFrom);
    const Value* const to = objects.get_value(id, kBodyTo);
    const Value* const radius = objects.get_value(id, kBodyRadius);
    const auto* start = from != nullptr ? std::get_if<world::Vec3>(from) : nullptr;
    const auto* end = to != nullptr ? std::get_if<world::Vec3>(to) : nullptr;
    const auto* metres = radius != nullptr ? std::get_if<double>(radius) : nullptr;
    if (start == nullptr || end == nullptr || metres == nullptr) {
        return std::nullopt;
    }
    const Capsule capsule{.from = *start, .to = *end, .radius = static_cast<float>(*metres)};
    return is_valid(capsule) ? std::optional(capsule) : std::nullopt;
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

} // namespace sim
