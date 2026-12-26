#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Character/CharacterVirtual.h>

#include <set>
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

    std::vector<const JPH::CharacterVirtual*> characters;
    // These only meet others whose feet are lower than their own. Otherwise two of
    // them could stand on each other, and rise into the air.
    std::set<JPH::CharacterID> reshaped;

private:
    [[nodiscard]] bool can_meet(const JPH::CharacterVirtual& character,
                                const JPH::CharacterVirtual& other) const;
};

// Lets characters stop each other but not push each other.
class NoPushListener final : public JPH::CharacterContactListener {
public:
    void OnCharacterContactAdded(const JPH::CharacterVirtual* /*character*/,
                                 const JPH::CharacterContact& /*contact*/,
                                 JPH::CharacterContactSettings& settings) override {
        settings.mCanPushCharacter = false;
    }
    void OnCharacterContactPersisted(const JPH::CharacterVirtual* /*character*/,
                                     const JPH::CharacterContact& /*contact*/,
                                     JPH::CharacterContactSettings& settings) override {
        settings.mCanPushCharacter = false;
    }
};

} // namespace sim
