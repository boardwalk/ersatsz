#include "sim/hit_shapes.h"

#include "physics/layers.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>

#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace sim {

void HitShapes::clear() {
    for (const auto& [id, body] : bodies_) {
        physics_.GetBodyInterface().DestroyBody(body);
    }
    bodies_.clear();
}

void HitShapes::add(ObjectId id, const Capsule& capsule, JPH::RVec3Arg at) {
    const CapsuleShape made = make_capsule_shape(capsule);
    JPH::BodyCreationSettings settings(made.shape, at + made.middle, made.turn,
                                       JPH::EMotionType::Static, physics::kLayerStill);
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
    bodies_.emplace(id, body->GetID());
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
