#pragma once

#include "sim/body.h"
#include "sim/sim.h"

namespace sim {

// One tick of a character: what its player asks of it, done to its body by
// the rules a character goes by. Walking, it runs where it is asked along
// the ground, jumps, and falls; flying (kFlying), it goes where it is asked
// through anything. After a fall out of the world, which ends below
// `fall_ends`, it is put back where it last stood safely.
//
// This is the whole of what a character does by itself, and it is written
// against a body alone (sim/body.h): it knows nothing of partitions or of
// the physics engine.
void step_character(Controller& controller, Body& body, const Input& input, float fall_ends);

// What an object that walks asks of its body, to go over the ground at a
// velocity: as a player asks of a character, and so no faster than one
// runs.
[[nodiscard]] Input walking(world::Vec3 velocity);

} // namespace sim
