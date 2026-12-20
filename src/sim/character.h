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

// What a thing that walks asks of its body, to go over the ground at a
// velocity: as a player asks of a character, and so no faster than one
// runs.
[[nodiscard]] Input walking(world::Vec3 velocity);

// A character's turn among the things, before it is moved: it takes any
// key it has come to that lies there, which is its own from the end of the
// tick, unless another took it first; and it asks any door it has come up
// to to open. A key is a thing of the kind "key" and a door one of the
// kind "door", which carries how big it is (kBox). Whether a door opens is
// the door's to say, a tick later.
void use_locks(Turn& turn);

} // namespace sim
