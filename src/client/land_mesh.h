#pragma once

#include "render/scene.h"
#include "world/dungeon.h"
#include "world/position.h"

#include <cstdint>
#include <optional>

namespace client {

// A square stretch of a land, in blocks of one size: the made-up land of
// world/land.h, or the land of a map.
struct LandPatch {
    // The land it is part of.
    world::Land land;
    // Its north-west corner, how many blocks it is across each way, and how
    // many cells a block is.
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t blocks = 0;
    std::int32_t block = 0;
    // Whether the mesh has a far form, which is the same ground as blocks
    // twice the size have it: how high, which way up, and what colour. Drawn
    // turning into that with distance, the patch has become the same as the
    // bigger blocks that carry on from it by where they take over.
    bool far_form = false;
    // Whether ground in blocks of the same size carries on all round it, as
    // it does round one tile of many. Where its edge has a wall, the wall is
    // then made against that ground. Otherwise its edge has no walls, or,
    // with a bottom, has them all the way down.
    bool joined = false;
    // Whether what is hollowed out of the land shows in it.
    bool hollows = true;
    // If it stands alone: how far down it goes, in cells. It is then given
    // sides and a bottom, like a thing with nothing round it.
    std::optional<std::int32_t> bottom;
};

// The surface of a patch of land: every face of its ground that has air
// against it, each seen only from the air's side, measured from `origin`.
[[nodiscard]] render::MeshData land_surface(const LandPatch& patch, world::Cell origin);

// The same for a patch of the land of a map, which is what land_surface
// gives for one: see client/map_mesh.cpp.
[[nodiscard]] render::MeshData map_surface(const LandPatch& patch, world::Cell origin);

} // namespace client
