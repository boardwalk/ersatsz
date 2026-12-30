#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdint>

// The layers let Jolt skip pairs that never collide. Only for code that
// includes Jolt's headers.
namespace physics {

constexpr JPH::ObjectLayer kLayerStill = 0;
constexpr JPH::ObjectLayer kLayerMoving = 1;
constexpr JPH::ObjectLayer kLayerThrough = 2; // moves, but goes through everything
constexpr JPH::BroadPhaseLayer kBroadPhaseStill(0);
constexpr JPH::BroadPhaseLayer kBroadPhaseMoving(1);

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    [[nodiscard]] JPH::uint GetNumBroadPhaseLayers() const override {
        return 2;
    }
    [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == kLayerStill ? kBroadPhaseStill : kBroadPhaseMoving;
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
        return a == kLayerMoving || (a == kLayerStill && b == kBroadPhaseMoving);
    }
};

class LayerVsLayer final : public JPH::ObjectLayerPairFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a != kLayerThrough && b != kLayerThrough && (a == kLayerMoving || b == kLayerMoving);
    }
};

// Chosen by us, so that a body has the same ID on every machine.
inline JPH::BodyID make_body_id(std::uint32_t id) {
    return JPH::BodyID(id, 1);
}

} // namespace physics
