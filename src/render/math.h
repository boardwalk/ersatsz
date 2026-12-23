#pragma once

#include <array>
#include <cmath>

// 32-bit maths for drawing. The simulation does not use it.
namespace render {

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};

constexpr Vec3 operator+(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
constexpr Vec3 operator-(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
constexpr Vec3 operator*(Vec3 a, float scale) {
    return {a.x * scale, a.y * scale, a.z * scale};
}
constexpr float compute_dot(Vec3 a, Vec3 b) {
    return (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
}
constexpr Vec3 compute_cross(Vec3 a, Vec3 b) {
    return {(a.y * b.z) - (a.z * b.y), (a.z * b.x) - (a.x * b.z), (a.x * b.y) - (a.y * b.x)};
}
inline Vec3 normalize(Vec3 a) {
    return a * (1.0F / std::sqrt(compute_dot(a, a)));
}

// A rotation, as a unit quaternion.
struct Quat {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 1.0F;

    constexpr Quat() = default;
    constexpr Quat(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
};

// Stored by column. a * b applies b first.
struct Mat4 {
    std::array<float, 16> m{};

    [[nodiscard]] constexpr float get(int column, int row) const {
        return m.at((static_cast<std::size_t>(column) * 4) + static_cast<std::size_t>(row));
    }
    constexpr float& get(int column, int row) {
        return m.at((static_cast<std::size_t>(column) * 4) + static_cast<std::size_t>(row));
    }
};

constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 result;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0F;
            for (int k = 0; k < 4; ++k) {
                sum += a.get(k, row) * b.get(column, k);
            }
            result.get(column, row) = sum;
        }
    }
    return result;
}

// Scales, then rotates, then moves.
constexpr Mat4 make_transform(Vec3 translation, Quat rotation, Vec3 scale) {
    const Quat& q = rotation;
    Mat4 result;
    result.m = {
        (1.0F - (2.0F * ((q.y * q.y) + (q.z * q.z)))) * scale.x,
        (2.0F * ((q.x * q.y) + (q.z * q.w))) * scale.x,
        (2.0F * ((q.x * q.z) - (q.y * q.w))) * scale.x,
        0.0F,
        (2.0F * ((q.x * q.y) - (q.z * q.w))) * scale.y,
        (1.0F - (2.0F * ((q.x * q.x) + (q.z * q.z)))) * scale.y,
        (2.0F * ((q.y * q.z) + (q.x * q.w))) * scale.y,
        0.0F,
        (2.0F * ((q.x * q.z) + (q.y * q.w))) * scale.z,
        (2.0F * ((q.y * q.z) - (q.x * q.w))) * scale.z,
        (1.0F - (2.0F * ((q.x * q.x) + (q.y * q.y)))) * scale.z,
        0.0F,
        translation.x,
        translation.y,
        translation.z,
        1.0F,
    };
    return result;
}

// The camera looks along its negative z axis, with y up.
inline Mat4 make_look_at(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 forward = normalize(target - eye);
    const Vec3 side = normalize(compute_cross(forward, up));
    const Vec3 above = compute_cross(side, forward);
    Mat4 result;
    result.m = {
        side.x,
        above.x,
        -forward.x,
        0.0F,
        side.y,
        above.y,
        -forward.y,
        0.0F,
        side.z,
        above.z,
        -forward.z,
        0.0F,
        -compute_dot(side, eye),
        -compute_dot(above, eye),
        compute_dot(forward, eye),
        1.0F,
    };
    return result;
}

// For Vulkan: y points down. Depth goes from 1 near to 0 far, which keeps
// floats precise at a distance.
inline Mat4 make_perspective(float fov_y_radians, float aspect, float near, float far) {
    const float focal = 1.0F / std::tan(fov_y_radians * 0.5F);
    Mat4 result;
    result.get(0, 0) = focal / aspect;
    result.get(1, 1) = -focal;
    result.get(2, 2) = near / (far - near);
    result.get(2, 3) = -1.0F;
    result.get(3, 2) = (near * far) / (far - near);
    return result;
}

} // namespace render
