#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <vector>

namespace simcheck {

// The collisions a simulation reports must be the ones it has. `floor` is level
// ground around `at`.
bool check_collisions(const std::vector<world::Piece>& floor, const world::Position& at);

// A character must walk over a body that has a low capsule.
bool check_low_body(const std::vector<world::Piece>& floor, const world::Position& at);

// Of two bodies with low capsules, one must rest on the other. If each rested on the
// other, both would rise into the air.
bool check_pile(const std::vector<world::Piece>& floor, const world::Position& at);

// Of two walls hit at the same moment, the one that counts must not depend on what was
// solid before.
bool check_flush_walls();

// The longest tick must not let a fast body pass through a thin floor.
bool check_longest_tick();

} // namespace simcheck
