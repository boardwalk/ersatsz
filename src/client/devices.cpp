#include "client/devices.h"

#include <cstddef>

namespace client {

void Devices::handle(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT) {
            keys_[event.key.scancode] = event.key.down;
            if (event.key.down) {
                pressed_keys_[event.key.scancode] = true;
            }
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!pad_) {
            pad_ = event.gdevice.which;
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (pad_ == event.gdevice.which) {
            pad_.reset();
            buttons_.reset();
            pressed_buttons_.reset();
            axes_ = {};
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (pad_ == event.gbutton.which && event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            buttons_[event.gbutton.button] = event.gbutton.down;
            if (event.gbutton.down) {
                pressed_buttons_[event.gbutton.button] = true;
            }
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (pad_ == event.gaxis.which && event.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
            axes_.at(event.gaxis.axis) = static_cast<float>(event.gaxis.value) / 32767.0F;
        }
        break;
    default:
        break;
    }
}

void Devices::ticked() {
    pressed_keys_.reset();
    pressed_buttons_.reset();
}

bool Devices::held(SDL_Scancode key) const {
    if (key < 0 || key >= SDL_SCANCODE_COUNT) {
        return false;
    }
    const auto at = static_cast<std::size_t>(key);
    return keys_[at] || pressed_keys_[at];
}

bool Devices::held(SDL_GamepadButton button) const {
    if (button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) {
        return false;
    }
    const auto at = static_cast<std::size_t>(button);
    return buttons_[at] || pressed_buttons_[at];
}

float Devices::axis(SDL_GamepadAxis axis) const {
    return axis >= 0 && axis < SDL_GAMEPAD_AXIS_COUNT ? axes_.at(static_cast<std::size_t>(axis))
                                                      : 0.0F;
}

} // namespace client
