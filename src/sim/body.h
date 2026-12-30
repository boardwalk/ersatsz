#pragma once

#include "sim/ids.h"
#include "world/orientation.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

// An object's turn reaches the physics engine through these.
namespace sim {

// Around the line between two offsets, usually in the object's own directions.
struct Capsule {
    world::Vec3 from;
    world::Vec3 to;
    float radius = 0.0F;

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

struct Sphere {
    float radius = 0.0F;
    world::Vec3 middle;

    bool operator==(const Sphere&) const = default;
};

using BodyShape = std::variant<Sphere, Capsule, BodyBox>;

enum class Motion : std::uint8_t {
    Still,   // like a wall, wherever its object is put
    Driven,  // at the velocity that its script sets, whatever is in the way
    Dynamic, // pushed by forces, and by what it hits
};

// Everything that a kind says about the body of an object.
struct BodyDescription {
    BodyShape shape;
    Motion motion = Motion::Still;
    float mass = 1.0F; // in kilograms, for a dynamic body
    float friction = 0.5F;
    float bounce = 0.0F;  // the share of the speed that is left after hitting something
    float gravity = 1.0F; // times that of the world
    bool locks_rotation = false;
    bool is_solid = true; // or it goes through everything

    bool operator==(const BodyDescription&) const = default;
};

// All contact with one other object, or with the ground, in the last tick.
struct Touch {
    ObjectId other;           // zero for the ground
    world::Vec3 offset;       // from this body's position, in the world's directions
    world::Vec3 impulse;      // what it did to this body, estimated, in kg m/s
    world::Vec3 velocity;     // of the other at that point, before
    world::Vec3 own_velocity; // of this body at that point, before
    float mass = 0.0F;        // of the other, or zero if nothing can push it

    bool operator==(const Touch&) const = default;
};

// The first thing that a ball or a ray hits.
struct CastHit {
    float distance = 0.0F;
    world::Vec3 normal;   // towards the ball
    world::Vec3 point;    // from where the ball started
    world::Vec3 velocity; // of what it hit, at that point
    ObjectId object;      // zero for the ground
    float mass = 0.0F;    // or zero if nothing can push it
};

// The body of the object whose turn it is, if it can move. It only changes after all turns,
// so until then the others see it as it was.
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
    // Around each direction of the world, in radians a second.
    [[nodiscard]] virtual world::Vec3 get_angular_velocity() const = 0;
    virtual void set_angular_velocity(world::Vec3 velocity) = 0;
    virtual void travel(const world::Position& position) = 0; // anywhere, as the tick ends

    [[nodiscard]] virtual bool has_fallen() const = 0;

    // In the last tick, the ground first and then by id.
    [[nodiscard]] virtual const std::vector<Touch>& get_touches() const = 0;

    // Finds the first solid thing along an offset, other than this body and dynamic ones
    // lighter than `lightest`. Without a radius it is a ray.
    [[nodiscard]] virtual std::optional<CastHit>
    cast(const world::Position& from, world::Vec3 offset, float radius, float lightest) const = 0;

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

    // Finds the first thing that a ball hits. Bodies that can move meet it with
    // `body_radius`.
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

    // Returns null if the object has no body that can move. The result is valid until the
    // next call on the same thread.
    [[nodiscard]] virtual Body* find_body(ObjectId id) = 0;

    // Returns null if the object has neither a body nor kNeedsGround, or only
    // since this tick began. `over` is the column that it was over then.
    [[nodiscard]] virtual const Solids* find_solids(ObjectId id, world::Sector over) const = 0;
};

} // namespace sim
