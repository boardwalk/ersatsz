#include "client/interface_events.h"

#include <array>
#include <cctype>
#include <string>

namespace client {

namespace {

const char* mouse_button(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return "left";
    case SDL_BUTTON_MIDDLE:
        return "middle";
    case SDL_BUTTON_RIGHT:
        return "right";
    case SDL_BUTTON_X1:
        return "x1";
    case SDL_BUTTON_X2:
        return "x2";
    default:
        return "other";
    }
}

// A key as SDL names it, in lower case with '_' for ' '.
std::string key_name(SDL_Keycode key) {
    std::string name = SDL_GetKeyName(key);
    for (char& c : name) {
        c = c == ' ' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name.empty() ? "unknown" : name;
}

const char* pad_button(Uint8 button) {
    static constexpr std::array<const char*, SDL_GAMEPAD_BUTTON_COUNT> kNames = {
        "south",          "east",          "west",         "north",         "back",
        "guide",          "start",         "left_stick",   "right_stick",   "left_shoulder",
        "right_shoulder", "dpad_up",       "dpad_down",    "dpad_left",     "dpad_right",
        "misc1",          "right_paddle1", "left_paddle1", "right_paddle2", "left_paddle2",
        "touchpad",       "misc2",         "misc3",        "misc4",         "misc5",
        "misc6",
    };
    return button < kNames.size() ? kNames.at(button) : "other";
}

const char* pad_axis(Uint8 axis) {
    static constexpr std::array<const char*, SDL_GAMEPAD_AXIS_COUNT> kNames = {
        "left_x", "left_y", "right_x", "right_y", "left_trigger", "right_trigger",
    };
    return axis < kNames.size() ? kNames.at(axis) : "other";
}

} // namespace

std::optional<interface::Event> interface_event(const SDL_Event& event, float points) {
    interface::Event given;
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        given.kind = "mouse_move";
        given.x = event.motion.x * points;
        given.y = event.motion.y * points;
        return given;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        given.kind = event.button.down ? "mouse_down" : "mouse_up";
        given.name = mouse_button(event.button.button);
        given.x = event.button.x * points;
        given.y = event.button.y * points;
        return given;
    case SDL_EVENT_MOUSE_WHEEL:
        given.kind = "wheel";
        given.x = event.wheel.x;
        given.y = event.wheel.y;
        return given;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        given.kind = event.key.down ? "key_down" : "key_up";
        given.name = key_name(event.key.key);
        given.repeated = event.key.repeat;
        given.shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
        given.ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
        given.alt = (event.key.mod & SDL_KMOD_ALT) != 0;
        return given;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        given.kind = event.gbutton.down ? "pad_down" : "pad_up";
        given.name = pad_button(event.gbutton.button);
        return given;
    case SDL_EVENT_TEXT_INPUT:
        given.kind = "text";
        given.text = event.text.text != nullptr ? event.text.text : "";
        return given;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        given.kind = "pad_axis";
        given.name = pad_axis(event.gaxis.axis);
        given.value = static_cast<float>(event.gaxis.value) / 32767.0F;
        return given;
    default:
        return std::nullopt;
    }
}

namespace {

// What is pressed and let go, as one number: a key by where it is on the
// keyboard, a button of the mouse, or a button of one of the gamepads.
// Nothing for an event that is neither.
std::optional<std::uint64_t> pressed_of(const SDL_Event& event) {
    constexpr std::uint64_t kKey = 1ULL << 56U;
    constexpr std::uint64_t kMouse = 2ULL << 56U;
    constexpr std::uint64_t kPad = 3ULL << 56U;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return kKey | static_cast<std::uint64_t>(event.key.scancode);
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return kMouse | event.button.button;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return kPad | (static_cast<std::uint64_t>(event.gbutton.which) << 8U) |
               event.gbutton.button;
    default:
        return std::nullopt;
    }
}

bool lets_go(const SDL_Event& event) {
    return event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
           event.type == SDL_EVENT_GAMEPAD_BUTTON_UP;
}

} // namespace

std::optional<SDL_Event> StageShare::of(const SDL_Event& event, bool taken) {
    if (const std::optional<std::uint64_t> pressed = pressed_of(event)) {
        if (lets_go(event)) {
            return held_.erase(*pressed) > 0 ? std::optional(event) : std::nullopt;
        }
        if (taken) {
            return std::nullopt;
        }
        held_.insert(*pressed);
        return event;
    }
    if (!taken) {
        return event;
    }
    if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        SDL_Event at_rest = event;
        at_rest.gaxis.value = 0;
        return at_rest;
    }
    return std::nullopt;
}

} // namespace client
