#include "world/orientation.h"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>
#include <cmath>
#include <numbers>

// Only uses arithmetic and square roots, or Jolt's sine, so that it is the same on every
// machine.
namespace world {

namespace {

constexpr float kShortest = 1.0e-6F;

struct SineCosine {
    float sin = 0.0F;
    float cos = 1.0F;
};

// Both formulas are exact enough only on their own side.
SineCosine compute_half_of(SineCosine angle) {
    if (angle.cos >= 0.0F) {
        const float cos = std::sqrt((1.0F + angle.cos) * 0.5F);
        return {.sin = angle.sin / (2.0F * cos), .cos = cos};
    }
    const float sin = std::copysign(std::sqrt((1.0F - angle.cos) * 0.5F), angle.sin);
    return {.sin = sin, .cos = angle.sin / (2.0F * sin)};
}

SineCosine compute_half(float radians) {
    if (!std::isfinite(radians)) {
        return {};
    }
    // The sine of a huge number is not the same on every machine.
    const float half = std::fmod(radians, 4.0F * std::numbers::pi_v<float>) * 0.5F;
    return {.sin = JPH::Sin(half), .cos = JPH::Cos(half)};
}

float get_length(Vec3 v) {
    return std::sqrt((v.x * v.x) + (v.y * v.y) + (v.z * v.z));
}

Vec3 compute_cross(Vec3 a, Vec3 b) {
    return {(a.y * b.z) - (a.z * b.y), (a.z * b.x) - (a.x * b.z), (a.x * b.y) - (a.y * b.x)};
}

} // namespace

Orientation make_orientation(float yaw, float pitch, float roll) {
    const SineCosine around_y = compute_half(yaw);
    const SineCosine around_z = compute_half(pitch);
    const SineCosine around_x = compute_half(roll);
    return Orientation{.x = 0.0F, .y = around_y.sin, .z = 0.0F, .w = around_y.cos} *
           Orientation{.x = 0.0F, .y = 0.0F, .z = around_z.sin, .w = around_z.cos} *
           Orientation{.x = around_x.sin, .y = 0.0F, .z = 0.0F, .w = around_x.cos};
}

Orientation make_orientation_along(Vec3 way) {
    const float length = get_length(way);
    if (!(length > kShortest) || !std::isfinite(length)) {
        return {};
    }
    const float level = std::sqrt((way.x * way.x) + (way.z * way.z));
    const SineCosine yaw = level > length * kShortest
                               ? compute_half_of({.sin = -way.z / level, .cos = way.x / level})
                               : SineCosine();
    const SineCosine pitch = compute_half_of({.sin = way.y / length, .cos = level / length});
    return Orientation{.x = 0.0F, .y = yaw.sin, .z = 0.0F, .w = yaw.cos} *
           Orientation{.x = 0.0F, .y = 0.0F, .z = pitch.sin, .w = pitch.cos};
}

Orientation normalize(Orientation orientation) {
    const auto [x, y, z, w] = orientation;
    const float length = std::sqrt((x * x) + (y * y) + (z * z) + (w * w));
    if (!(length > kShortest) || !std::isfinite(length)) {
        return {};
    }
    return {.x = x / length, .y = y / length, .z = z / length, .w = w / length};
}

Orientation operator*(Orientation a, Orientation b) {
    return normalize({
        .x = (a.w * b.x) + (a.x * b.w) + (a.y * b.z) - (a.z * b.y),
        .y = (a.w * b.y) - (a.x * b.z) + (a.y * b.w) + (a.z * b.x),
        .z = (a.w * b.z) + (a.x * b.y) - (a.y * b.x) + (a.z * b.w),
        .w = (a.w * b.w) - (a.x * b.x) - (a.y * b.y) - (a.z * b.z),
    });
}

Vec3 rotate(Orientation orientation, Vec3 v) {
    const Vec3 axis(orientation.x, orientation.y, orientation.z);
    const Vec3 across = compute_cross(axis, v);
    return v + ((across * orientation.w) + compute_cross(axis, across)) * 2.0F;
}

Vec3 rotate_back(Orientation orientation, Vec3 v) {
    return rotate(
        Orientation{
            .x = -orientation.x,
            .y = -orientation.y,
            .z = -orientation.z,
            .w = orientation.w,
        },
        v);
}

Vec3 get_forward(Orientation orientation) {
    return rotate(orientation, Vec3(1.0F, 0.0F, 0.0F));
}

Vec3 get_level_forward(Orientation orientation) {
    const Vec3 forward = get_forward(orientation);
    const float level = std::sqrt((forward.x * forward.x) + (forward.z * forward.z));
    return level > 1.0e-3F ? Vec3(forward.x / level, 0.0F, forward.z / level)
                           : Vec3(1.0F, 0.0F, 0.0F);
}

Orientation rotate_around_up(Orientation orientation, float turn) {
    return turn == 0.0F ? orientation : make_orientation(-turn, 0.0F, 0.0F) * orientation;
}

} // namespace world
