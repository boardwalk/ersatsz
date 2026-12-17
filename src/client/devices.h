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
//
// A key or button pressed counts as held until a tick has seen it, even if it
// is let go first: however long a frame is, a tap within it is not lost.
class Devices {
public:
    void handle(const SDL_Event& event);
    // A tick has seen what is held: what was pressed and let go since the
    // last tick is held no longer.
    void ticked();

    [[nodiscard]] bool held(SDL_Scancode key) const;
    [[nodiscard]] bool held(SDL_GamepadButton button) const;
    // How far a stick or a trigger is pushed: -1 to 1, a trigger 0 to 1.
    [[nodiscard]] float axis(SDL_GamepadAxis axis) const;

private:
    std::bitset<SDL_SCANCODE_COUNT> keys_;
    std::optional<SDL_JoystickID> pad_;
    std::bitset<SDL_GAMEPAD_BUTTON_COUNT> buttons_;
    // Pressed since the last tick.
    std::bitset<SDL_SCANCODE_COUNT> pressed_keys_;
    std::bitset<SDL_GAMEPAD_BUTTON_COUNT> pressed_buttons_;
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes_{};
};

} // namespace client
