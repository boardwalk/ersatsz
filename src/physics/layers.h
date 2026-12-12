#pragma once

// Jolt.h has to come before every other Jolt header.
// clang-format off
#include <Jolt/Jolt.h>
// clang-format on

#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdint>

// Jolt sorts bodies into layers to skip pairs that can never collide. Two are
// enough so far: things that never move, and things that do. Only for code
// that includes Jolt's headers itself.
namespace physics {

constexpr JPH::ObjectLayer kLayerStill = 0;
constexpr JPH::ObjectLayer kLayerMoving = 1;
constexpr JPH::BroadPhaseLayer kBroadPhaseStill(0);
constexpr JPH::BroadPhaseLayer kBroadPhaseMoving(1);

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    [[nodiscard]] JPH::uint GetNumBroadPhaseLayers() const override {
        return 2;
    }
    [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == kLayerMoving ? kBroadPhaseMoving : kBroadPhaseStill;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    [[nodiscard]] const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer == kBroadPhaseMoving ? "moving" : "still";
    }
#endif
};

class LayerVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override {
        return a == kLayerMoving || b == kBroadPhaseMoving;
    }
};

class LayerVsLayer final : public JPH::ObjectLayerPairFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a == kLayerMoving || b == kLayerMoving;
    }
};

// We give every body its ID ourselves, so that a body has the same one on
// every machine and after every reload.
inline JPH::BodyID body_id(std::uint32_t id) {
    return JPH::BodyID(id, 1);
}

} // namespace physics
