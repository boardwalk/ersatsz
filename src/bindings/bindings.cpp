#include "bindings/bindings.h"
#include "bindings/event_time.h"

#include "logging/logging.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <ranges>
#include <system_error>
#include <utility>
#include <variant>

namespace bindings {

constinit const settings::File kBindings(
    "The game's controls. The game reads this file when it starts, and again whenever the\n"
    "file changes. A line that starts with -- shows an action's default binding: remove\n"
    "the -- to change it. An action can have several bindings, or none: {}. The game\n"
    "rewrites this file each time it starts. It keeps the bindings set here, but not other\n"
    "comments.\n"
    "\n"
    "Buttons:\n"
    "    \"key:space\", \"key:a\", \"key:left_shift\", \"key:f5\", \"key:keypad_1\"\n"
    "        keys, named by their position on a US keyboard; the comma is \"key:comma\"\n"
    "    \"pad:south\", \"pad:east\", \"pad:west\", \"pad:north\"\n"
    "        the gamepad's face buttons, named by their position: south is Cross, or A\n"
    "    \"pad:l1\", \"pad:r1\", \"pad:l2\", \"pad:r2\", \"pad:l3\", \"pad:r3\"\n"
    "        the bumpers, the triggers, and clicking the sticks\n"
    "    \"pad:dpad_up\", \"pad:dpad_left\", \"pad:dpad_down\", \"pad:dpad_right\"\n"
    "    \"pad:start\", \"pad:back\", \"pad:guide\", \"pad:touchpad\"\n"
    "    \"pad:left_paddle1\", \"pad:left_paddle2\", \"pad:right_paddle1\", \"pad:right_paddle2\"\n"
    "    \"pad:misc1\" to \"pad:misc6\"\n"
    "    \"mouse:left\", \"mouse:middle\", \"mouse:right\", \"mouse:x1\", \"mouse:x2\"\n"
    "    \"mouse:wheel_up\", \"mouse:wheel_down\"\n"
    "Directions:\n"
    "    \"pad:left_stick\", \"pad:right_stick\", \"pad:dpad\"\n"
    "    \"keys:w,a,s,d\"\n"
    "        four keys: up, left, down and right\n"
    "    \"mouse:right+motion\"\n"
    "        moving the mouse with a button held, only for looking\n"
    "\n"
    "Use + for combinations: \"pad:l1+south\", \"key:left_shift+mouse:left\". If several\n"
    "combinations match, the one with the most buttons wins. A button can also say how it is\n"
    "pressed:\n"
    "    \"pad:back (tap)\"     release it quickly\n"
    "    \"pad:back (hold)\"    hold it for 0.35 seconds\n"
    "    \"pad:back (hold 1)\"  hold it for this many seconds, from 0.1 to 5\n"
    "If a button also has a hold or is part of a combination, its own action happens when it\n"
    "is released.");

namespace {

const logging::Tag kLog("bindings");

constexpr float kMaxTapSeconds = 0.3F;
constexpr float kMinHoldSeconds = 0.1F;
constexpr float kMaxHoldSeconds = 5.0F;
// Moving the mouse this far with a button held counts as using the button.
constexpr float kDragPixels = 4.0F;

// In the order of SDL_GamepadButton, and then the triggers.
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

// SDL's name in lower case. Commas and pluses have a meaning in the file.
std::string make_key_name(SDL_Scancode code) {
    // SDL gives these other names on some systems once a window is open, but the file is
    // read before that.
    switch (code) {
    case SDL_SCANCODE_LALT:
        return "left_alt";
    case SDL_SCANCODE_RALT:
        return "right_alt";
    case SDL_SCANCODE_LGUI:
        return "left_gui";
    case SDL_SCANCODE_RGUI:
        return "right_gui";
    case SDL_SCANCODE_APPLICATION:
        return "application";
    default:
        break;
    }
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

std::optional<Button> find_key(std::string_view name) {
    for (int code = SDL_SCANCODE_UNKNOWN + 1; !name.empty() && code < SDL_SCANCODE_COUNT; ++code) {
        if (make_key_name(static_cast<SDL_Scancode>(code)) == name) {
            return static_cast<Button>(code);
        }
    }
    return std::nullopt;
}

template <std::size_t N>
std::optional<Button> find_button(const std::array<std::string_view, N>& names, Button first,
                                  std::string_view name) {
    const auto found = std::ranges::find(names, name);
    if (found == names.end()) {
        return std::nullopt;
    }
    return static_cast<Button>(first + std::distance(names.begin(), found));
}

using Input = decltype(Binding::input);

std::optional<Input> parse_pad_input(std::string_view name) {
    if (name == "left_stick") {
        return Stick::Left;
    }
    if (name == "right_stick") {
        return Stick::Right;
    }
    if (name == "dpad") {
        return FourButtons{
            get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP),
            get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
            get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
            get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
        };
    }
    return find_button(kPadNames, kFirstPad, name);
}

std::optional<Input> parse_four_keys(std::string_view names) {
    FourButtons four{};
    std::size_t count = 0;
    for (const auto part : std::views::split(names, ',')) {
        const std::optional<Button> key = find_key(std::string_view(part.begin(), part.end()));
        if (!key || count == four.size()) {
            return std::nullopt;
        }
        four[count] = *key;
        count += 1;
    }
    return count == four.size() ? std::optional<Input>(four) : std::nullopt;
}

template <typename List, typename One> bool has_item(const List& list, const One& one) {
    return std::ranges::find(list, one) != std::ranges::end(list);
}

bool is_wheel(Button button) {
    return button == kWheelUp || button == kWheelDown;
}

std::optional<Input> parse_input(std::string_view device, std::string_view name) {
    if (device == "key") {
        return find_key(name);
    }
    if (device == "keys") {
        return parse_four_keys(name);
    }
    if (device == "pad") {
        return parse_pad_input(name);
    }
    if (device == "mouse") {
        return name == "motion" ? std::optional<Input>(Motion{})
                                : find_button(kMouseNames, kFirstMouse + SDL_BUTTON_LEFT, name);
    }
    return std::nullopt;
}

// Removes "(tap)" or "(hold 1)" from the end. Returns false if it is invalid.
bool take_press_kind(std::string_view& text, Binding& binding) {
    if (!text.ends_with(')')) {
        return true;
    }
    const std::size_t open = text.find(" (");
    if (open == std::string_view::npos) {
        return false;
    }
    const std::string_view kind = text.substr(open + 2, text.size() - open - 3);
    text = text.substr(0, open);
    if (kind == "tap") {
        binding.press_kind = PressKind::Tap;
        return true;
    }
    binding.press_kind = PressKind::Hold;
    binding.hold_seconds = kDefaultHoldSeconds;
    if (kind == "hold") {
        return true;
    }
    constexpr std::string_view kFor = "hold ";
    if (!kind.starts_with(kFor)) {
        return false;
    }
    const std::string number(kind.substr(kFor.size()));
    const char* const end = number.data() + number.size();
    const auto [read, failed] = std::from_chars(number.data(), end, binding.hold_seconds);
    return failed == std::errc() && read == end && binding.hold_seconds >= kMinHoldSeconds &&
           binding.hold_seconds <= kMaxHoldSeconds;
}

bool is_suitable(const Binding& binding, Kind kind) {
    if (std::holds_alternative<Button>(binding.input)) {
        return kind == Kind::Button;
    }
    if (std::holds_alternative<Motion>(binding.input)) {
        return kind == Kind::Look;
    }
    return kind != Kind::Button;
}

// Also true for one of the four buttons of a direction.
bool has_input(const Binding& binding, const Input& input) {
    const Button* button = std::get_if<Button>(&input);
    const FourButtons* four = std::get_if<FourButtons>(&binding.input);
    return binding.input == input ||
           (button != nullptr && four != nullptr && has_item(*four, *button));
}

float get_seconds_between(timing::Time from, timing::Time to) {
    return static_cast<float>(timing::convert_to_seconds(to - from));
}

} // namespace

std::optional<Binding> parse_binding(std::string_view text) {
    Binding binding;
    if (!take_press_kind(text, binding)) {
        return std::nullopt;
    }
    // Later parts use the last device that was named.
    std::string_view device;
    std::vector<Input> inputs;
    for (const auto split : std::views::split(text, '+')) {
        std::string_view part(split.begin(), split.end());
        if (const std::size_t colon = part.find(':'); colon != std::string_view::npos) {
            device = part.substr(0, colon);
            part = part.substr(colon + 1);
        }
        const std::optional<Input> input = parse_input(device, part);
        if (!input || has_item(inputs, *input)) {
            return std::nullopt;
        }
        inputs.push_back(*input);
    }
    if (inputs.empty()) {
        return std::nullopt;
    }
    binding.input = inputs.back();
    inputs.pop_back();
    for (const Input& input : inputs) {
        const Button* button = std::get_if<Button>(&input);
        if (button == nullptr || is_wheel(*button)) {
            return std::nullopt;
        }
        binding.modifiers.push_back(*button);
    }
    const Button* button = std::get_if<Button>(&binding.input);
    // The mouse needs a modifier, because it also moves the pointer.
    if ((binding.press_kind != PressKind::Press && (button == nullptr || is_wheel(*button))) ||
        (std::holds_alternative<Motion>(binding.input) && binding.modifiers.empty())) {
        return std::nullopt;
    }
    return binding;
}

std::string get_button_name(Button button) {
    if (button < kFirstPad) {
        return "key:" + make_key_name(static_cast<SDL_Scancode>(button));
    }
    if (button < kFirstMouse) {
        return "pad:" + std::string(kPadNames.at(static_cast<std::size_t>(button) - kFirstPad));
    }
    return "mouse:" + std::string(kMouseNames.at(static_cast<std::size_t>(button) - kFirstMouse -
                                                 SDL_BUTTON_LEFT));
}

namespace {

struct InputWriter {
    std::string operator()(Button button) const {
        return get_button_name(button);
    }
    std::string operator()(Stick stick) const {
        return stick == Stick::Left ? "pad:left_stick" : "pad:right_stick";
    }
    std::string operator()(const FourButtons& four) const {
        if (four.front() >= kFirstPad) {
            return "pad:dpad";
        }
        std::string name = "keys:";
        for (const Button button : four) {
            name +=
                (name.back() == ':' ? "" : ",") + make_key_name(static_cast<SDL_Scancode>(button));
        }
        return name;
    }
    std::string operator()(Motion /*motion*/) const {
        return "mouse:motion";
    }
};

std::string write_input(const Input& input) {
    return std::visit(InputWriter(), input);
}

} // namespace

std::string write_binding(const Binding& binding) {
    std::string text;
    std::string device;
    const auto add = [&](const std::string& name) {
        const std::size_t past = name.find(':') + 1;
        text += text.empty() ? "" : "+";
        text += name.substr(0, past) == device ? name.substr(past) : name;
        device = name.substr(0, past);
    };
    for (const Button button : binding.modifiers) {
        add(get_button_name(button));
    }
    add(write_input(binding.input));
    if (binding.press_kind == PressKind::Tap) {
        text += " (tap)";
    } else if (binding.press_kind == PressKind::Hold) {
        std::array<char, 32> hold{};
        std::snprintf(hold.data(), hold.size(), " (hold %g)",
                      static_cast<double>(binding.hold_seconds));
        text += binding.hold_seconds == kDefaultHoldSeconds ? " (hold)" : hold.data();
    }
    return text;
}

std::optional<Device> get_device(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return kKeyboard;
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
        return Device{event.gdevice.which} + 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return Device{event.gbutton.which} + 1;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return Device{event.gaxis.which} + 1;
    default:
        return std::nullopt;
    }
}

// Actions are globals, so running out of memory here ends the program anyway.
// NOLINTNEXTLINE(bugprone-exception-escape)
Action::Action(const Layer& layer, const char* name, Kind kind,
               std::initializer_list<const char*> default_value, const char* help) noexcept
    : Action(layer, name, kind,
             std::vector<std::string>(default_value.begin(), default_value.end()), help) {}

// NOLINTNEXTLINE(bugprone-exception-escape)
Action::Action(const Layer& layer, const char* name, Kind kind,
               std::vector<std::string> default_value, const char* help) noexcept
    : StoredSetting(layer, name, {}, help, settings::Reload::Live), layer_(layer), kind_(kind) {
    std::optional<BoundTexts> bound = parse_texts(std::move(default_value));
    if (!bound) {
        logging::log_error(kLog, "the action \"{}\" has an invalid default binding", name);
        std::abort();
    }
    set_default(*std::move(bound));
    layer.actions_.push_back(this);
}

bool can_bind(Kind kind, std::string_view text) {
    const std::optional<Binding> binding = parse_binding(text);
    return binding && is_suitable(*binding, kind);
}

std::string Action::describe_expected() const {
    return kind_ == Kind::Button
               ? R"(a list of buttons, as { "pad:south", "key:space" })"
               : R"(a list of directions, as { "pad:left_stick", "keys:w,a,s,d" })";
}

std::optional<BoundTexts> Action::parse_texts(std::vector<std::string> texts) const {
    BoundTexts bound{.texts = std::move(texts), .bindings = {}};
    for (const std::string& text : bound.texts) {
        std::optional<Binding> binding = parse_binding(text);
        if (!binding || !is_suitable(*binding, kind_)) {
            return std::nullopt;
        }
        bound.bindings.push_back(*std::move(binding));
    }
    return bound;
}

bool Action::prepare(const settings::Value& value) const {
    std::vector<std::string> texts;
    if (const std::string* text = std::get_if<std::string>(&value.content)) {
        texts.push_back(*text);
    } else if (const auto* text_list = std::get_if<settings::Value::Texts>(&value.content)) {
        texts = *text_list;
    } else {
        return false;
    }
    std::optional<BoundTexts> bound = parse_texts(std::move(texts));
    if (!bound) {
        return false;
    }
    set_prepared(*std::move(bound));
    return true;
}

bool Player::has_buttons_down(const std::vector<Button>& buttons) const {
    return std::ranges::all_of(buttons, [&](Button button) {
        return std::ranges::any_of(held_buttons_, [&](const HeldButton& held) {
            return held.is_down && held.button == button;
        });
    });
}

// Finds the highest layer with a match, and in it the bindings with the most
// modifiers.
std::vector<Player::ActiveBinding> Player::find_active_bindings(const Input& input) const {
    std::vector<ActiveBinding> active;
    for (const Layer* layer : std::views::reverse(layers_)) {
        std::size_t most = 0;
        for (const Action* action : layer->get_actions()) {
            for (const Binding& binding : action->get_bindings()) {
                if (!has_input(binding, input) || !has_buttons_down(binding.modifiers) ||
                    binding.modifiers.size() < most) {
                    continue;
                }
                if (binding.modifiers.size() > most) {
                    most = binding.modifiers.size();
                    active.clear();
                }
                active.push_back({.action = action, .binding = &binding});
            }
        }
        if (!active.empty()) {
            break;
        }
    }
    return active;
}

bool Player::is_modifier(Button button) const {
    return std::ranges::any_of(layers_, [&](const Layer* layer) {
        return std::ranges::any_of(layer->get_actions(), [&](const Action* action) {
            return std::ranges::any_of(action->get_bindings(), [&](const Binding& binding) {
                return has_item(binding.modifiers, button);
            });
        });
    });
}

// A modifier that was used does not do its own action on release.
void Player::use_modifiers(const std::vector<ActiveBinding>& bindings) {
    for (const ActiveBinding& active : bindings) {
        for (HeldButton& held : held_buttons_) {
            held.was_used = held.was_used || has_item(active.binding->modifiers, held.button);
        }
    }
}

std::vector<Press> Player::handle(const SDL_Event& event) {
    // Holds that ended before this event come first.
    std::vector<Press> presses = update_holds(get_event_time(event));
    presses.append_range(process(event));
    return presses;
}

std::vector<Press> Player::process(const SDL_Event& event) {
    const timing::Time when = get_event_time(event);
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT) {
            return handle_button({.button = static_cast<Button>(event.key.scancode)},
                                 event.key.down, event.key.repeat, when);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button <= SDL_BUTTON_X2) {
            return handle_button({.button = static_cast<Button>(kFirstMouse + event.button.button)},
                                 event.button.down, false, when);
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        handle_mouse_motion(event.motion);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.y != 0.0F) {
            std::vector<Press> presses;
            const Button way = event.wheel.y > 0.0F ? kWheelUp : kWheelDown;
            const std::vector<ActiveBinding> turned = find_active_bindings(way);
            use_modifiers(turned);
            if (event.wheel.integer_y != 0) {
                add_wheel_step(way, turned, when);
            }
            presses.reserve(turned.size());
            for (const ActiveBinding& active : turned) {
                presses.push_back({
                    .action = active.action,
                    .count = std::abs(event.wheel.integer_y),
                    .amount = std::abs(event.wheel.y),
                });
            }
            return presses;
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        std::erase_if(held_buttons_, [&](const HeldButton& held) {
            return held.button >= kFirstPad && held.button < kFirstMouse &&
                   held.pad == event.gdevice.which;
        });
        axes_.erase(event.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            return handle_button(
                {
                    .button = static_cast<Button>(kFirstPad + event.gbutton.button),
                    .pad = event.gbutton.which,
                },
                event.gbutton.down, false, when);
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return handle_axis(event.gaxis, when);
    default:
        break;
    }
    return {};
}

// A step is over at once. It counts as held until the next tick, like a short tap.
void Player::add_wheel_step(Button way, const std::vector<ActiveBinding>& turned,
                            timing::Time when) {
    std::erase_if(held_buttons_, [&](const HeldButton& held) { return held.button == way; });
    HeldButton& step = held_buttons_.emplace_back(
        HeldButton{.button = way, .is_down = false, .since = when, .actions = {}});
    for (const ActiveBinding& active : turned) {
        step.actions.push_back({.action = active.action, .is_new = true, .is_done = true});
    }
}

std::vector<Press> Player::handle_axis(const SDL_GamepadAxisEvent& event, timing::Time when) {
    if (event.axis >= SDL_GAMEPAD_AXIS_COUNT) {
        return {};
    }
    const float position = static_cast<float>(event.value) / 32767.0F;
    axes_[event.which].at(event.axis) = position;
    if (event.axis < SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        if (std::abs(position) >= kStickDeadZone) {
            use_modifiers(find_active_bindings(
                event.axis <= SDL_GAMEPAD_AXIS_LEFTY ? Stick::Left : Stick::Right));
        }
        return {};
    }
    const PadButton trigger{
        .button = static_cast<Button>(kFirstTrigger + event.axis - SDL_GAMEPAD_AXIS_LEFT_TRIGGER),
        .pad = event.which,
    };
    const bool was_down = std::ranges::any_of(held_buttons_, [&](const HeldButton& held) {
        return held.is_down && held.is_same(trigger);
    });
    const bool is_down = position > (was_down ? kTriggerUp : kTriggerDown);
    return is_down != was_down ? handle_button(trigger, is_down, false, when)
                               : std::vector<Press>();
}

void Player::handle_mouse_motion(const SDL_MouseMotionEvent& event) {
    const std::vector<ActiveBinding> moving = find_active_bindings(Motion{});
    for (const ActiveBinding& active : moving) {
        auto found = std::ranges::find(mouse_movements_, active.action,
                                       &std::pair<const Action*, MouseMovement>::first);
        if (found == mouse_movements_.end()) {
            found = mouse_movements_.insert(found, {active.action, MouseMovement{}});
        }
        found->second.x += event.xrel;
        found->second.y += event.yrel;
    }
    for (HeldButton& held : held_buttons_) {
        if (held.button >= kFirstMouse ||
            std::ranges::any_of(moving, [&](const ActiveBinding& active) {
                return has_item(active.binding->modifiers, held.button);
            })) {
            held.mouse_pixels += std::abs(event.xrel) + std::abs(event.yrel);
            held.was_used = held.was_used || held.mouse_pixels >= kDragPixels;
        }
    }
}

std::vector<Press> Player::handle_button(PadButton button, bool is_down, bool repeated,
                                         timing::Time when) {
    return is_down ? begin_press(button, repeated, when) : end_press(button, when);
}

// The first event of a key can be a repeat if it was pressed elsewhere. Then
// the key is held, but does nothing.
std::vector<Press> Player::begin_press(PadButton button, bool repeated, timing::Time when) {
    if (repeated && has_buttons_down({button.button})) {
        return {};
    }
    const std::vector<ActiveBinding> active_bindings = find_active_bindings(button.button);
    use_modifiers(active_bindings);
    std::erase_if(held_buttons_, [&](const HeldButton& held) { return held.is_same(button); });
    HeldButton& held = held_buttons_.emplace_back(
        HeldButton{.button = button.button, .pad = button.pad, .since = when, .actions = {}});
    held.was_used = repeated;
    held.should_wait =
        !repeated && (is_modifier(button.button) ||
                      std::ranges::any_of(active_bindings, [](const ActiveBinding& active) {
                          return active.binding->press_kind == PressKind::Hold;
                      }));
    std::vector<Press> presses;
    presses.reserve(active_bindings.size());
    held.actions.reserve(active_bindings.size());
    for (const auto& [action, binding] : active_bindings) {
        HeldAction held_action{
            .action = action,
            .press_kind = binding->press_kind,
            .hold_seconds = binding->hold_seconds,
            .is_direction = std::holds_alternative<FourButtons>(binding->input),
        };
        if (held_action.is_direction ||
            (held_action.press_kind == PressKind::Press && !held.should_wait)) {
            held_action.is_on = true;
            held_action.is_new = true;
            held_action.is_done = true;
            if (!held_action.is_direction && !repeated) {
                presses.push_back({.action = action});
            }
        }
        held.actions.push_back(held_action);
    }
    return presses;
}

std::vector<Press> Player::update_holds(timing::Time now) {
    std::vector<Press> presses;
    for (HeldButton& held : held_buttons_) {
        if (!held.is_down || held.was_used) {
            continue;
        }
        const float seconds = get_seconds_between(held.since, now);
        for (HeldAction& held_action : held.actions) {
            if (held_action.press_kind == PressKind::Hold && !held_action.is_done &&
                seconds >= held_action.hold_seconds) {
                held_action.is_on = true;
                held_action.is_new = true;
                held_action.is_done = true;
                presses.push_back({.action = held_action.action});
            }
        }
    }
    return presses;
}

std::vector<Press> Player::end_press(PadButton button, timing::Time when) {
    const auto held = std::ranges::find_if(
        held_buttons_, [&](const HeldButton& each) { return each.is_same(button); });
    if (held == held_buttons_.end() || !held->is_down) {
        return {};
    }
    held->is_down = false;
    const bool was_held = std::ranges::any_of(held->actions, [](const HeldAction& held_action) {
        return held_action.press_kind == PressKind::Hold && held_action.is_done;
    });
    const bool is_tap = get_seconds_between(held->since, when) < kMaxTapSeconds;
    std::vector<Press> presses;
    for (HeldAction& held_action : held->actions) {
        held_action.is_on = false;
        const bool should_press = held_action.press_kind == PressKind::Tap
                                      ? is_tap
                                      : held_action.press_kind == PressKind::Press;
        if (should_press && !held_action.is_done && !held->was_used && !was_held) {
            held_action.is_new = true;
            held_action.is_done = true;
            presses.push_back({.action = held_action.action});
        }
    }
    return presses;
}

void Player::finish_tick() {
    std::erase_if(held_buttons_, [](const HeldButton& held) { return !held.is_down; });
    for (HeldButton& held : held_buttons_) {
        for (HeldAction& held_action : held.actions) {
            held_action.is_new = false;
        }
    }
}

bool Player::is_held(const Action& action) const {
    return std::ranges::any_of(held_buttons_, [&](const HeldButton& held) {
        return std::ranges::any_of(held.actions, [&](const HeldAction& held_action) {
            return held_action.action == &action && !held_action.is_direction &&
                   (held_action.is_on || held_action.is_new);
        });
    });
}

bool Player::is_direction_held(Button button, const Action& action) const {
    return std::ranges::any_of(held_buttons_, [&](const HeldButton& held) {
        return held.button == button &&
               std::ranges::any_of(held.actions, [&](const HeldAction& held_action) {
                   return held_action.action == &action && held_action.is_direction &&
                          (held_action.is_on || held_action.is_new);
               });
    });
}

MouseMovement Player::take_mouse_movement(const Action& action) {
    const auto found = std::ranges::find(mouse_movements_, &action,
                                         &std::pair<const Action*, MouseMovement>::first);
    return found == mouse_movements_.end() ? MouseMovement{}
                                           : std::exchange(found->second, MouseMovement{});
}

Push Player::find_furthest_push(Stick stick) const {
    const bool left = stick == Stick::Left;
    Push furthest;
    for (const auto& [pad, axes] : axes_) {
        const Push pushed{
            .x = axes.at(left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX),
            .y = -axes.at(left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY),
        };
        if (std::hypot(pushed.x, pushed.y) > std::hypot(furthest.x, furthest.y)) {
            furthest = pushed;
        }
    }
    return furthest;
}

Push Player::get_push(const Action& action) const {
    Push push;
    for (const Stick stick : {Stick::Left, Stick::Right}) {
        const Push by = find_furthest_push(stick);
        if (std::hypot(by.x, by.y) >= kStickDeadZone &&
            std::ranges::any_of(find_active_bindings(stick), [&](const ActiveBinding& active) {
                return active.action == &action;
            })) {
            push.x += by.x;
            push.y += by.y;
        }
    }
    // Several keys for the same direction count once.
    std::array<bool, 4> ways{};
    for (const Binding& binding : action.get_bindings()) {
        if (const FourButtons* four = std::get_if<FourButtons>(&binding.input)) {
            for (std::size_t way = 0; way < ways.size(); ++way) {
                ways.at(way) = ways.at(way) || is_direction_held(four->at(way), action);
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
