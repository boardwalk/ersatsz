#include "sim/queries.h"

#include "sim/convert.h"

#include "physics/layers.h"
#include "sim/shapes.h"

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace sim {

namespace {

class BroadPhaseTargets final : public JPH::BroadPhaseLayerFilter {
public:
    explicit BroadPhaseTargets(Queries::Targets targets) : targets_(targets) {}
    [[nodiscard]] bool ShouldCollide(JPH::BroadPhaseLayer layer) const override {
        return targets_ == Queries::Targets::Solid ||
               (layer == physics::kBroadPhaseStill) == (targets_ == Queries::Targets::Still);
    }

private:
    Queries::Targets targets_;
};
class LayerTargets final : public JPH::ObjectLayerFilter {
public:
    explicit LayerTargets(Queries::Targets targets) : targets_(targets) {}
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer) const override {
        return (layer == physics::kLayerStill && targets_ != Queries::Targets::Moving) ||
               (layer == physics::kLayerMoving && targets_ != Queries::Targets::Still);
    }

private:
    Queries::Targets targets_;
};
// Zero for one that nothing can push.
float get_mass(const JPH::Body& body) {
    return body.IsDynamic() ? 1.0F / body.GetMotionProperties()->GetInverseMass() : 0.0F;
}

class OtherObjects final : public JPH::BodyFilter {
public:
    explicit OtherObjects(ObjectId ignored, float lightest = 0.0F)
        : ignored_(ignored), lightest_(lightest) {}
    [[nodiscard]] bool ShouldCollideLocked(const JPH::Body& body) const override {
        return (!ignored_ || body.GetUserData() != ignored_.value) &&
               (lightest_ <= 0.0F || !body.IsDynamic() || get_mass(body) >= lightest_);
    }

private:
    ObjectId ignored_;
    float lightest_;
};

JPH::BodyID get_body(const JPH::RayCastResult& hit) {
    return hit.mBodyID;
}
JPH::BodyID get_body(const JPH::ShapeCastResult& hit) {
    return hit.mBodyID2;
}

// Of several things hit at the same moment, the one with the lowest ids counts. Jolt's own
// collector keeps the one that it finds first, which depends on earlier changes.
template <typename Collector> class FirstHit final : public Collector {
public:
    using Result = Collector::ResultType;

    void AddHit(const Result& result) override {
        const float fraction = result.GetEarlyOutFraction();
        if (hit && make_key(result) >= make_key(*hit)) {
            return;
        }
        hit = result;
        // Still lets in others at the same fraction.
        const float beyond = std::nextafter(fraction, 2.0F);
        if (beyond < this->GetEarlyOutFraction()) {
            this->UpdateEarlyOutFraction(beyond);
        }
    }

    std::optional<Result> hit;

private:
    static auto make_key(const Result& result) {
        return std::tuple(result.GetEarlyOutFraction(),
                          get_body(result).GetIndexAndSequenceNumber(),
                          result.mSubShapeID2.GetValue());
    }
};

// The part of a hit that the physics engine calls the same for rays and shapes.
struct RawHit {
    float fraction = 0.0F;
    JPH::BodyID body;
    JPH::Vec3 point; // from the partition's origin
    JPH::Vec3 normal;
};

} // namespace

std::optional<CastHit> Queries::cast(const world::Position& from, world::Vec3 offset, float radius,
                                     Targets targets, ObjectId ignored, float lightest) const {
    const JPH::Vec3 start = convert_to_jolt(world::get_offset(origin_, from));
    const JPH::Vec3 way = convert_to_jolt(offset);
    const JPH::NarrowPhaseQuery& query = physics_.GetNarrowPhaseQueryNoLock();
    const JPH::BodyLockInterface& bodies = physics_.GetBodyLockInterfaceNoLock();
    std::optional<RawHit> found;
    JPH::RefConst<JPH::Shape> ball;
    if (radius > 0.0F) {
        ball = new JPH::SphereShape(radius);
        FirstHit<JPH::CastShapeCollector> first;
        query.CastShape(JPH::RShapeCast::sFromWorldTransform(ball, JPH::Vec3::sReplicate(1.0F),
                                                             JPH::RMat44::sTranslation(start), way),
                        JPH::ShapeCastSettings(), JPH::RVec3::sZero(), first,
                        BroadPhaseTargets(targets), LayerTargets(targets),
                        OtherObjects(ignored, lightest));
        if (first.hit) {
            found = {
                .fraction = first.hit->mFraction,
                .body = first.hit->mBodyID2,
                .point = first.hit->mContactPointOn2,
                .normal = -first.hit->mPenetrationAxis.NormalizedOr(-JPH::Vec3::sAxisY()),
            };
        }
    } else {
        const JPH::RRayCast ray(start, way);
        FirstHit<JPH::CastRayCollector> first;
        query.CastRay(ray, JPH::RayCastSettings(), first, BroadPhaseTargets(targets),
                      LayerTargets(targets), OtherObjects(ignored, lightest));
        if (first.hit) {
            const JPH::Vec3 point = ray.GetPointOnRay(first.hit->mFraction);
            const JPH::Body* body = bodies.TryGetBody(first.hit->mBodyID);
            found = {
                .fraction = first.hit->mFraction,
                .body = first.hit->mBodyID,
                .point = point,
                .normal = body->GetWorldSpaceSurfaceNormal(first.hit->mSubShapeID2, point),
            };
        }
    }
    add_made(ball, from, offset, found ? std::optional(found->fraction) : std::nullopt);
    if (!found) {
        return std::nullopt;
    }
    const JPH::Body* body = bodies.TryGetBody(found->body);
    return CastHit{
        .distance = found->fraction * way.Length(),
        .normal = convert_from_jolt(found->normal),
        .point = convert_from_jolt(found->point - start),
        .velocity = body->IsStatic() ? world::Vec3()
                                     : convert_from_jolt(body->GetPointVelocity(found->point)),
        .object = {body->GetUserData()},
        .mass = get_mass(*body),
    };
}

std::vector<ObjectId> Queries::find_touched(const Capsule& capsule, const world::Position& from,
                                            ObjectId ignored) const {
    const JPH::RefConst<JPH::Shape> shape = make_shape(capsule);
    const JPH::Vec3 middle = shape->GetCenterOfMass();
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
    physics_.GetNarrowPhaseQueryNoLock().CollideShape(
        shape, JPH::Vec3::sReplicate(1.0F),
        JPH::RMat44::sTranslation(convert_to_jolt(world::get_offset(origin_, from)) + middle),
        JPH::CollideShapeSettings(), JPH::RVec3::sZero(), hits, BroadPhaseTargets(Targets::Solid),
        LayerTargets(Targets::Solid), OtherObjects(ignored));
    std::vector<ObjectId> touched;
    for (const JPH::CollideShapeResult& hit : hits.mHits) {
        const JPH::Body* body = physics_.GetBodyLockInterfaceNoLock().TryGetBody(hit.mBodyID2);
        // The ground has zero.
        if (body->GetUserData() != 0) {
            touched.push_back({body->GetUserData()});
        }
    }
    std::ranges::sort(touched);
    const auto repeats = std::ranges::unique(touched);
    touched.erase(repeats.begin(), repeats.end());
    if (is_in_tick_) {
        hit_shapes_.push_back({
            .kind = CollisionShape::Kind::Hit,
            .id = ignored,
            .shape = make_shape_ref(shape),
            .place =
                {
                    .position = world::add_offset(from, convert_from_jolt(middle)),
                    .orientation = {},
                },
        });
    }
    return touched;
}

void Queries::add_made(const JPH::Shape* shape, const world::Position& from, world::Vec3 offset,
                       std::optional<float> fraction) const {
    if (is_in_tick_) {
        made_.push_back({
            .shape = shape == nullptr ? nullptr : make_shape_ref(shape),
            .from = from,
            .offset = offset,
            .fraction = fraction.value_or(1.0F),
            .has_hit = fraction.has_value(),
        });
    }
}

} // namespace sim
