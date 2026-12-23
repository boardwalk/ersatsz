#pragma once

#include "render/scene.h"

namespace render {

// From -1 to 1 on each axis.
MeshData make_cube();

// Has a radius of 1.
MeshData make_sphere();

// Stands along y. The straight part is 2 * half_height long.
MeshData make_capsule(float radius, float half_height);

} // namespace render
