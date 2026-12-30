#pragma once

#include "world/position.h"

// The orientation of an object, in all three directions.
namespace world {

// A quaternion of length one. It turns an object's own directions to the world's: x is
// forward, y up and z to the right. Without a turn, forward is east.
struct Orientation {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 1.0F;

    friend constexpr bool operator==(const Orientation&, const Orientation&) = default;
};

// In radians. `yaw` turns to the left, then `pitch` raises the front, and `roll` lowers the
// right side.
[[nodiscard]] Orientation make_orientation(float yaw, float pitch, float roll);
// Points forward along `way`, without a roll. Without a direction, it is not turned.
[[nodiscard]] Orientation make_orientation_along(Vec3 way);

// Returns it with a length of one, or no turn if that is impossible.
[[nodiscard]] Orientation normalize(Orientation orientation);

// The turn `b` and then `a`, both along the world's directions.
[[nodiscard]] Orientation operator*(Orientation a, Orientation b);

[[nodiscard]] Vec3 rotate(Orientation orientation, Vec3 v);
[[nodiscard]] Vec3 rotate_back(Orientation orientation, Vec3 v);

[[nodiscard]] Vec3 get_forward(Orientation orientation);
// The way forward along the ground, one metre long. It is east for one that points straight
// up or down.
[[nodiscard]] Vec3 get_level_forward(Orientation orientation);

// As rotate_around_up() for a vector: from east towards south.
[[nodiscard]] Orientation rotate_around_up(Orientation orientation, float turn);

} // namespace world
