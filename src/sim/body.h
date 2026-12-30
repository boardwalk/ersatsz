#pragma once

#include "sim/ids.h"
#include "world/orientation.h"
#include "world/position.h"

#include <optional>
#include <variant>
#include <vector>

// An object's turn reaches the physics engine through these.
namespace sim {

// Around the line between two offsets, usually in the object's own directions.
struct Capsule {
    world::Vec3 from;
    world::Vec3 to;
    float radius = 0.0F; // nothing touches a body with zero

    bool operator==(const Capsule&) const = default;
};

// The height of its middle. A portal moves a body whose middle crosses it.
[[nodiscard]] constexpr world::Vec3 get_middle_height(const Capsule& capsule) {
    return {0.0F, (capsule.from.y + capsule.to.y) * 0.5F, 0.0F};
}

[[nodiscard]] inline Capsule rotate(world::Orientation orientation, const Capsule& capsule) {
    return {
        .from = world::rotate(orientation, capsule.from),
        .to = world::rotate(orientation, capsule.to),
        .radius = capsule.radius,
    };
}

struct BodyBox {
    world::Vec3 size;
    world::Vec3 middle;

    bool operator==(const BodyBox&) const = default;
};

// A capsule can walk and fall. A box is as solid as a wall, and stays where it is put.
using BodyShape = std::variant<Capsule, BodyBox>;

// A capsule as a body that can move.
class Body {
public:
    Body() = default;
    virtual ~Body() = default;
    Body(const Body&) = delete;
    Body& operator=(const Body&) = delete;
    Body(Body&&) = delete;
    Body& operator=(Body&&) = delete;

    [[nodiscard]] virtual world::Position get_position() const = 0; // of its feet
    // Goes through anything.
    virtual void set_position(const world::Position& position) = 0;

    [[nodiscard]] virtual world::Vec3 get_velocity() const = 0;
    virtual void set_velocity(world::Vec3 velocity) = 0;
    virtual void travel(const world::Position& position) = 0; // anywhere, as the tick ends

    [[nodiscard]] virtual bool is_on_ground() const = 0;
    // Straight up in the air, and on ground too steep to stand on.
    [[nodiscard]] virtual world::Vec3 get_ground_normal() const = 0;

    // Moves for one tick, stopped by anything solid. Keeps the velocity given.
    virtual void move(world::Vec3 velocity, float gravity, float step_up) = 0;

    // Drops it onto ground up to `max_drop` below.
    virtual void stick_to_ground(float max_drop) = 0;

    [[nodiscard]] virtual bool has_fallen() const = 0;

    // Finds the ground straight below a position, within `reach`.
    [[nodiscard]] virtual std::optional<world::Position> find_ground(const world::Position& from,
                                                                     float reach) const = 0;

    // Returns how far a ball can move along `offset` before it hits something.
    [[nodiscard]] virtual float measure_clear_distance(const world::Position& from,
                                                       world::Vec3 offset, float radius) const = 0;

    // Finds the others that a hit shape touches, where they were when the tick began.
    // The shape is relative to the feet, in the world's directions.
    [[nodiscard]] virtual std::vector<ObjectId> find_hits(const Capsule& shape) const = 0;
};

struct PathHit {
    float distance = 0.0F;
    ObjectId object; // zero for the ground, walls and portals
};

// Everything solid around an object, as it was when the tick began.
class Solids {
public:
    Solids() = default;
    virtual ~Solids() = default;
    Solids(const Solids&) = delete;
    Solids& operator=(const Solids&) = delete;
    Solids(Solids&&) = delete;
    Solids& operator=(Solids&&) = delete;

    // Finds the first thing that a ball hits. Capsules meet it with `body_radius`.
    [[nodiscard]] virtual std::optional<PathHit> find_path_hit(const world::Position& from,
                                                               world::Vec3 offset, float radius,
                                                               float body_radius,
                                                               ObjectId ignored) const = 0;
};

// Finds the bodies that turns may move, and what is around objects.
class Bodies {
public:
    Bodies() = default;
    virtual ~Bodies() = default;
    Bodies(const Bodies&) = delete;
    Bodies& operator=(const Bodies&) = delete;
    Bodies(Bodies&&) = delete;
    Bodies& operator=(Bodies&&) = delete;

    // Returns null if the object has no body. The result is valid until the
    // next call on the same thread.
    [[nodiscard]] virtual Body* find_body(ObjectId id) = 0;

    // Returns null if the object has neither a body nor kNeedsGround, or only
    // since this tick began. `over` is the column that it was over then.
    [[nodiscard]] virtual const Solids* find_solids(ObjectId id, world::Sector over) const = 0;
};

} // namespace sim
