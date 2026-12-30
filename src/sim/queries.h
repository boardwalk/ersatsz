#pragma once

#include "sim/body.h"
#include "sim/collisions.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace sim {

[[nodiscard]] ShapeRef make_shape_ref(const JPH::Shape* shape);

// All tests of what is in the way go through this, which tools/lint.py checks. It remembers
// those of a tick, to draw them. The physics engine's own order never changes a result.
class Queries {
public:
    enum class Targets : std::uint8_t { Solid, Still, Moving };

    // Places are relative to `origin`.
    Queries(const JPH::PhysicsSystem& physics, const world::Position& origin)
        : physics_(physics), origin_(origin) {}

    void begin_tick() {
        made_.clear();
        hit_shapes_.clear();
        is_in_tick_ = true;
    }
    void finish_tick() {
        is_in_tick_ = false;
    }
    [[nodiscard]] const std::vector<Query>& get_made() const {
        return made_;
    }
    [[nodiscard]] const std::vector<CollisionShape>& get_hit_shapes() const {
        return hit_shapes_;
    }

    // Finds the first thing that a ball hits along an offset, or a ray without a radius. It
    // passes through `ignored`, if any, and dynamic bodies lighter than `lightest`.
    [[nodiscard]] std::optional<CastHit> cast(const world::Position& from, world::Vec3 offset,
                                              float radius, Targets targets, ObjectId ignored,
                                              float lightest = 0.0F) const;

    // Finds the objects that a capsule at `from` touches, lowest id first, except `ignored`.
    [[nodiscard]] std::vector<ObjectId>
    find_touched(const Capsule& capsule, const world::Position& from, ObjectId ignored) const;

private:
    void add_made(const JPH::Shape* shape, const world::Position& from, world::Vec3 offset,
                  std::optional<float> fraction) const;

    const JPH::PhysicsSystem& physics_;
    world::Position origin_;
    // Mutable because a test changes nothing in the simulation.
    mutable std::vector<Query> made_;
    mutable std::vector<CollisionShape> hit_shapes_;
    bool is_in_tick_ = false;
};

} // namespace sim
