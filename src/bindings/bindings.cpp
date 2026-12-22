#include "bindings/bindings.h"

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
    "        four keys: up, left, down and right\n"
    "    \"mouse:right+motion\"\n"
    "        moving the mouse, only for looking and only with a button held\n"
    "\n"
    "Buttons before a + must be held for what is after it: \"pad:l1+south\",\n"
    "\"key:left_shift+mouse:left\". Of what is bound to the same button, the one with the\n"
    "most held is done. After a button can be how it is pressed:\n"
    "    \"pad:back (tap)\"     let go soon\n"
    "    \"pad:back (hold)\"    held for 0.35 seconds\n"
    "    \"pad:back (hold 1)\"  held for so many seconds, from 0.1 to 5\n"
    "A button that is also bound to being held, or is held for something else, does what it\n"
    "is bound to by itself when it is let go.");

namespace {

const logging::Tag kLog("bindings");

// A tap is shorter than this, in seconds; and holding is this long unless the
// binding says, from the least to the most it can.
constexpr float kTapLongest = 0.3F;
constexpr float kHoldLeast = 0.1F;
constexpr float kHoldMost = 5.0F;
// A button held while the mouse moves this many pixels, if it is the mouse's
// or is held for moving it, was held for that.
constexpr float kDragged = 4.0F;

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

using Input = decltype(Binding::input);

std::optional<Input> pad_input(std::string_view name) {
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

std::optional<Input> four_keys(std::string_view names) {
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
    return count == four.size() ? std::optional<Input>(four) : std::nullopt;
}

template <typename List, typename One> bool contains(const List& list, const One& one) {
    return std::ranges::find(list, one) != std::ranges::end(list);
}

bool is_wheel(Button button) {
    return button == kWheelUp || button == kWheelDown;
}

// What is named after a device's name and a colon.
std::optional<Input> input_of(std::string_view device, std::string_view name) {
    if (device == "key") {
        return key_of(name);
    }
    if (device == "keys") {
        return four_keys(name);
    }
    if (device == "pad") {
        return pad_input(name);
    }
    if (device == "mouse") {
        return name == "motion" ? std::optional<Input>(Motion{})
                                : named(kMouseNames, kFirstMouse + SDL_BUTTON_LEFT, name);
    }
    return std::nullopt;
}

// Takes the way of pressing off the end of a binding's text, if it has one,
// and puts it in the binding. Whether what was there was one.
bool take_way(std::string_view& text, Binding& binding) {
    if (!text.ends_with(')')) {
        return true;
    }
    const std::size_t open = text.find(" (");
    if (open == std::string_view::npos) {
        return false;
    }
    const std::string_view way = text.substr(open + 2, text.size() - open - 3);
    text = text.substr(0, open);
    if (way == "tap") {
        binding.way = Way::Tap;
        return true;
    }
    binding.way = Way::Hold;
    binding.hold = kHold;
    if (way == "hold") {
        return true;
    }
    constexpr std::string_view kFor = "hold ";
    if (!way.starts_with(kFor)) {
        return false;
    }
    const std::string number(way.substr(kFor.size()));
    const char* const end = number.data() + number.size();
    const auto [read, failed] = std::from_chars(number.data(), end, binding.hold);
    return failed == std::errc() && read == end && binding.hold >= kHoldLeast &&
           binding.hold <= kHoldMost;
}

// Whether an input is one of a kind of action's.
bool suits(const Binding& binding, Kind kind) {
    if (std::holds_alternative<Button>(binding.input)) {
        return kind == Kind::Button;
    }
    if (std::holds_alternative<Motion>(binding.input)) {
        return kind == Kind::Look;
    }
    return kind != Kind::Button;
}

// Whether a button is one of a binding's own, with or without the rest.
bool is_for(const Binding& binding, const Input& input) {
    const Button* button = std::get_if<Button>(&input);
    const Four* four = std::get_if<Four>(&binding.input);
    return binding.input == input ||
           (button != nullptr && four != nullptr && contains(*four, *button));
}

float seconds_between(Uint64 from, Uint64 to) {
    return to > from ? static_cast<float>(static_cast<double>(to - from) * 1.0e-9) : 0.0F;
}

} // namespace

std::optional<Binding> binding_of(std::string_view text) {
    Binding binding;
    if (!take_way(text, binding)) {
        return std::nullopt;
    }
    // Each part is of the device named before it, if it names none.
    std::string_view device;
    std::vector<Input> inputs;
    for (const auto split : std::views::split(text, '+')) {
        std::string_view part(split.begin(), split.end());
        if (const std::size_t colon = part.find(':'); colon != std::string_view::npos) {
            device = part.substr(0, colon);
            part = part.substr(colon + 1);
        }
        const std::optional<Input> input = input_of(device, part);
        if (!input || contains(inputs, *input)) {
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
        binding.with.push_back(*button);
    }
    // Only a button that can be held is tapped or held; and the mouse is left
    // to point with unless something is held.
    const Button* button = std::get_if<Button>(&binding.input);
    if ((binding.way != Way::Press && (button == nullptr || is_wheel(*button))) ||
        (std::holds_alternative<Motion>(binding.input) && binding.with.empty())) {
        return std::nullopt;
    }
    return binding;
}

std::string name_of(Button button) {
    if (button < kFirstPad) {
        return "key:" + key_name(static_cast<SDL_Scancode>(button));
    }
    if (button < kFirstMouse) {
        return "pad:" + std::string(kPadNames.at(static_cast<std::size_t>(button) - kFirstPad));
    }
    return "mouse:" + std::string(kMouseNames.at(static_cast<std::size_t>(button) - kFirstMouse -
                                                 SDL_BUTTON_LEFT));
}

namespace {

// What an input is called, with its device's name and a colon before it.
std::string input_name(const Input& input) {
    if (const Button* button = std::get_if<Button>(&input)) {
        return name_of(*button);
    }
    if (const Stick* stick = std::get_if<Stick>(&input)) {
        return *stick == Stick::Left ? "pad:left_stick" : "pad:right_stick";
    }
    const Four* four = std::get_if<Four>(&input);
    if (four == nullptr) {
        return "mouse:motion";
    }
    if (four->front() >= kFirstPad) {
        return "pad:dpad";
    }
    std::string name = "keys:";
    for (const Button button : *four) {
        name += (name.back() == ':' ? "" : ",") + key_name(static_cast<SDL_Scancode>(button));
    }
    return name;
}

} // namespace

std::string text_of(const Binding& binding) {
    std::string text;
    // A part is of the device named before it, if it names none.
    std::string device;
    const auto add = [&](const std::string& name) {
        const std::size_t past = name.find(':') + 1;
        text += text.empty() ? "" : "+";
        text += name.substr(0, past) == device ? name.substr(past) : name;
        device = name.substr(0, past);
    };
    for (const Button button : binding.with) {
        add(name_of(button));
    }
    add(input_name(binding.input));
    if (binding.way == Way::Tap) {
        text += " (tap)";
    } else if (binding.way == Way::Hold) {
        std::array<char, 32> hold{};
        std::snprintf(hold.data(), hold.size(), " (hold %g)", static_cast<double>(binding.hold));
        text += binding.hold == kHold ? " (hold)" : hold.data();
    }
    return text;
}

std::optional<Device> device_of(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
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
        std::optional<Binding> binding = binding_of(text);
        if (!binding || !suits(*binding, kind_)) {
            return std::nullopt;
        }
        bound.to.push_back(*std::move(binding));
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

bool Player::all_down(const std::vector<Button>& buttons) const {
    return std::ranges::all_of(buttons, [&](Button button) {
        return std::ranges::any_of(
            downs_, [&](const Down& down) { return down.down && down.button == button; });
    });
}

// What an input now does: of the highest layer that has it bound with what is
// held, the bindings with the most held.
std::vector<Player::Chosen> Player::chosen(const Input& input) const {
    std::vector<Chosen> chosen;
    for (const Layer* layer : std::views::reverse(layers_)) {
        std::size_t most = 0;
        for (const Action* action : layer->actions()) {
            for (const Binding& binding : action->bound()) {
                if (!is_for(binding, input) || !all_down(binding.with) ||
                    binding.with.size() < most) {
                    continue;
                }
                if (binding.with.size() > most) {
                    most = binding.with.size();
                    chosen.clear();
                }
                chosen.push_back({.action = action, .binding = &binding});
            }
        }
        if (!chosen.empty()) {
            break;
        }
    }
    return chosen;
}

// Whether a button is held along with something in a layer in force.
bool Player::goes_with_others(Button button) const {
    return std::ranges::any_of(layers_, [&](const Layer* layer) {
        return std::ranges::any_of(layer->actions(), [&](const Action* action) {
            return std::ranges::any_of(action->bound(), [&](const Binding& binding) {
                return contains(binding.with, button);
            });
        });
    });
}

// What was held along with something has been used for it.
void Player::use(const std::vector<Chosen>& chosen) {
    for (const Chosen& each : chosen) {
        for (Down& down : downs_) {
            down.used = down.used || contains(each.binding->with, down.button);
        }
    }
}

std::vector<Press> Player::handle(const SDL_Event& event) {
    // What was held for long enough before the event was done before it.
    std::vector<Press> presses = waited(event.common.timestamp);
    std::ranges::copy(happened(event), std::back_inserter(presses));
    return presses;
}

std::vector<Press> Player::happened(const SDL_Event& event) {
    const Uint64 when = event.common.timestamp;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT) {
            return change(static_cast<Button>(event.key.scancode), event.key.down, event.key.repeat,
                          when);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button <= SDL_BUTTON_X2) {
            return change(static_cast<Button>(kFirstMouse + event.button.button), event.button.down,
                          false, when);
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        move(event.motion);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.y != 0.0F) {
            std::vector<Press> presses;
            const std::vector<Chosen> turned = chosen(event.wheel.y > 0.0F ? kWheelUp : kWheelDown);
            use(turned);
            presses.reserve(turned.size());
            for (const Chosen& each : turned) {
                presses.push_back({
                    .action = each.action,
                    .times = std::abs(event.wheel.integer_y),
                    .far = std::abs(event.wheel.y),
                });
            }
            return presses;
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        std::erase_if(downs_, [](const Down& down) {
            return down.button >= kFirstPad && down.button < kFirstMouse;
        });
        axes_ = {};
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            return change(static_cast<Button>(kFirstPad + event.gbutton.button), event.gbutton.down,
                          false, when);
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return move(event.gaxis);
    default:
        break;
    }
    return {};
}

// A stick pushed uses what is held along with it. A trigger is a button.
std::vector<Press> Player::move(const SDL_GamepadAxisEvent& moved) {
    if (moved.axis >= SDL_GAMEPAD_AXIS_COUNT) {
        return {};
    }
    const float at = static_cast<float>(moved.value) / 32767.0F;
    axes_.at(moved.axis) = at;
    if (moved.axis < SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        if (std::abs(at) >= kStickDeadZone) {
            use(chosen(moved.axis <= SDL_GAMEPAD_AXIS_LEFTY ? Stick::Left : Stick::Right));
        }
        return {};
    }
    const auto trigger =
        static_cast<Button>(kFirstTrigger + moved.axis - SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    const bool was = all_down({trigger});
    const bool down = at > (was ? kTriggerUp : kTriggerDown);
    return down != was ? change(trigger, down, false, moved.timestamp) : std::vector<Press>();
}

// The mouse moved is for what it is bound to, and spends the buttons held for
// it, and its own, once it has gone far enough not to have only shaken.
void Player::move(const SDL_MouseMotionEvent& moved) {
    const std::vector<Chosen> moving = chosen(Motion{});
    for (const Chosen& each : moving) {
        auto found =
            std::ranges::find(moved_, each.action, &std::pair<const Action*, Moved>::first);
        if (found == moved_.end()) {
            found = moved_.insert(found, {each.action, Moved{}});
        }
        found->second.x += moved.xrel;
        found->second.y += moved.yrel;
    }
    for (Down& down : downs_) {
        if (down.button >= kFirstMouse || std::ranges::any_of(moving, [&](const Chosen& each) {
                return contains(each.binding->with, down.button);
            })) {
            down.moved += std::abs(moved.xrel) + std::abs(moved.yrel);
            down.used = down.used || down.moved >= kDragged;
        }
    }
}

std::vector<Press> Player::change(Button button, bool down, bool repeated, Uint64 when) {
    return down ? press(button, repeated, when) : let_go(button, when);
}

// A held key that repeats is not pressed again; but the first that is heard
// of one can be a repeat, if something else had it when it was pressed: it is
// held from then on, and nothing more.
std::vector<Press> Player::press(Button button, bool repeated, Uint64 when) {
    if (repeated && all_down({button})) {
        return {};
    }
    const std::vector<Chosen> pressed = chosen(button);
    use(pressed);
    std::erase_if(downs_, [&](const Down& down) { return down.button == button; });
    Down& down = downs_.emplace_back(Down{.button = button, .since = when, .doing = {}});
    down.used = repeated;
    down.waits = !repeated &&
                 (goes_with_others(button) || std::ranges::any_of(pressed, [](const Chosen& each) {
                      return each.binding->way == Way::Hold;
                  }));
    std::vector<Press> presses;
    presses.reserve(pressed.size());
    down.doing.reserve(pressed.size());
    for (const auto& [action, binding] : pressed) {
        Doing doing{
            .action = action,
            .way = binding->way,
            .hold = binding->hold,
            .directs = std::holds_alternative<Four>(binding->input),
        };
        if (doing.directs || (doing.way == Way::Press && !down.waits)) {
            doing.on = true;
            doing.fresh = true;
            doing.done = true;
            if (!doing.directs && !repeated) {
                presses.push_back({.action = action});
            }
        }
        down.doing.push_back(doing);
    }
    return presses;
}

std::vector<Press> Player::waited(Uint64 now) {
    std::vector<Press> presses;
    for (Down& down : downs_) {
        if (!down.down || down.used) {
            continue;
        }
        const float held = seconds_between(down.since, now);
        for (Doing& doing : down.doing) {
            if (doing.way == Way::Hold && !doing.done && held >= doing.hold) {
                doing.on = true;
                doing.fresh = true;
                doing.done = true;
                presses.push_back({.action = doing.action});
            }
        }
    }
    return presses;
}

std::vector<Press> Player::let_go(Button button, Uint64 when) {
    const auto down = std::ranges::find(downs_, button, &Down::button);
    if (down == downs_.end() || !down->down) {
        return {};
    }
    down->down = false;
    const bool held_for = std::ranges::any_of(
        down->doing, [](const Doing& doing) { return doing.way == Way::Hold && doing.done; });
    const bool soon = seconds_between(down->since, when) < kTapLongest;
    std::vector<Press> presses;
    for (Doing& doing : down->doing) {
        doing.on = false;
        const bool meant = doing.way == Way::Tap ? soon : doing.way == Way::Press;
        if (meant && !doing.done && !down->used && !held_for) {
            doing.fresh = true;
            doing.done = true;
            presses.push_back({.action = doing.action});
        }
    }
    return presses;
}

void Player::ticked() {
    std::erase_if(downs_, [](const Down& down) { return !down.down; });
    for (Down& down : downs_) {
        for (Doing& doing : down.doing) {
            doing.fresh = false;
        }
    }
}

bool Player::held(const Action& action) const {
    return std::ranges::any_of(downs_, [&](const Down& down) {
        return std::ranges::any_of(down.doing, [&](const Doing& doing) {
            return doing.action == &action && !doing.directs && (doing.on || doing.fresh);
        });
    });
}

// Whether a button is pushing one of the ways of a direction.
bool Player::four_held(Button button, const Action& action) const {
    return std::ranges::any_of(downs_, [&](const Down& down) {
        return down.button == button && std::ranges::any_of(down.doing, [&](const Doing& doing) {
                   return doing.action == &action && doing.directs && (doing.on || doing.fresh);
               });
    });
}

Moved Player::moved(const Action& action) {
    const auto found = std::ranges::find(moved_, &action, &std::pair<const Action*, Moved>::first);
    return found == moved_.end() ? Moved{} : std::exchange(found->second, Moved{});
}

Push Player::pushed(const Action& action) const {
    Push push;
    for (const Stick stick : {Stick::Left, Stick::Right}) {
        const bool left = stick == Stick::Left;
        const Push by{
            .x = axes_.at(left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX),
            .y = -axes_.at(left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY),
        };
        // Nothing inside the dead zone.
        if (std::hypot(by.x, by.y) >= kStickDeadZone &&
            std::ranges::any_of(chosen(stick),
                                [&](const Chosen& each) { return each.action == &action; })) {
            push.x += by.x;
            push.y += by.y;
        }
    }
    // Each way is pushed once, however many of its buttons are held.
    std::array<bool, 4> ways{};
    for (const Binding& binding : action.bound()) {
        if (const Four* four = std::get_if<Four>(&binding.input)) {
            for (std::size_t way = 0; way < ways.size(); ++way) {
                ways.at(way) = ways.at(way) || four_held(four->at(way), action);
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
