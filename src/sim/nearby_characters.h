#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Character/CharacterVirtual.h>

#include <vector>

namespace sim {

// Like Jolt's CharacterVsCharacterCollisionSimple, but it skips the character
// itself by id, because a copy of it is in the list.
class NearbyCharacters final : public JPH::CharacterVsCharacterCollision {
public:
    void CollideCharacter(const JPH::CharacterVirtual* character, JPH::RMat44Arg transform,
                          const JPH::CollideShapeSettings& base_settings, JPH::RVec3Arg base,
                          JPH::CollideShapeCollector& collector) const override;
    void CastCharacter(const JPH::CharacterVirtual* character, JPH::RMat44Arg transform,
                       JPH::Vec3Arg direction, const JPH::ShapeCastSettings& base_settings,
                       JPH::RVec3Arg base, JPH::CastShapeCollector& collector) const override;

    struct Nearby {
        const JPH::CharacterVirtual* body = nullptr;
        JPH::AABox bounds; // which stay the same during a tick
    };
    std::vector<Nearby> characters;
};

} // namespace sim
