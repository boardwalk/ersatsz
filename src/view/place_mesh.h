#pragma once

#include "render/scene.h"
#include "world/level.h"
#include "world/position.h"

#include <vector>

namespace view {

// Makes one mesh for each roofed place on the map, without the roof.
// docs/map-view.md explains them.
[[nodiscard]] std::vector<render::MeshData> make_place_meshes(const world::Level& level,
                                                              world::Cell origin);

} // namespace view
