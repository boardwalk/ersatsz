#include "sim/shapes.h"

#include "sim/convert.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <variant>

namespace sim {

namespace {

constexpr float kTiny = 0.01F; // metres

JPH::RefConst<JPH::Shape> move_shape(const JPH::Shape* shape, JPH::Vec3 middle, JPH::Quat turn) {
    if (middle == JPH::Vec3::sZero() && turn == JPH::Quat::sIdentity()) {
        return shape;
    }
    return JPH::RotatedTranslatedShapeSettings(middle, turn, shape).Create().Get();
}

struct ShapeMaker {
    JPH::RefConst<JPH::Shape> operator()(const Sphere& sphere) const {
        return move_shape(new JPH::SphereShape(std::max(sphere.radius, kTiny)),
                          convert_to_jolt(sphere.middle), JPH::Quat::sIdentity());
    }
    JPH::RefConst<JPH::Shape> operator()(const Capsule& capsule) const {
        // Jolt does not allow a capsule without a length.
        constexpr float kShortest = 0.001F;
        const float radius = std::max(capsule.radius, kTiny);
        const JPH::Vec3 along = convert_to_jolt(capsule.to - capsule.from);
        const float length = along.Length();
        const JPH::Vec3 middle = convert_to_jolt((capsule.from + capsule.to) * 0.5F);
        if (length < kShortest) {
            return move_shape(new JPH::SphereShape(radius), middle, JPH::Quat::sIdentity());
        }
        return move_shape(new JPH::CapsuleShape(length * 0.5F, radius), middle,
                          JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), along / length));
    }
    JPH::RefConst<JPH::Shape> operator()(const BodyBox& box) const {
        const JPH::Vec3 half =
            JPH::Vec3::sMax(convert_to_jolt(box.size * 0.5F), JPH::Vec3::sReplicate(kTiny));
        // Jolt rounds the edges of a box by this much.
        const float rounding = std::min(JPH::cDefaultConvexRadius, half.ReduceMin());
        return move_shape(new JPH::BoxShape(half, rounding), convert_to_jolt(box.middle),
                          JPH::Quat::sIdentity());
    }
};

struct OutlineMaker {
    world::Orientation orientation;

    Capsule operator()(const Sphere& sphere) const {
        const world::Vec3 middle = world::rotate(orientation, sphere.middle);
        return {.from = middle, .to = middle, .radius = sphere.radius};
    }
    Capsule operator()(const Capsule& capsule) const {
        return rotate(orientation, capsule);
    }
    Capsule operator()(const BodyBox& box) const {
        const world::Vec3 middle = world::rotate(orientation, box.middle);
        return {
            .from = middle,
            .to = middle,
            .radius = convert_to_jolt(box.size).Length() * 0.5F,
        };
    }
};

} // namespace

JPH::RefConst<JPH::Shape> make_shape(const BodyShape& shape) {
    return std::visit(ShapeMaker(), shape);
}

Capsule make_outline(const BodyShape& shape, world::Orientation orientation) {
    return std::visit(OutlineMaker{orientation}, shape);
}

} // namespace sim
