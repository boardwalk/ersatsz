#pragma once

#include "render/scene.h"

// Meshes worked out from their dimensions.
namespace render {

// A cube from -1 to 1 on every axis, with flat faces.
MeshData cube();

// A ball of radius 1.
MeshData sphere();

// A capsule standing along y: a cylinder of the given radius whose straight
// part is twice half_height long, with a half ball on each end.
MeshData capsule(float radius, float half_height);

} // namespace render
