#pragma once

#include "render/math.h"

#include <cstdint>
#include <vector>

// What to draw, as plain data. The renderer's whole input is a Scene, and a
// Scene knows nothing about the graphics API, so the code that decides what is
// on screen can be written and tested without one.
namespace render {

// Linear, not gamma-encoded.
struct Color {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;

    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_) : r(r_), g(g_), b(b_) {}
};

// A mesh's own colours, one for each corner, are multiplied by the colour of
// the instance that draws it. White leaves the instance's colour as it is.
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Color color;
};

// Triangles, three indices each, counter-clockwise seen from outside.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

// Names a mesh that Renderer::add_mesh has taken.
struct MeshId {
    std::uint32_t value = 0;
};

// One mesh drawn once.
struct Instance {
    MeshId mesh;
    Mat4 transform;
    Color color;
};

struct Camera {
    Vec3 position{0.0F, 0.0F, 10.0F};
    Vec3 target;
    float fov_y_radians = 0.8F;
    float near = 0.1F;
    float far = 500.0F;
};

struct Scene {
    Camera camera;
    Color background{0.02F, 0.025F, 0.035F};
    // The way the light travels, from one sun infinitely far away.
    Vec3 light_direction{-0.4F, -1.0F, -0.3F};
    std::vector<Instance> instances;
};

} // namespace render
