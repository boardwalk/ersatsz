#pragma once

#include "sim/ids.h"
#include "world/position.h"

#include <optional>
#include <vector>

// The body of a character or walking object, for the script that moves it.
namespace sim {

struct Touch {
    ObjectId id = 0;
    world::Vec3 normal; // away from the other body
};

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

    // From its last move.
    [[nodiscard]] virtual std::vector<Touch> get_touches() const = 0;
    // Those its hit shape touched when the tick began.
    [[nodiscard]] virtual std::vector<ObjectId> find_hits() const = 0;
};

// Finds the bodies that turns may move.
class Bodies {
public:
    Bodies() = default;
    virtual ~Bodies() = default;
    Bodies(const Bodies&) = delete;
    Bodies& operator=(const Bodies&) = delete;
    Bodies(Bodies&&) = delete;
    Bodies& operator=(Bodies&&) = delete;

    // Returns null if the object has no body. The result is valid until the
    // next call.
    [[nodiscard]] virtual Body* find_body(ObjectId id) = 0;
};

} // namespace sim
