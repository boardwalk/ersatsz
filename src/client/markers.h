#pragma once

#include "render/renderer.h"
#include "sim/sim.h"
#include "world/level.h"

#include <deque>
#include <vector>

namespace client {

// Crosses on the ground at places that nothing else shows: purple where a
// portal leads, and red at a spawner. They do not collide.
[[nodiscard]] std::vector<render::Instance> create_markers(const sim::Simulation& simulation,
                                                           const std::deque<world::Portal>& portals,
                                                           const world::Position& view,
                                                           render::MeshId cube);

} // namespace client
