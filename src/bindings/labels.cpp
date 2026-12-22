#include "bindings/labels.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string_view>

namespace bindings {

namespace {

enum class Make : std::uint8_t { PlayStation, Nintendo, Other };

Make make_of(SDL_GamepadType type) {
    switch (type) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return Make::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return Make::Nintendo;
    default:
        return Make::Other;
    }
}

const char* face_label(SDL_GamepadButton button, SDL_GamepadType type) {
    // One SDL cannot place has its buttons called as most are.
    const SDL_GamepadType known =
        type == SDL_GAMEPAD_TYPE_UNKNOWN ? SDL_GAMEPAD_TYPE_STANDARD : type;
    switch (SDL_GetGamepadButtonLabelForType(known, button)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A:
        return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B:
        return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X:
        return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y:
        return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
        return "Cross";
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
        return "Circle";
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
        return "Square";
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
        return "Triangle";
    default:
        return nullptr;
    }
}

// What a gamepad's other buttons are called by each make.
struct PadLabel {
    Button button;
    const char* playstation;
    const char* nintendo;
    const char* other;
};
constexpr std::array kPadLabels = {
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER),
        .playstation = "L1",
        .nintendo = "L",
        .other = "LB",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER),
        .playstation = "R1",
        .nintendo = "R",
        .other = "RB",
    },
    PadLabel{
        .button = kFirstTrigger,
        .playstation = "L2",
        .nintendo = "ZL",
        .other = "LT",
    },
    PadLabel{
        .button = kFirstTrigger + 1,
        .playstation = "R2",
        .nintendo = "ZR",
        .other = "RT",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_LEFT_STICK),
        .playstation = "L3",
        .nintendo = "Left stick click",
        .other = "LS",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_RIGHT_STICK),
        .playstation = "R3",
        .nintendo = "Right stick click",
        .other = "RS",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_BACK),
        .playstation = "Create",
        .nintendo = "Minus",
        .other = "View",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_START),
        .playstation = "Options",
        .nintendo = "Plus",
        .other = "Menu",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_GUIDE),
        .playstation = "PS",
        .nintendo = "Home",
        .other = "Guide",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_DPAD_UP),
        .playstation = "D-pad up",
        .nintendo = "D-pad up",
        .other = "D-pad up",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
        .playstation = "D-pad down",
        .nintendo = "D-pad down",
        .other = "D-pad down",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
        .playstation = "D-pad left",
        .nintendo = "D-pad left",
        .other = "D-pad left",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
        .playstation = "D-pad right",
        .nintendo = "D-pad right",
        .other = "D-pad right",
    },
    PadLabel{
        .button = pad(SDL_GAMEPAD_BUTTON_TOUCHPAD),
        .playstation = "Touchpad",
        .nintendo = "Touchpad",
        .other = "Touchpad",
    },
};

// PlayStation's Create was called something else on each before it.
const char* back_label(SDL_GamepadType type) {
    if (type == SDL_GAMEPAD_TYPE_PS4) {
        return "Share";
    }
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_XBOX360 ? "Select" : nullptr;
}

std::string pad_label(Button button, SDL_GamepadType type) {
    if (button < kFirstTrigger) {
        if (const char* face =
                face_label(static_cast<SDL_GamepadButton>(button - kFirstPad), type)) {
            return face;
        }
    }
    if (button == pad(SDL_GAMEPAD_BUTTON_BACK)) {
        if (const char* back = back_label(type)) {
            return back;
        }
    }
    for (const PadLabel& label : kPadLabels) {
        if (label.button == button) {
            switch (make_of(type)) {
            case Make::PlayStation:
                return label.playstation;
            case Make::Nintendo:
                return label.nintendo;
            case Make::Other:
                return label.other;
            }
        }
    }
    // A paddle or something else few have: as the file calls it.
    return sentence_of(name_of(button).substr(std::string_view("pad:").size()));
}

std::string key_label(Button button) {
    const auto code = static_cast<SDL_Scancode>(button);
    const std::string name = SDL_GetKeyName(SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false));
    return name.empty() ? std::string(SDL_GetScancodeName(code)) : name;
}

std::string four_label(const Four& four, SDL_GamepadType type) {
    if (four.front() == pad(SDL_GAMEPAD_BUTTON_DPAD_UP)) {
        return "D-pad";
    }
    if (four == Four{SDL_SCANCODE_UP, SDL_SCANCODE_LEFT, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT}) {
        return "Arrow keys";
    }
    std::string label;
    for (const Button button : four) {
        label += (label.empty() ? "" : " ") + label_of(button, type);
    }
    return label;
}

} // namespace

std::string sentence_of(std::string_view name) {
    std::string words(name);
    for (char& c : words) {
        c = c == '_' ? ' ' : c;
    }
    if (!words.empty() && words.front() >= 'a' && words.front() <= 'z') {
        words.front() = static_cast<char>(words.front() - 'a' + 'A');
    }
    return words;
}

std::string label_of(Button button, SDL_GamepadType type) {
    if (button < kFirstPad) {
        return key_label(button);
    }
    if (button < kFirstMouse) {
        return pad_label(button, type);
    }
    constexpr std::array<const char*, 7> kMouse = {
        "Left click", "Middle click", "Right click", "Mouse 4", "Mouse 5", "Wheel up", "Wheel down",
    };
    return kMouse.at(static_cast<std::size_t>(button) - kFirstMouse - SDL_BUTTON_LEFT);
}

std::string label_of(const Binding& binding, SDL_GamepadType type) {
    std::string label;
    for (const Button button : binding.with) {
        label += label_of(button, type) + " + ";
    }
    if (const Button* button = std::get_if<Button>(&binding.input)) {
        label += label_of(*button, type);
    } else if (const Stick* stick = std::get_if<Stick>(&binding.input)) {
        label += *stick == Stick::Left ? "Left stick" : "Right stick";
    } else if (const Four* four = std::get_if<Four>(&binding.input)) {
        label += four_label(*four, type);
    } else {
        label += "move mouse";
    }
    if (binding.way == Way::Tap) {
        label += " (tap)";
    } else if (binding.way == Way::Hold) {
        std::array<char, 32> hold{};
        std::snprintf(hold.data(), hold.size(), " (hold %g s)", static_cast<double>(binding.hold));
        label += binding.hold == kHold ? " (hold)" : hold.data();
    }
    return label;
}

} // namespace bindings
