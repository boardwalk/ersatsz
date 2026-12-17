#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <bitset>
#include <optional>

namespace client {

// What the player's keyboard and gamepad are holding, known only from the
// events that come to the stage, and never asked of the devices themselves:
// so that a recording of the events is all it takes to play a session again.
// It follows the first gamepad to come and goes with it.
class Devices {
public:
    void handle(const SDL_Event& event);

    [[nodiscard]] bool held(SDL_Scancode key) const;
    [[nodiscard]] bool held(SDL_GamepadButton button) const;
    // How far a stick or a trigger is pushed: -1 to 1, a trigger 0 to 1.
    [[nodiscard]] float axis(SDL_GamepadAxis axis) const;

private:
    std::bitset<SDL_SCANCODE_COUNT> keys_;
    std::optional<SDL_JoystickID> pad_;
    std::bitset<SDL_GAMEPAD_BUTTON_COUNT> buttons_;
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes_{};
};

} // namespace client
