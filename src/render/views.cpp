#include "render/views.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <tuple>

namespace render {

namespace {

// In metres. A camera that moves further than this in one frame has jumped.
constexpr float kJumpDistance = 20.0F;

std::array<float, 4> multiply(const Mat4& matrix, const std::array<float, 4>& point) {
    std::array<float, 4> result{};
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            result.at(static_cast<std::size_t>(row)) +=
                matrix.get(column, row) * point.at(static_cast<std::size_t>(column));
        }
    }
    return result;
}

// In clip space, as the lowest x and y and the highest. Returns nothing if
// the doorway reaches behind the camera.
std::optional<std::array<float, 4>> find_doorway_bounds(float aspect, const Scene& scene) {
    if (!scene.doorway_view || !scene.doorway_view->doorway) {
        return std::nullopt;
    }
    const Mat4& doorway = *scene.doorway_view->doorway;
    const Camera& camera = scene.camera;
    const Mat4 view_projection = make_view_projection(aspect, camera);
    std::array<float, 4> bounds = {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
    };
    for (std::uint32_t corner = 0; corner < 8; ++corner) {
        std::array<float, 4> point = multiply(doorway, {
                                                           (corner & 1U) != 0 ? 1.0F : -1.0F,
                                                           (corner & 2U) != 0 ? 1.0F : -1.0F,
                                                           (corner & 4U) != 0 ? 1.0F : -1.0F,
                                                           1.0F,
                                                       });
        // The same curve as in mesh.slang.
        if (scene.curve_radius > 0.0F) {
            const float distance =
                std::max(std::hypot(point[0] - camera.position.x, point[2] - camera.position.z) -
                             scene.curve_start,
                         0.0F);
            point[1] -= (distance * distance) / (2.0F * scene.curve_radius);
        }
        const std::array<float, 4> clip = multiply(view_projection, point);
        if (clip[3] < camera.near) {
            return std::nullopt;
        }
        bounds[0] = std::min(bounds[0], clip[0] / clip[3]);
        bounds[1] = std::min(bounds[1], clip[1] / clip[3]);
        bounds[2] = std::max(bounds[2], clip[0] / clip[3]);
        bounds[3] = std::max(bounds[3], clip[1] / clip[3]);
    }
    return bounds;
}

} // namespace

PreviousCamera update_camera_history(CameraHistory& history, const Mat4& view_projection, Vec3 eye,
                                     const std::array<std::int64_t, 3>& origin, bool jumped) {
    PreviousCamera previous{.view_projection = view_projection, .eye = eye, .jumped = true};
    if (history.is_set && !jumped) {
        const Vec3 shift(static_cast<float>(origin[0] - history.origin[0]),
                         static_cast<float>(origin[1] - history.origin[1]),
                         static_cast<float>(origin[2] - history.origin[2]));
        const Vec3 previous_eye = history.eye - shift;
        const Vec3 step = eye - previous_eye;
        if (compute_dot(step, step) <= kJumpDistance * kJumpDistance) {
            previous = {
                .view_projection =
                    history.view_projection * make_transform(shift, {}, Vec3(1.0F, 1.0F, 1.0F)),
                .eye = previous_eye,
                .jumped = false,
            };
        }
    }
    history = {.is_set = true, .view_projection = view_projection, .eye = eye, .origin = origin};
    return previous;
}

Mat4 make_view_projection(float aspect, const Camera& camera) {
    return make_perspective(camera.fov_y_radians, aspect, camera.near, camera.far) *
           make_look_at(camera.position, camera.target, Vec3(0.0F, 1.0F, 0.0F));
}

DoorwayArea get_doorway_area(float aspect, Extent world, const Scene& scene) {
    // Two pixels, which is more than the jitter.
    const float margin_x = 4.0F / static_cast<float>(std::max(world.width, 1U));
    const float margin_y = 4.0F / static_cast<float>(std::max(world.height, 1U));
    DoorwayArea area{
        .left = -1.0F - margin_x,
        .top = -1.0F - margin_y,
        .right = 1.0F + margin_x,
        .bottom = 1.0F + margin_y,
        .pixels = {},
    };
    if (const std::optional<std::array<float, 4>> bounds = find_doorway_bounds(aspect, scene)) {
        area.left = std::clamp((*bounds)[0] - margin_x, area.left, area.right);
        area.top = std::clamp((*bounds)[1] - margin_y, area.top, area.bottom);
        area.right = std::clamp((*bounds)[2] + margin_x, area.left, area.right);
        area.bottom = std::clamp((*bounds)[3] + margin_y, area.top, area.bottom);
    }
    const auto pixel = [](float at, std::uint32_t size, bool round_up) {
        const float exact = (at + 1.0F) * 0.5F * static_cast<float>(size);
        const float rounded = round_up ? std::ceil(exact) : std::floor(exact);
        return static_cast<std::int32_t>(std::clamp(rounded, 0.0F, static_cast<float>(size)));
    };
    const std::int32_t left = pixel(area.left, world.width, false);
    const std::int32_t top = pixel(area.top, world.height, false);
    const std::int32_t right = std::max(pixel(area.right, world.width, true), left);
    const std::int32_t bottom = std::max(pixel(area.bottom, world.height, true), top);
    area.pixels = {
        .offset = {.x = left, .y = top},
        .extent =
            {
                .width = static_cast<std::uint32_t>(right - left),
                .height = static_cast<std::uint32_t>(bottom - top),
            },
    };
    return area;
}

CullView make_cull_view(float aspect, const Scene& scene, const Camera& camera, const View& view,
                        const std::array<std::int64_t, 3>& origin, const DoorwayArea& area) {
    CullView cull_view;
    const Mat4 view_projection = make_view_projection(aspect, camera);
    const auto row = [&view_projection](int number) {
        return std::array{
            view_projection.get(0, number),
            view_projection.get(1, number),
            view_projection.get(2, number),
            view_projection.get(3, number),
        };
    };
    // A point is inside if x - left * w and right * w - x are not
    // negative, and the same for y.
    const std::array<float, 4> w = row(3);
    const std::array<std::tuple<std::array<float, 4>, float, float>, 4> sides = {
        std::tuple{row(0), area.left, 1.0F},
        std::tuple{row(0), area.right, -1.0F},
        std::tuple{row(1), area.top, 1.0F},
        std::tuple{row(1), area.bottom, -1.0F},
    };
    for (std::size_t side = 0; side < sides.size(); ++side) {
        const auto& [values, edge, sign] = sides.at(side);
        std::array<float, 4> plane{};
        for (std::size_t i = 0; i < 4; ++i) {
            plane.at(i) = sign * (values.at(i) - (edge * w.at(i)));
        }
        const float length = std::hypot(plane[0], plane[1], plane[2]);
        if (length > 0.0F) {
            for (float& part : plane) {
                part /= length;
            }
        }
        cull_view.planes.at(side) = plane;
    }
    cull_view.planes.at(4) = get_clip_plane(view);
    cull_view.origin = {
        clamp_metres(origin[0]),
        clamp_metres(origin[1]),
        clamp_metres(origin[2]),
        0,
    };
    cull_view.eye = {
        camera.position.x,
        camera.position.y,
        camera.position.z,
        scene.curve_radius,
    };
    cull_view.curve = {scene.curve_start, 0.0F, 0.0F, 0.0F};
    for (std::size_t ring = 0; ring < std::min(view.rings.size(), kMaxRings); ++ring) {
        cull_view.shifts.at(ring / 4).at(ring % 4) = view.rings[ring].shift;
    }
    return cull_view;
}

std::array<float, 4> get_clip_plane(const View& view) {
    if (view.clip_plane) {
        const float length =
            std::sqrt(compute_dot(view.clip_plane->normal, view.clip_plane->normal));
        if (length > 0.0F) {
            return {
                view.clip_plane->normal.x / length,
                view.clip_plane->normal.y / length,
                view.clip_plane->normal.z / length,
                -view.clip_plane->distance / length,
            };
        }
    }
    return {0.0F, 0.0F, 0.0F, 1.0F};
}

std::int32_t clamp_metres(std::int64_t value) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(
        value, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
}

} // namespace render
