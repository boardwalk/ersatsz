#pragma once

#include "render/scene.h"
#include "world/level.h"
#include "world/position.h"

#include <vector>

namespace view {

// What the map shows of a level's roofed places (docs/map-view.md): a mesh
// for each, in the order of the level's spaces, measured from `origin`.
//
// A place is drawn as its hollow: its floors, and the walls round it,
// facing into it, which from outside drop away, so that looked down on
// from any side it is a cutaway, with no roof. Where it opens onto any
// other place, or the open air, its walls and floors have gaps. What
// stands in it, the pieces whose bounds share space with its air, is drawn
// with it as itself.
[[nodiscard]] std::vector<render::MeshData> place_meshes(const world::Level& level,
                                                         world::Cell origin);

} // namespace view
