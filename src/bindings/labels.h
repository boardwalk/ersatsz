#pragma once

#include "bindings/bindings.h"

#include <SDL3/SDL.h>

#include <string>
#include <string_view>

// What a player is told a button is called: what is printed on it. A
// gamepad's goes by whose it is, so that the lowest face button is Cross on
// one, A on another and B on a third; and a key by what the player's own
// keyboard has in that place.
namespace bindings {

std::string label_of(Button button, SDL_GamepadType type);
// A binding, as "L1 + Cross" or "Back (hold 1 s)".
std::string label_of(const Binding& binding, SDL_GamepadType type);

// A name with '_' for ' ', as words to begin a sentence with: "Look behind".
std::string sentence_of(std::string_view name);

} // namespace bindings
