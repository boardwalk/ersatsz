#pragma once

#include "sim/body.h"
#include "sim/collisions.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace sim {

[[nodiscard]] ShapeRef make_shape_ref(const JPH::Shape* shape);

// All tests of what is in the way go through this, which tools/lint.py checks.
// It remembers the ones made during a tick, to draw them.
class Queries {
public:
    enum class Targets : std::uint8_t { Everything, Still };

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

    // Returns the share of `offset` before the hit, or nothing.
    [[nodiscard]] std::optional<float> find_ray_hit(const world::Position& from, world::Vec3 offset,
                                                    Targets targets) const;

    struct StillHit {
        float fraction = 1.0F; // the share of `offset` before the hit
        JPH::BodyID body;
    };
    // Finds the first thing that never moves on the way.
    [[nodiscard]] std::optional<StillHit>
    find_still_hit(const JPH::Shape* shape, const world::Position& from, world::Vec3 offset) const;

    struct BodyHit {
        float fraction = 1.0F;
        ObjectId body;
    };
    // Finds the first of `bodies` that a shape hits along an offset, except `ignored`.
    [[nodiscard]] std::optional<BodyHit>
    find_body_hit(const JPH::Shape* shape, const world::Position& from, world::Vec3 offset,
                  const std::map<ObjectId, JPH::Ref<JPH::CharacterVirtual>>& bodies,
                  ObjectId ignored) const;

    struct Target {
        ObjectId id;
        JPH::RefConst<JPH::Shape> shape;
        JPH::Mat44 place; // of the shape's centre of mass
    };
    // Finds all of `targets` that a capsule at `from` touches, lowest id first, except
    // `ignored`, which is the one that asks.
    [[nodiscard]] std::vector<ObjectId> find_touched(const Capsule& capsule,
                                                     const world::Position& from,
                                                     const std::vector<Target>& targets,
                                                     ObjectId ignored) const;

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
