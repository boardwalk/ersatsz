#pragma once

#include "render/scene.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>

// Meshes for the surface of the land. docs/land-drawing.md explains them.
namespace view {

// A square part of the land, in blocks of one size.
struct LandPatch {
    world::Land land;
    // The north-west corner, in cells.
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t block_count = 0;
    std::int32_t block_size = 0;
    // The mesh also stores its shape in blocks twice the size, and changes
    // into it with distance.
    bool has_far_form = false;
    bool has_hollows = true;
};

// Vertices are relative to `origin`.
[[nodiscard]] render::MeshData make_land_mesh(const LandPatch& patch, world::Cell origin);

} // namespace view
