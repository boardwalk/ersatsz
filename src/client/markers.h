#pragma once

#include "client/stage_state.h"

#include <vector>

namespace client {

// Crosses on the ground at places that nothing else shows: purple where a
// portal leads, and red at an object without a look. They do not collide.
[[nodiscard]] std::vector<render::Instance> create_markers(const StageState& state,
                                                           const world::Position& view);

} // namespace client
