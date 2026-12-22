#include "bindings/bindings.h"

#include "logging/logging.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ranges>
#include <utility>

namespace bindings {

constinit const settings::File kBindings(
    "Which button, stick or key does what. Read when the client starts, and again whenever\n"
    "this file changes. An action commented out is bound as it is unless told otherwise,\n"
    "which it shows: take the -- away to bind it to something else. Each is bound to\n"
    "everything in its list, and to nothing if that is empty: {}. The client writes this file\n"
    "afresh each time it starts, with everything that can be bound, keeping the bindings set\n"
    "here; other comments are not kept.\n"
    "\n"
    "A button is one of\n"
    "    \"key:space\", \"key:a\", \"key:left_shift\", \"key:f5\", \"key:keypad_1\"\n"
    "        a key by where it is, named as on a US keyboard; the comma is \"key:comma\"\n"
    "    \"pad:south\", \"pad:east\", \"pad:west\", \"pad:north\"\n"
    "        a gamepad's face buttons by where they are: south is Cross, or A\n"
    "    \"pad:l1\", \"pad:r1\", \"pad:l2\", \"pad:r2\", \"pad:l3\", \"pad:r3\"\n"
    "        its bumpers, its triggers, and its sticks pressed in\n"
    "    \"pad:dpad_up\", \"pad:dpad_left\", \"pad:dpad_down\", \"pad:dpad_right\"\n"
    "    \"pad:start\", \"pad:back\", \"pad:guide\", \"pad:touchpad\"\n"
    "    \"pad:left_paddle1\", \"pad:left_paddle2\", \"pad:right_paddle1\", \"pad:right_paddle2\"\n"
    "    \"pad:misc1\" to \"pad:misc6\"\n"
    "    \"mouse:left\", \"mouse:middle\", \"mouse:right\", \"mouse:x1\", \"mouse:x2\"\n"
    "    \"mouse:wheel_up\", \"mouse:wheel_down\"\n"
    "and a direction one of\n"
    "    \"pad:left_stick\", \"pad:right_stick\", \"pad:dpad\"\n"
    "    \"keys:w,a,s,d\"\n"
    "        four keys: up, left, down and right");

namespace {

const logging::Tag kLog("bindings");

// A trigger is pressed past the first of these, of 1, and let go short of the
// second.
constexpr float kTriggerDown = 0.5F;
constexpr float kTriggerUp = 0.4F;

// The buttons of a gamepad in the order of SDL_GamepadButton, and after them
// the triggers, those of the mouse from SDL_BUTTON_LEFT, and the wheel.
constexpr std::array<std::string_view, SDL_GAMEPAD_BUTTON_COUNT + 2> kPadNames = {
    "south",
    "east",
    "west",
    "north",
    "back",
    "guide",
    "start",
    "l3",
    "r3",
    "l1",
    "r1",
    "dpad_up",
    "dpad_down",
    "dpad_left",
    "dpad_right",
    "misc1",
    "right_paddle1",
    "left_paddle1",
    "right_paddle2",
    "left_paddle2",
    "touchpad",
    "misc2",
    "misc3",
    "misc4",
    "misc5",
    "misc6",
    "l2",
    "r2",
};
constexpr std::array<std::string_view, 7> kMouseNames = {
    "left", "middle", "right", "x1", "x2", "wheel_up", "wheel_down",
};

// A key as the file names it: as SDL does by where it is, in lower case with
// '_' for ' ', and with words for the two signs the file has another use for.
std::string key_name(SDL_Scancode code) {
    std::string name;
    for (const char c : std::string_view(SDL_GetScancodeName(code))) {
        if (c == ',') {
            name += "comma";
        } else if (c == '+') {
            name += "plus";
        } else {
            name += c == ' ' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return name;
}

std::optional<Button> key_of(std::string_view name) {
    for (int code = SDL_SCANCODE_UNKNOWN + 1; !name.empty() && code < SDL_SCANCODE_COUNT; ++code) {
        if (key_name(static_cast<SDL_Scancode>(code)) == name) {
            return static_cast<Button>(code);
        }
    }
    return std::nullopt;
}

template <std::size_t N>
std::optional<Button> named(const std::array<std::string_view, N>& names, Button first,
                            std::string_view name) {
    const auto found = std::ranges::find(names, name);
    if (found == names.end()) {
        return std::nullopt;
    }
    return static_cast<Button>(first + std::distance(names.begin(), found));
}

std::optional<Binding> pad_binding(std::string_view name) {
    if (name == "left_stick") {
        return Stick::Left;
    }
    if (name == "right_stick") {
        return Stick::Right;
    }
    if (name == "dpad") {
        return Four{
            pad(SDL_GAMEPAD_BUTTON_DPAD_UP),
            pad(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
            pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
            pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
        };
    }
    return named(kPadNames, kFirstPad, name);
}

std::optional<Binding> four_keys(std::string_view names) {
    Four four{};
    std::size_t count = 0;
    for (const auto part : std::views::split(names, ',')) {
        const std::optional<Button> key = key_of(std::string_view(part.begin(), part.end()));
        if (!key || count == four.size()) {
            return std::nullopt;
        }
        four[count] = *key;
        count += 1;
    }
    return count == four.size() ? std::optional<Binding>(four) : std::nullopt;
}

template <typename List, typename One> bool contains(const List& list, const One& one) {
    return std::ranges::find(list, one) != std::ranges::end(list);
}

bool binds(const Layer& layer, Button button) {
    return std::ranges::any_of(layer.actions(), [&](const Action* action) {
        return std::ranges::any_of(action->bound(), [&](const Binding& binding) {
            const Four* four = std::get_if<Four>(&binding);
            return binding == Binding(button) || (four != nullptr && contains(*four, button));
        });
    });
}

bool binds(const Layer& layer, Stick stick) {
    return std::ranges::any_of(layer.actions(), [&](const Action* action) {
        return contains(action->bound(), Binding(stick));
    });
}

// The highest of the layers that has something bound to a button or stick.
template <typename Input> const Layer* taker(const std::vector<const Layer*>& layers, Input input) {
    for (const Layer* layer : std::views::reverse(layers)) {
        if (binds(*layer, input)) {
            return layer;
        }
    }
    return nullptr;
}

} // namespace

std::optional<Binding> binding_of(std::string_view text) {
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view device = text.substr(0, colon);
    const std::string_view name = text.substr(colon + 1);
    if (device == "key") {
        return key_of(name);
    }
    if (device == "keys") {
        return four_keys(name);
    }
    if (device == "pad") {
        return pad_binding(name);
    }
    if (device == "mouse") {
        return named(kMouseNames, kFirstMouse + SDL_BUTTON_LEFT, name);
    }
    return std::nullopt;
}

// It is declared before the program begins, when running out of memory can
// only end it.
// NOLINTNEXTLINE(bugprone-exception-escape)
Action::Action(const Layer& layer, const char* name, Kind kind,
               std::initializer_list<const char*> fallback, const char* help) noexcept
    : Setting(layer, name, help, settings::Reload::Live), layer_(layer), kind_(kind) {
    std::optional<Bound> bound = understood({fallback.begin(), fallback.end()});
    if (!bound) {
        logging::error(kLog, "the action \"{}\" is declared bound to what it cannot be", name);
        std::abort();
    }
    fallback_ = *std::move(bound);
    value_ = fallback_;
    staged_ = fallback_;
    layer.actions_.push_back(this);
}

std::string Action::expected() const {
    return kind_ == Kind::Button
               ? R"(a list of buttons, as { "pad:south", "key:space" })"
               : R"(a list of directions, as { "pad:left_stick", "keys:w,a,s,d" })";
}

std::optional<Action::Bound> Action::understood(std::vector<std::string> texts) const {
    Bound bound{.texts = std::move(texts), .to = {}};
    for (const std::string& text : bound.texts) {
        const std::optional<Binding> binding = binding_of(text);
        if (!binding || std::holds_alternative<Button>(*binding) != (kind_ == Kind::Button)) {
            return std::nullopt;
        }
        bound.to.push_back(*binding);
    }
    return bound;
}

bool Action::stage(const settings::Given& given) const {
    std::vector<std::string> texts;
    if (const std::string* one = std::get_if<std::string>(&given.value)) {
        texts.push_back(*one);
    } else if (const auto* list = std::get_if<settings::Given::Texts>(&given.value)) {
        texts = *list;
    } else {
        return false;
    }
    std::optional<Bound> bound = understood(std::move(texts));
    if (!bound) {
        return false;
    }
    staged_ = *std::move(bound);
    return true;
}

std::vector<Press> Player::handle(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT) {
            return change(key(event.key.scancode), event.key.down, event.key.repeat);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button <= SDL_BUTTON_X2) {
            return change(static_cast<Button>(kFirstMouse + event.button.button), event.button.down,
                          false);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.y != 0.0F) {
            const Button way = event.wheel.y > 0.0F ? kWheelUp : kWheelDown;
            owners_.at(way) = taker(layers_, way);
            return press(way, std::abs(event.wheel.integer_y), std::abs(event.wheel.y));
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (std::size_t button = kFirstPad; button < kFirstMouse; ++button) {
            down_[button] = false;
            pressed_[button] = false;
        }
        axes_ = {};
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            return change(static_cast<Button>(kFirstPad + event.gbutton.button), event.gbutton.down,
                          false);
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return move(event.gaxis);
    default:
        break;
    }
    return {};
}

// A stick's axis only says where it is; a trigger is also a button.
std::vector<Press> Player::move(const SDL_GamepadAxisEvent& moved) {
    if (moved.axis >= SDL_GAMEPAD_AXIS_COUNT) {
        return {};
    }
    const float at = static_cast<float>(moved.value) / 32767.0F;
    axes_.at(moved.axis) = at;
    if (moved.axis < SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        return {};
    }
    const auto trigger =
        static_cast<Button>(kFirstTrigger + moved.axis - SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    const bool was = down_[trigger];
    const bool down = at > (was ? kTriggerUp : kTriggerDown);
    return down != was ? change(trigger, down, false) : std::vector<Press>();
}

// A held key that repeats is not pressed again; but the first that is heard
// of one can be a repeat, if something else had it when it was pressed.
std::vector<Press> Player::change(Button button, bool down, bool repeated) {
    if (!down) {
        down_[button] = false;
        return {};
    }
    if (!repeated || !down_[button]) {
        owners_.at(button) = taker(layers_, button);
    }
    down_[button] = true;
    pressed_[button] = true;
    return repeated ? std::vector<Press>() : press(button, 1, 1.0F);
}

std::vector<Press> Player::press(Button button, int times, float far) {
    std::vector<Press> presses;
    if (const Layer* layer = owners_.at(button)) {
        for (const Action* action : layer->actions()) {
            if (contains(action->bound(), Binding(button))) {
                presses.push_back({.action = action, .times = times, .far = far});
            }
        }
    }
    return presses;
}

bool Player::held(const Action& action) const {
    return std::ranges::any_of(action.bound(), [&](const Binding& binding) {
        const Button* button = std::get_if<Button>(&binding);
        return button != nullptr && held_for(*button, action.layer());
    });
}

// A stick's push for a layer, with nothing inside the dead zone.
Push Player::stick(Stick stick, const Layer& layer) const {
    if (taker(layers_, stick) != &layer) {
        return {};
    }
    const bool left = stick == Stick::Left;
    const Push push{
        .x = axes_.at(left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX),
        .y = -axes_.at(left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY),
    };
    return std::hypot(push.x, push.y) < kStickDeadZone ? Push{} : push;
}

Push Player::pushed(const Action& action) const {
    // Each way is pushed once, however many of its buttons are held.
    std::array<bool, 4> ways{};
    Push push;
    for (const Binding& binding : action.bound()) {
        if (const Stick* bound = std::get_if<Stick>(&binding)) {
            const Push by = stick(*bound, action.layer());
            push.x += by.x;
            push.y += by.y;
        } else if (const Four* four = std::get_if<Four>(&binding)) {
            for (std::size_t way = 0; way < ways.size(); ++way) {
                ways.at(way) = ways.at(way) || held_for(four->at(way), action.layer());
            }
        }
    }
    const auto [up, left, down, right] = ways;
    push.x += (right ? 1.0F : 0.0F) - (left ? 1.0F : 0.0F);
    push.y += (up ? 1.0F : 0.0F) - (down ? 1.0F : 0.0F);
    const float length = std::hypot(push.x, push.y);
    if (length > 1.0F) {
        push.x /= length;
        push.y /= length;
    }
    return push;
}

} // namespace bindings
