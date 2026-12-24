#pragma once

#include "render/math.h"
#include "render/renderer.h"
#include "render/scene.h"
#include "render/vk.h"

#include <array>
#include <cstdint>

// The maths of a view: its matrix, the part of the screen it covers, and the
// planes that cull.slang tests against.
namespace render {

// The part of a pane that shows a doorway's view, in clip space and in pixels.
// A little larger than the doorway.
struct DoorwayArea {
    float left = -1.0F;
    float top = -1.0F;
    float right = 1.0F;
    float bottom = 1.0F;
    VkRect2D pixels{};
};

// In cull.slang.
struct CullView {
    std::array<std::array<float, 4>, 5> planes{};
    std::array<std::int32_t, 4> origin{};
    std::array<float, 4> eye{};   // with the curve's radius
    std::array<float, 4> curve{}; // the curve's start
    std::array<std::array<float, 4>, kMaxRings / 4> shifts{};
};

// The camera of a view in the last frame.
struct CameraHistory {
    bool is_set = false;
    Mat4 view_projection; // without the jitter
    Vec3 eye;
    std::array<std::int64_t, 3> origin{};
};

// Relative to the origin of this frame. After a jump, the current camera.
struct PreviousCamera {
    Mat4 view_projection;
    Vec3 eye;
    bool jumped = true;
};

// Stores the current camera and returns the last one.
[[nodiscard]] PreviousCamera update_camera_history(CameraHistory& history,
                                                   const Mat4& view_projection, Vec3 eye,
                                                   const std::array<std::int64_t, 3>& origin,
                                                   bool jumped);

// `aspect` is the width of the pane divided by its height, here and below.
[[nodiscard]] Mat4 make_view_projection(float aspect, const Camera& camera);

// The whole pane, unless the doorway is in front of the camera.
[[nodiscard]] DoorwayArea get_doorway_area(float aspect, Extent world, const Scene& scene);

// The planes are the sides of `area`.
[[nodiscard]] CullView make_cull_view(float aspect, const Scene& scene, const Camera& camera,
                                      const View& view, const std::array<std::int64_t, 3>& origin,
                                      const DoorwayArea& area);

// A point is kept if its dot product with xyz, plus w, is not negative.
[[nodiscard]] std::array<float, 4> get_clip_plane(const View& view);

[[nodiscard]] std::int32_t clamp_metres(std::int64_t value);

} // namespace render
