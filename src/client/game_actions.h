#pragma once

#include "bindings/bindings.h"

#include <vector>

// The actions that the game's script `actions` lists. The client knows nothing of what they
// do: it offers a press to the interface, and then gives it to the character's script.
namespace client {

// Call once, before the player's bindings are loaded. A mistake in the script ends the program.
void load_game_actions();

[[nodiscard]] const std::vector<const bindings::Action*>& get_game_actions();

} // namespace client
