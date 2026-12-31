#pragma once

#include "render/math.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// The input of the renderer, as plain data without Vulkan. docs/render.md
// explains how a picture is drawn.
namespace render {

// In linear light.
struct Color {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;

    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_) : r(r_), g(g_), b(b_) {}
};

// The `far_` fields are its far form (see FarForm). The mesh's colour is
// multiplied by the instance's.
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Color color;
    float far_height = 0.0F;
    Vec3 far_normal;
    Color far_color;
    // From -1 to 1, in units of FarForm::shift.
    float far_east = 0.0F;
    float far_south = 0.0F;
    bool checkered = false;
};

// Triangles are counter-clockwise from outside.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct MeshId {
    std::uint32_t value = 0;
};

// A mesh changes into its far form between the distances `start` and `end`.
// Distance is the larger one of x and z.
struct FarForm {
    Vec3 center;
    float start = 0.0F;
    float end = 0.0F;
    float shift = 0.0F;
};

enum class Group : std::uint8_t {
    Scenery = 0,
    Others = 1,
    Doorways = 2,
    // Meshes from make_lines. The second is visible through everything.
    Lines = 3,
    LinesOnTop = 4,
};
constexpr std::size_t kGroupCount = 5;

constexpr std::size_t kMaxRings = 12;

// A mesh in the world. The renderer keeps it until it is removed.
struct Instance {
    MeshId mesh;
    Group group = Group::Scenery;
    // A mask: it is drawn in each view whose `view_bit` is set here.
    std::uint32_t views = 0;
    // In whole metres. `transform` is relative to this.
    std::array<std::int64_t, 3> origin{};
    Mat4 transform;
    Color color;
    // The index in View::rings, for ground with a far form.
    std::optional<std::uint32_t> ring = std::nullopt;
    // Below 1, only this share of the pixels is drawn, to fade things in.
    float coverage = 1.0F;
    std::optional<Mat4> previous_transform = std::nullopt; // if it moved
};

struct InstanceId {
    std::uint32_t value = 0;
};

struct View {
    std::uint32_t view_bit = 0;
    // One for each block size of the ground, at most kMaxRings.
    std::vector<FarForm> rings;
    // Only draws what is at least `distance` along `normal`.
    struct Plane {
        Vec3 normal;
        float distance = 0.0F;
    };
    std::optional<Plane> clip_plane;
};

struct Camera {
    Vec3 position{0.0F, 0.0F, 10.0F};
    Vec3 target;
    Vec3 up{0.0F, 1.0F, 0.0F}; // not along the view
    float fov_y_radians = 0.8F;
    float near = 0.1F;
    float far = 100'000.0F;
};

// The world behind a doorway. Doorways in it stay empty.
struct DoorwayView {
    Camera camera;
    std::array<std::int64_t, 3> origin{};
    View view;
    // Moves a cube from -1 to 1 onto the doorway.
    std::optional<Mat4> doorway;
};

// In linear light. The colour is not multiplied by `a`.
struct Rgba {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;
    float a = 1.0F;
};

// The same as in text/fonts.h.
constexpr std::uint32_t kFieldPageTexels = 2048;
constexpr std::uint32_t kFieldPages = 8;

// A rectangle or a glyph on top of the picture. In pixels from the top left.
struct Quad {
    enum class Kind : std::uint8_t { Fill = 0, Glyph = 1 };
    Kind kind = Kind::Fill;
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
    Rgba color;
    // The glyph's place in the distance fields, in texels.
    std::uint32_t page = 0;
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 0.0F;
    float v1 = 0.0F;
    // In pixels. `weight` moves the glyph's edge out, and `softness` blurs it.
    // Both are limited by the field (text::Line::reach).
    float weight = 0.0F;
    float softness = 0.0F;
};

struct Scene {
    Camera camera;
    // In whole metres. Only its changes matter, to know how far things moved.
    std::array<std::int64_t, 3> origin{};
    // The camera is not near its last position, such as after a portal.
    bool jumped = false;
    std::optional<DoorwayView> doorway_view;
    Color background{0.02F, 0.025F, 0.035F};
    // The radius of the planet, or 0 for a flat world. The curve starts at a
    // distance of `curve_start`.
    float curve_radius = 0.0F;
    float curve_start = 500.0F;
    // Two thirds of the colour is gone at this distance. 0 means no haze.
    float haze_distance = 0.0F;
    Vec3 light_direction{-0.4F, -1.0F, -0.3F};
    View view;
    // Also draws the edges of the scenery's triangles, for debugging.
    bool wires = false;
};

constexpr std::size_t kMaxPanes = 4;

// All values are from 0 to 1.
struct Pane {
    float left = 0.0F;
    float top = 0.0F;
    float width = 1.0F;
    float height = 1.0F;
    Scene scene;
};

// Panes must not overlap. Each continues the scene that had its index in the
// last picture.
struct Picture {
    std::vector<Pane> panes;
    std::vector<Quad> overlay;
    // From a third to 1. FSR 3 scales the scene up to the size of the pane.
    float render_scale = 1.0F;
    // From 0 to 1, as in AMD's FSR 3. 0 still sharpens a little.
    float sharpening = 0.8F;
};

} // namespace render
