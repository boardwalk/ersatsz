#pragma once

#include "bindings/bindings.h"

#include <SDL3/SDL.h>

#include <string>
#include <string_view>

// Names of buttons for the player. They depend on the brand of the gamepad and
// the layout of the keyboard.
namespace bindings {

std::string make_label(Button button, SDL_GamepadType type);
// For example "L1 + Cross" or "Back (hold 1 s)".
std::string make_label(const Binding& binding, SDL_GamepadType type);

// Turns "reset_camera" into "Reset camera".
std::string make_sentence(std::string_view name);

} // namespace bindings
