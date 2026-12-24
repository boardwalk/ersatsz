#include "sim/hit_shapes.h"

#include "sim/convert.h"

#include "physics/layers.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <variant>

namespace sim {

namespace {

bool is_finite(world::Vec3 offset) {
    return std::isfinite(offset.x) && std::isfinite(offset.y) && std::isfinite(offset.z);
}

} // namespace

std::optional<HitShape> make_hit_shape(ObjectId id, const Value* from, const Value* to,
                                       const Value* radius) {
    const auto* start = from != nullptr ? std::get_if<world::Vec3>(from) : nullptr;
    const auto* end = to != nullptr ? std::get_if<world::Vec3>(to) : nullptr;
    const auto* metres = radius != nullptr ? std::get_if<double>(radius) : nullptr;
    if (start == nullptr || end == nullptr || metres == nullptr || !is_finite(*start) ||
        !is_finite(*end) || !std::isfinite(*metres) || *metres <= 0.0) {
        return std::nullopt;
    }
    return HitShape{.id = id, .from = *start, .to = *end, .radius = static_cast<float>(*metres)};
}

void HitShapes::clear() {
    for (const auto& [id, body] : bodies_) {
        physics_.GetBodyInterface().DestroyBody(body);
    }
    bodies_.clear();
}

void HitShapes::add(const HitShape& shape, JPH::RVec3Arg at) {
    // Jolt does not allow a capsule without a length.
    constexpr float kShortest = 0.001F;
    const JPH::Vec3 along = convert_to_jolt(shape.to - shape.from);
    const float length = along.Length();
    const bool is_ball = length < kShortest;
    const JPH::Ref<JPH::Shape> made =
        is_ball ? static_cast<JPH::Shape*>(new JPH::SphereShape(shape.radius))
                : new JPH::CapsuleShape(length * 0.5F, shape.radius);
    const JPH::Quat turn =
        is_ball ? JPH::Quat::sIdentity() : JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), along / length);
    const JPH::Vec3 middle = convert_to_jolt((shape.from + shape.to) * 0.5F);
    JPH::BodyCreationSettings settings(made, at + middle, turn, JPH::EMotionType::Static,
                                       physics::kLayerStill);
    settings.mIsSensor = true;
    // Counts down from the last id, because the ground and solid objects count
    // up from the first.
    const std::uint32_t body_id =
        physics_.GetMaxBodies() - 1U - static_cast<std::uint32_t>(bodies_.size());
    const JPH::Body* body =
        physics_.GetBodyInterface().CreateBodyWithID(physics::make_body_id(body_id), settings);
    if (body == nullptr) {
        throw std::runtime_error("a partition has too many hit shapes");
    }
    bodies_.emplace(shape.id, body->GetID());
}

ObjectId HitShapes::find_object(JPH::BodyID body) const {
    const auto found =
        std::ranges::find(bodies_, body, [](const auto& each) { return each.second; });
    return found != bodies_.end() ? found->first : 0;
}

std::vector<ObjectId>
HitShapes::find_touched(ObjectId id,
                        const std::map<ObjectId, JPH::Ref<JPH::CharacterVirtual>>& others) const {
    std::vector<ObjectId> touched;
    const auto found = bodies_.find(id);
    if (found == bodies_.end()) {
        return touched;
    }
    const JPH::BodyLockRead lock(physics_.GetBodyLockInterfaceNoLock(), found->second);
    const JPH::Body& body = lock.GetBody();
    const JPH::AABox bounds = body.GetWorldSpaceBounds();
    for (const auto& [other_id, other] : others) {
        const JPH::Mat44 place = other->GetCenterOfMassTransform().ToMat44();
        if (other_id == id ||
            !bounds.Overlaps(other->GetShape()->GetWorldSpaceBounds(place, JPH::Vec3::sOne()))) {
            continue;
        }
        JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> hit;
        JPH::CollisionDispatch::sCollideShapeVsShape(
            body.GetShape(), other->GetShape(), JPH::Vec3::sOne(), JPH::Vec3::sOne(),
            body.GetCenterOfMassTransform().ToMat44(), place, JPH::SubShapeIDCreator(),
            JPH::SubShapeIDCreator(), JPH::CollideShapeSettings(), hit);
        if (hit.HadHit()) {
            touched.push_back(other_id);
        }
    }
    return touched;
}

} // namespace sim
