#pragma once

#include "sim/ids.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace JPH {
class Shape;
}

// The shapes in the physics engine itself, for drawing them. See "Seeing what
// collides" in docs/simulation.md.
namespace sim {

// A turn and a position, which is that of the shape's centre of mass.
struct ShapePlace {
    world::Position position;
    std::array<float, 4> quaternion{0.0F, 0.0F, 0.0F, 1.0F};
};

using ShapeRef = std::shared_ptr<const JPH::Shape>;

struct CollisionShape {
    enum class Kind : std::uint8_t { Ground, Object, Character, Hit };
    Kind kind = Kind::Ground;
    // The object or character, or 0 for the ground.
    ObjectId id = 0;
    ShapeRef shape;
    ShapePlace place;
};

// A point where a character touches something. The normal points towards it.
struct Contact {
    ObjectId character = 0;
    world::Position position;
    world::Vec3 normal;
};

// A single test of what is in the way, made during the last tick.
struct Query {
    // Null for a ray.
    ShapeRef shape;
    world::Position from;
    world::Vec3 offset;
    // The share of `offset` before the hit, or 1 if there was none.
    float fraction = 1.0F;
    bool has_hit = false;
};

struct Collisions {
    std::vector<CollisionShape> shapes;
    std::vector<Contact> contacts;
    std::vector<Query> queries;
};

// Returns three corners for each triangle, relative to the centre of mass.
[[nodiscard]] std::vector<world::Vec3> make_triangles(const ShapeRef& shape);

} // namespace sim
