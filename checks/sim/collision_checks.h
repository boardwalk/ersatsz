#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <vector>

namespace simcheck {

// The collisions a simulation reports must be the ones it has. `floor` is level
// ground around `at`.
bool check_collisions(const std::vector<world::Piece>& floor, const world::Position& at);

} // namespace simcheck
