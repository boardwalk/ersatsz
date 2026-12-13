#pragma once

#include "render/scene.h"
#include "world/dungeon.h"
#include "world/position.h"

#include <cstdint>
#include <optional>

namespace client {

// A square stretch of the made-up land in world/land.h, in blocks of one
// size.
struct LandPatch {
    // The land it is part of.
    world::Land land;
    // Its north-west corner, how many blocks it is across each way, and how
    // many cells a block is.
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t blocks = 0;
    std::int32_t block = 0;
    // A square inside it that is left out, because it is drawn in smaller
    // blocks: its north-west corner and how many cells it is across. Nothing
    // is left out if that is none.
    std::int32_t hole_x = 0;
    std::int32_t hole_z = 0;
    std::int32_t hole_across = 0;
    // Whether blocks twice the size carry on from its outer edge. If so, the
    // edge takes its heights from those, so that the two meet with no gap.
    bool stitched = false;
    // If it stands alone: how far down it goes, in cells. It is then given
    // sides and a bottom, like a thing with nothing round it.
    std::optional<std::int32_t> bottom;
};

// The surface of a patch of land: every face of its ground that has air
// against it, each seen only from the air's side, measured from `origin`.
[[nodiscard]] render::MeshData land_surface(const LandPatch& patch, world::Cell origin);

} // namespace client
