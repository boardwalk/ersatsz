#include "bindings/labels.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <variant>

namespace bindings {

namespace {

enum class Maker : std::uint8_t { PlayStation, Nintendo, Other };

Maker get_maker(SDL_GamepadType type) {
    switch (type) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return Maker::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return Maker::Nintendo;
    default:
        return Maker::Other;
    }
}

const char* get_face_label(SDL_GamepadButton button, SDL_GamepadType type) {
    // Unknown gamepads use the most common names.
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

struct PadLabel {
    Button button;
    const char* playstation;
    const char* nintendo;
    const char* other;
};
constexpr std::array kPadLabels = {
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER),
        .playstation = "L1",
        .nintendo = "L",
        .other = "LB",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER),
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
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_LEFT_STICK),
        .playstation = "L3",
        .nintendo = "Left stick click",
        .other = "LS",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_RIGHT_STICK),
        .playstation = "R3",
        .nintendo = "Right stick click",
        .other = "RS",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_BACK),
        .playstation = "Create",
        .nintendo = "Minus",
        .other = "View",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_START),
        .playstation = "Options",
        .nintendo = "Plus",
        .other = "Menu",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_GUIDE),
        .playstation = "PS",
        .nintendo = "Home",
        .other = "Guide",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP),
        .playstation = "D-pad up",
        .nintendo = "D-pad up",
        .other = "D-pad up",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
        .playstation = "D-pad down",
        .nintendo = "D-pad down",
        .other = "D-pad down",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
        .playstation = "D-pad left",
        .nintendo = "D-pad left",
        .other = "D-pad left",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
        .playstation = "D-pad right",
        .nintendo = "D-pad right",
        .other = "D-pad right",
    },
    PadLabel{
        .button = get_pad_button(SDL_GAMEPAD_BUTTON_TOUCHPAD),
        .playstation = "Touchpad",
        .nintendo = "Touchpad",
        .other = "Touchpad",
    },
};

// Older controllers have other names for this button.
const char* get_back_label(SDL_GamepadType type) {
    if (type == SDL_GAMEPAD_TYPE_PS4) {
        return "Share";
    }
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_XBOX360 ? "Select" : nullptr;
}

std::string make_pad_label(Button button, SDL_GamepadType type) {
    if (button < kFirstTrigger) {
        if (const char* face =
                get_face_label(static_cast<SDL_GamepadButton>(button - kFirstPad), type)) {
            return face;
        }
    }
    if (button == get_pad_button(SDL_GAMEPAD_BUTTON_BACK)) {
        if (const char* back = get_back_label(type)) {
            return back;
        }
    }
    for (const PadLabel& label : kPadLabels) {
        if (label.button == button) {
            switch (get_maker(type)) {
            case Maker::PlayStation:
                return label.playstation;
            case Maker::Nintendo:
                return label.nintendo;
            case Maker::Other:
                return label.other;
            }
        }
    }
    // Rare buttons, such as paddles.
    return make_sentence(get_button_name(button).substr(std::string_view("pad:").size()));
}

std::string make_key_label(Button button) {
    const auto code = static_cast<SDL_Scancode>(button);
    const std::string name = SDL_GetKeyName(SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false));
    return name.empty() ? std::string(SDL_GetScancodeName(code)) : name;
}

std::string make_four_label(const FourButtons& four, SDL_GamepadType type) {
    if (four.front() == get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP)) {
        return "D-pad";
    }
    if (four ==
        FourButtons{SDL_SCANCODE_UP, SDL_SCANCODE_LEFT, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT}) {
        return "Arrow keys";
    }
    std::string label;
    for (const Button button : four) {
        label += (label.empty() ? "" : " ") + make_label(button, type);
    }
    return label;
}

struct InputLabeler {
    SDL_GamepadType type;

    std::string operator()(Button button) const {
        return make_label(button, type);
    }
    std::string operator()(Stick stick) const {
        return stick == Stick::Left ? "Left stick" : "Right stick";
    }
    std::string operator()(const FourButtons& four) const {
        return make_four_label(four, type);
    }
    std::string operator()(Motion /*motion*/) const {
        return "move mouse";
    }
};

} // namespace

std::string make_sentence(std::string_view name) {
    std::string words(name);
    for (char& c : words) {
        c = c == '_' ? ' ' : c;
    }
    if (!words.empty() && words.front() >= 'a' && words.front() <= 'z') {
        words.front() = static_cast<char>(words.front() - 'a' + 'A');
    }
    return words;
}

std::string make_label(Button button, SDL_GamepadType type) {
    if (button < kFirstPad) {
        return make_key_label(button);
    }
    if (button < kFirstMouse) {
        return make_pad_label(button, type);
    }
    constexpr std::array<const char*, 7> kMouse = {
        "Left click", "Middle click", "Right click", "Mouse 4", "Mouse 5", "Wheel up", "Wheel down",
    };
    return kMouse.at(static_cast<std::size_t>(button) - kFirstMouse - SDL_BUTTON_LEFT);
}

std::string make_label(const Binding& binding, SDL_GamepadType type) {
    std::string label;
    for (const Button button : binding.modifiers) {
        label += make_label(button, type) + " + ";
    }
    label += std::visit(InputLabeler{type}, binding.input);
    if (binding.press_kind == PressKind::Tap) {
        label += " (tap)";
    } else if (binding.press_kind == PressKind::Hold) {
        std::array<char, 32> hold{};
        std::snprintf(hold.data(), hold.size(), " (hold %g s)",
                      static_cast<double>(binding.hold_seconds));
        label += binding.hold_seconds == kDefaultHoldSeconds ? " (hold)" : hold.data();
    }
    return label;
}

} // namespace bindings
