#pragma once

#include "sim/body.h"
#include "sim/sim.h"

namespace sim {

// Moves a character for one tick. One that falls below `fall_limit` goes back
// to where it last stood safely.
void step_character(Controller& controller, Body& body, const Input& input, float fall_limit);

// The input that makes a body walk at this velocity, up to running speed.
[[nodiscard]] Input make_walk_input(world::Vec3 velocity);

} // namespace sim
