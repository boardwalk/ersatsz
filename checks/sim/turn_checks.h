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

// A melee attack hurts what its hit shape touches, once for each press, and not
// through a wall. Uses the game's own character.
bool check_melee_attack(const std::vector<world::Piece>& floor, const world::Position& at);

// A character refuses requests that its kind does not declare, and nothing that
// a player can send makes a script fail, which would stop the program.
bool check_any_input(const std::vector<world::Piece>& floor, const world::Position& at);

} // namespace simcheck
