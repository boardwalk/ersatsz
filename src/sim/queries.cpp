#include "sim/queries.h"

#include "sim/convert.h"

#include "physics/layers.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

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
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
        shape, JPH::Vec3::sReplicate(1.0F),
        JPH::RMat44::sTranslation(convert_to_jolt(world::get_offset(origin_, from))),
        convert_to_jolt(offset));
    const JPH::ShapeCastSettings settings;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
    physics_.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), hit,
                                             BroadPhaseTargets(targets), ObjectTargets(targets));
    std::optional<float> fraction;
    if (hit.HadHit()) {
        fraction = hit.mHit.mFraction;
    }
    add_made(shape, from, offset, fraction);
    return fraction;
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
