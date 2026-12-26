#include "sim/nearby_characters.h"

#include <Jolt/Geometry/RayAABox.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

namespace sim {

bool NearbyCharacters::can_meet(const JPH::CharacterVirtual& character,
                                const JPH::CharacterVirtual& other) const {
    return other.GetID() != character.GetID() &&
           (!reshaped.contains(character.GetID()) ||
            other.GetPosition().GetY() < character.GetPosition().GetY());
}

void NearbyCharacters::CollideCharacter(const JPH::CharacterVirtual* character,
                                        JPH::RMat44Arg transform,
                                        const JPH::CollideShapeSettings& base_settings,
                                        JPH::RVec3Arg base,
                                        JPH::CollideShapeCollector& collector) const {
    const JPH::Mat44 own_transform = transform.PostTranslated(-base).ToMat44();
    const JPH::Shape* shape = character->GetShape();
    JPH::CollideShapeSettings settings = base_settings;
    const JPH::AABox bounds = shape->GetWorldSpaceBounds(own_transform, JPH::Vec3::sOne());
    for (const JPH::CharacterVirtual* other : characters) {
        if (!can_meet(*character, *other) || collector.ShouldEarlyOut()) {
            continue;
        }
        const JPH::Mat44 other_transform =
            other->GetCenterOfMassTransform().PostTranslated(-base).ToMat44();
        settings.mMaxSeparationDistance =
            base_settings.mMaxSeparationDistance + other->GetCharacterPadding();
        JPH::AABox other_bounds =
            other->GetShape()->GetWorldSpaceBounds(other_transform, JPH::Vec3::sOne());
        other_bounds.ExpandBy(JPH::Vec3::sReplicate(settings.mMaxSeparationDistance));
        if (!bounds.Overlaps(other_bounds)) {
            continue;
        }
        collector.SetUserData(reinterpret_cast<JPH::uint64>(other)); // NOLINT
        JPH::CollisionDispatch::sCollideShapeVsShape(shape, other->GetShape(), JPH::Vec3::sOne(),
                                                     JPH::Vec3::sOne(), own_transform,
                                                     other_transform, JPH::SubShapeIDCreator(),
                                                     JPH::SubShapeIDCreator(), settings, collector);
    }
    collector.SetUserData(0);
}

void NearbyCharacters::CastCharacter(const JPH::CharacterVirtual* character,
                                     JPH::RMat44Arg transform, JPH::Vec3Arg direction,
                                     const JPH::ShapeCastSettings& base_settings,
                                     JPH::RVec3Arg base, JPH::CastShapeCollector& collector) const {
    const JPH::Mat44 own_transform = transform.PostTranslated(-base).ToMat44();
    const JPH::ShapeCast cast(character->GetShape(), JPH::Vec3::sOne(), own_transform, direction);
    const JPH::Vec3 middle = cast.mShapeWorldBounds.GetCenter();
    const JPH::Vec3 extent = cast.mShapeWorldBounds.GetExtent() +
                             JPH::Vec3::sReplicate(base_settings.mExtraConvexRadius);
    JPH::ShapeCastSettings settings = base_settings;
    for (const JPH::CharacterVirtual* other : characters) {
        if (!can_meet(*character, *other) || collector.ShouldEarlyOut()) {
            continue;
        }
        const JPH::Mat44 other_transform =
            other->GetCenterOfMassTransform().PostTranslated(-base).ToMat44();
        settings.mExtraConvexRadius =
            base_settings.mExtraConvexRadius + other->GetCharacterPadding();
        JPH::AABox other_bounds =
            other->GetShape()->GetWorldSpaceBounds(other_transform, JPH::Vec3::sOne());
        other_bounds.ExpandBy(extent + JPH::Vec3::sReplicate(other->GetCharacterPadding()));
        if (!JPH::RayAABoxHits(middle, direction, other_bounds.mMin, other_bounds.mMax)) {
            continue;
        }
        collector.SetUserData(reinterpret_cast<JPH::uint64>(other)); // NOLINT
        JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(
            cast, settings, other->GetShape(), JPH::Vec3::sOne(), {}, other_transform,
            JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(), collector);
    }
    collector.SetUserData(0);
}

} // namespace sim
