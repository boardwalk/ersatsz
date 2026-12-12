#pragma once

#include <array>
#include <cmath>

// The little vector maths that drawing needs, in 32-bit floats. This is for
// rendering only; nothing in the simulation uses it.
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
constexpr float dot(Vec3 a, Vec3 b) {
    return (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
}
constexpr Vec3 cross(Vec3 a, Vec3 b) {
    return {(a.y * b.z) - (a.z * b.y), (a.z * b.x) - (a.x * b.z), (a.x * b.y) - (a.y * b.x)};
}
inline Vec3 normalize(Vec3 a) {
    return a * (1.0F / std::sqrt(dot(a, a)));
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

// Four columns of four, stored column after column, and applied to column
// vectors: (a * b) transforms by b first, then by a.
struct Mat4 {
    std::array<float, 16> m{};

    [[nodiscard]] constexpr float at(int column, int row) const {
        return m.at((static_cast<std::size_t>(column) * 4) + static_cast<std::size_t>(row));
    }
    constexpr float& at(int column, int row) {
        return m.at((static_cast<std::size_t>(column) * 4) + static_cast<std::size_t>(row));
    }
};

constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 result;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0F;
            for (int k = 0; k < 4; ++k) {
                sum += a.at(k, row) * b.at(column, k);
            }
            result.at(column, row) = sum;
        }
    }
    return result;
}

// Moves, turns and scales a shape from its own space into the world.
constexpr Mat4 transform(Vec3 translation, Quat rotation, Vec3 scale) {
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

// World space to the space of a camera at `eye` looking at `target`. The world
// is right-handed with y up; the camera looks down its own negative z.
inline Mat4 look_at(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 forward = normalize(target - eye);
    const Vec3 side = normalize(cross(forward, up));
    const Vec3 above = cross(side, forward);
    Mat4 result;
    result.m = {
        side.x,          above.x,          -forward.x,        0.0F,
        side.y,          above.y,          -forward.y,        0.0F,
        side.z,          above.z,          -forward.z,        0.0F,
        -dot(side, eye), -dot(above, eye), dot(forward, eye), 1.0F,
    };
    return result;
}

// Camera space to Vulkan's clip space: y points down the screen and depth runs
// from 1 at the near plane down to 0 at the far plane. That way round, a
// float keeps depths apart about equally well close by and many kilometres
// off, where the usual way round spends nearly all it has on the first few
// metres.
inline Mat4 perspective(float fov_y_radians, float aspect, float near, float far) {
    const float focal = 1.0F / std::tan(fov_y_radians * 0.5F);
    Mat4 result;
    result.at(0, 0) = focal / aspect;
    result.at(1, 1) = -focal;
    result.at(2, 2) = near / (far - near);
    result.at(2, 3) = -1.0F;
    result.at(3, 2) = (near * far) / (far - near);
    return result;
}

} // namespace render
