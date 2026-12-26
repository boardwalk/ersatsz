#include "sim/queries.h"

#include "sim/convert.h"

#include "physics/layers.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <algorithm>

namespace sim {

namespace {

// Lets a query find everything, or only what never moves, which leaves out
// characters.
class BroadPhaseTargets final : public JPH::BroadPhaseLayerFilter {
public:
    explicit BroadPhaseTargets(Queries::Targets targets) : targets_(targets) {}
    [[nodiscard]] bool ShouldCollide(JPH::BroadPhaseLayer layer) const override {
        return targets_ == Queries::Targets::Everything || layer == physics::kBroadPhaseStill;
    }

private:
    Queries::Targets targets_;
};
class ObjectTargets final : public JPH::ObjectLayerFilter {
public:
    explicit ObjectTargets(Queries::Targets targets) : targets_(targets) {}
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer) const override {
        return targets_ == Queries::Targets::Everything || layer == physics::kLayerStill;
    }

private:
    Queries::Targets targets_;
};

JPH::RShapeCast make_cast(const JPH::Shape* shape, world::Vec3 from, world::Vec3 offset) {
    return JPH::RShapeCast::sFromWorldTransform(shape, JPH::Vec3::sReplicate(1.0F),
                                                JPH::RMat44::sTranslation(convert_to_jolt(from)),
                                                convert_to_jolt(offset));
}

// Characters are not in the physics engine's world, so its queries miss them.
std::optional<float> find_character_hit(const JPH::RShapeCast& cast,
                                        const JPH::CharacterVirtual& character) {
    const JPH::Mat44 place = character.GetCenterOfMassTransform().ToMat44();
    JPH::AABox swept = cast.mShapeWorldBounds;
    swept.Encapsulate(JPH::AABox(swept.mMin + cast.mDirection, swept.mMax + cast.mDirection));
    if (!swept.Overlaps(character.GetShape()->GetWorldSpaceBounds(place, JPH::Vec3::sOne()))) {
        return std::nullopt;
    }
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
    JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(
        JPH::ShapeCast(cast), JPH::ShapeCastSettings(), character.GetShape(), JPH::Vec3::sOne(), {},
        place, JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(), hit);
    return hit.HadHit() ? std::optional(hit.mHit.mFraction) : std::nullopt;
}

} // namespace

std::optional<float> Queries::find_ray_hit(const world::Position& from, world::Vec3 offset,
                                           Targets targets) const {
    const JPH::RRayCast ray(convert_to_jolt(world::get_offset(origin_, from)),
                            convert_to_jolt(offset));
    JPH::RayCastResult hit;
    std::optional<float> fraction;
    if (physics_.GetNarrowPhaseQuery().CastRay(ray, hit, BroadPhaseTargets(targets),
                                               ObjectTargets(targets))) {
        fraction = hit.mFraction;
    }
    add_made(nullptr, from, offset, fraction);
    return fraction;
}

std::optional<float> Queries::find_shape_hit(const JPH::Shape* shape, const world::Position& from,
                                             world::Vec3 offset, Targets targets) const {
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
    physics_.GetNarrowPhaseQuery().CastShape(
        make_cast(shape, world::get_offset(origin_, from), offset), JPH::ShapeCastSettings(),
        JPH::RVec3::sZero(), hit, BroadPhaseTargets(targets), ObjectTargets(targets));
    std::optional<float> fraction;
    if (hit.HadHit()) {
        fraction = hit.mHit.mFraction;
    }
    add_made(shape, from, offset, fraction);
    return fraction;
}

world::Position Queries::move_ball(const world::Position& from, world::Vec3 offset,
                                   float radius) const {
    constexpr int kMostHits = 5;
    // The gap kept to a wall, so that the next sweep does not start in it.
    constexpr float kGap = 0.005F;
    const JPH::Ref<JPH::Shape> ball = new JPH::SphereShape(radius);
    JPH::Vec3 at = convert_to_jolt(world::get_offset(origin_, from));
    JPH::Vec3 left = convert_to_jolt(offset);
    for (int hits = 0; hits < kMostHits && !left.IsNearZero(); ++hits) {
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
        const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
            ball, JPH::Vec3::sReplicate(1.0F), JPH::RMat44::sTranslation(at), left);
        physics_.GetNarrowPhaseQuery().CastShape(
            cast, JPH::ShapeCastSettings(), JPH::RVec3::sZero(), hit,
            BroadPhaseTargets(Targets::Still), ObjectTargets(Targets::Still));
        if (!hit.HadHit()) {
            at += left;
            break;
        }
        const JPH::Vec3 normal = -hit.mHit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY());
        if (hit.mHit.mFraction <= 0.0F) {
            at += normal * (hit.mHit.mPenetrationDepth + kGap);
        }
        const float length = left.Length();
        const float moved = std::max(0.0F, (hit.mHit.mFraction * length) - kGap) / length;
        at += left * moved;
        left *= 1.0F - moved;
        left -= normal * std::min(0.0F, left.Dot(normal));
    }
    return world::add_offset(origin_, {at.GetX(), at.GetY(), at.GetZ()});
}

std::optional<Queries::BodyHit>
Queries::find_body_hit(const JPH::Shape* shape, const world::Position& from, world::Vec3 offset,
                       const std::map<ObjectId, JPH::Ref<JPH::CharacterVirtual>>& bodies,
                       ObjectId ignored) const {
    const JPH::RShapeCast cast = make_cast(shape, world::get_offset(origin_, from), offset);
    std::optional<BodyHit> first;
    for (const auto& [id, body] : bodies) {
        if (id == ignored) {
            continue;
        }
        const std::optional<float> fraction = find_character_hit(cast, *body);
        if (fraction && (!first || *fraction < first->fraction)) {
            first = {.fraction = *fraction, .body = id};
        }
    }
    add_made(shape, from, offset, first ? std::optional(first->fraction) : std::nullopt);
    return first;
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
