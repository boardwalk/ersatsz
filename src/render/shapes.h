#pragma once

#include "render/scene.h"

#include <span>

namespace render {

// From -1 to 1 on each axis.
MeshData make_cube();

// Has a radius of 1.
MeshData make_sphere();

// Stands along y. The straight part is 2 * half_height long.
MeshData make_capsule(float radius, float half_height);

// Makes lines for Group::Lines from triangles, three corners each. Edges in
// the middle of a flat surface are left out.
MeshData make_edges(std::span<const Vec3> triangles);

// Makes one line from each pair of points.
MeshData make_lines(std::span<const Vec3> ends);

} // namespace render
