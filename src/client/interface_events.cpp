#include "client/interface_events.h"

#include <array>
#include <cctype>
#include <string>

namespace client {

namespace {

const char* get_mouse_button_name(Uint8 button) {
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

// Uses SDL's name in lower case, with '_' for ' '.
std::string get_key_name(SDL_Keycode key) {
    std::string name = SDL_GetKeyName(key);
    for (char& c : name) {
        c = c == ' ' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name.empty() ? "unknown" : name;
}

const char* get_pad_button_name(Uint8 button) {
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

const char* get_pad_axis_name(Uint8 axis) {
    static constexpr std::array<const char*, SDL_GAMEPAD_AXIS_COUNT> kNames = {
        "left_x", "left_y", "right_x", "right_y", "left_trigger", "right_trigger",
    };
    return axis < kNames.size() ? kNames.at(axis) : "other";
}

} // namespace

std::optional<interface::Event> convert_event(const SDL_Event& event, float points) {
    interface::Event converted;
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        converted.kind = "mouse_move";
        converted.x = event.motion.x * points;
        converted.y = event.motion.y * points;
        return converted;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        converted.kind = event.button.down ? "mouse_down" : "mouse_up";
        converted.name = get_mouse_button_name(event.button.button);
        converted.x = event.button.x * points;
        converted.y = event.button.y * points;
        return converted;
    case SDL_EVENT_MOUSE_WHEEL:
        converted.kind = "wheel";
        converted.x = event.wheel.x;
        converted.y = event.wheel.y;
        return converted;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        converted.kind = event.key.down ? "key_down" : "key_up";
        converted.name = get_key_name(event.key.key);
        converted.repeated = event.key.repeat;
        converted.shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
        converted.ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
        converted.alt = (event.key.mod & SDL_KMOD_ALT) != 0;
        return converted;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        converted.kind = event.gbutton.down ? "pad_down" : "pad_up";
        converted.name = get_pad_button_name(event.gbutton.button);
        return converted;
    case SDL_EVENT_TEXT_INPUT:
        converted.kind = "text";
        converted.text = event.text.text != nullptr ? event.text.text : "";
        return converted;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        converted.kind = "pad_axis";
        converted.name = get_pad_axis_name(event.gaxis.axis);
        converted.value = static_cast<float>(event.gaxis.value) / 32767.0F;
        return converted;
    default:
        return std::nullopt;
    }
}

namespace {

// Returns a code unique across keys, mouse buttons and every gamepad's
// buttons, or nothing if the event is not a press or release.
std::optional<std::uint64_t> get_pressed(const SDL_Event& event) {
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

bool is_release(const SDL_Event& event) {
    return event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
           event.type == SDL_EVENT_GAMEPAD_BUTTON_UP;
}

} // namespace

std::optional<SDL_Event> StageEventFilter::filter(const SDL_Event& event, bool taken) {
    if (const std::optional<std::uint64_t> pressed = get_pressed(event)) {
        if (is_release(event)) {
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
        // Center it, or the stage would keep its last position.
        SDL_Event centered = event;
        centered.gaxis.value = 0;
        return centered;
    }
    return std::nullopt;
}

} // namespace client
