#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <vector>

// Checks of turns, with kinds made for them. `floor` is level ground around
// `at`.
namespace simcheck {

// Two grabbers want one pile in the same tick. The number of coins must not
// change.
bool check_competing_turns(const std::vector<world::Piece>& floor, const world::Position& at);

// A character is an object. Any turn can read its values, and they leave and
// come back with it, but only the host takes it out.
bool check_character_object(const std::vector<world::Piece>& floor, const world::Position& at);

// A character refuses requests that its kind does not declare.
bool check_refused_requests(const std::vector<world::Piece>& floor, const world::Position& at);

// Objects that move by themselves, with a body and without, do the same again after
// going back to an earlier tick.
bool check_moving_objects();

} // namespace simcheck
