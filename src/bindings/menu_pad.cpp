#include "bindings/menu_pad.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace bindings {

namespace {

constexpr timing::Duration kFirstRepeat = std::chrono::milliseconds(400);
constexpr timing::Duration kNextRepeat = std::chrono::milliseconds(90);

// The stick counts when it is pushed this far, until it is back at the second.
constexpr float kPushed = 0.6F;
constexpr float kReleased = 0.4F;

float measure_along(const std::array<float, 2>& stick, Uint8 way) {
    switch (way) {
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return -stick[0];
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return stick[0];
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return -stick[1];
    default:
        return stick[1];
    }
}

std::optional<Uint8> find_way(const std::array<float, 2>& stick, std::optional<Uint8> last) {
    // Near a diagonal it keeps the last way, so that it does not go back and forth.
    const float farthest = std::max(std::abs(stick[0]), std::abs(stick[1]));
    if (last && measure_along(stick, *last) >= std::max(kReleased, farthest * 0.7F)) {
        return last;
    }
    if (farthest < kPushed) {
        return std::nullopt;
    }
    if (std::abs(stick[0]) > std::abs(stick[1])) {
        return stick[0] < 0.0F ? SDL_GAMEPAD_BUTTON_DPAD_LEFT : SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    }
    return stick[1] < 0.0F ? SDL_GAMEPAD_BUTTON_DPAD_UP : SDL_GAMEPAD_BUTTON_DPAD_DOWN;
}

SDL_Event make_press(SDL_JoystickID which, Uint8 button) {
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    event.gbutton.which = which;
    event.gbutton.button = button;
    event.gbutton.down = true;
    return event;
}

} // namespace

void MenuPad::keep(Pad& pad, const SDL_Event& event, bool used) {
    if (used) {
        pad.held = event;
        pad.next.reset();
    }
}

void MenuPad::release(Pad& pad, Uint8 button) {
    if (pad.held && pad.held->gbutton.button == button) {
        pad.held.reset();
    }
}

bool MenuPad::handle(const SDL_Event& event, bool taken, const Send& send) {
    const bool used = taken || send(event, false);
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        keep(pads_[event.gbutton.which], event, used && !taken);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        release(pads_[event.gbutton.which], event.gbutton.button);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        if (event.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTX &&
            event.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY) {
            break;
        }
        Pad& pad = pads_[event.gaxis.which];
        pad.stick.at(event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? 0 : 1) =
            static_cast<float>(event.gaxis.value) / 32767.0F;
        const std::optional<Uint8> way = find_way(pad.stick, pad.way);
        if (way == pad.way) {
            break;
        }
        if (pad.way) {
            release(pad, *pad.way);
        }
        pad.way = way;
        if (way && !taken) {
            const SDL_Event pressed = make_press(event.gaxis.which, *way);
            keep(pad, pressed, send(pressed, false));
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_REMOVED:
        pads_.erase(event.gdevice.which);
        break;
    default:
        break;
    }
    return used;
}

void MenuPad::update(timing::Time now, const Send& send) {
    for (auto& [which, pad] : pads_) {
        if (!pad.held) {
            continue;
        }
        if (!pad.next) {
            pad.next = now + kFirstRepeat;
        } else if (now >= *pad.next) {
            pad.next = now + kNextRepeat;
            if (!send(*pad.held, true)) {
                pad.held.reset();
            }
        }
    }
}

} // namespace bindings
