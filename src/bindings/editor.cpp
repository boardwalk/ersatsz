#include "bindings/editor.h"
#include "bindings/event_time.h"

#include "bindings/labels.h"
#include "logging/logging.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <string_view>
#include <utility>

namespace bindings {

namespace {

const logging::Tag kLog("bindings");

// In nanoseconds.
constexpr std::chrono::seconds kMaxListenTime(5);
// A stick or the mouse must move this far to be chosen.
constexpr float kStickThreshold = 0.7F;
constexpr float kMouseThreshold = 20.0F;

template <typename List, typename One> bool has_item(const List& list, const One& one) {
    return std::ranges::find(list, one) != std::ranges::end(list);
}

bool is_wheel(Button button) {
    return button == kWheelUp || button == kWheelDown;
}

// Only single buttons, except the wheel.
bool can_be_held(const Binding& binding) {
    const Button* button = std::get_if<Button>(&binding.input);
    return button != nullptr && !is_wheel(*button);
}

const char* get_press_kind_name(PressKind press_kind) {
    switch (press_kind) {
    case PressKind::Press:
        return "press";
    case PressKind::Tap:
        return "tap";
    case PressKind::Hold:
        break;
    }
    return "hold";
}

std::vector<Button> get_buttons(const Binding& binding) {
    if (const Button* button = std::get_if<Button>(&binding.input)) {
        return {*button};
    }
    if (const FourButtons* four = std::get_if<FourButtons>(&binding.input)) {
        return {four->begin(), four->end()};
    }
    return {};
}

// True if they share a button and have the same modifiers.
bool has_same_input(const Binding& a, const Binding& b) {
    if (!std::ranges::is_permutation(a.modifiers, b.modifiers)) {
        return false;
    }
    const std::vector<Button> of_a = get_buttons(a);
    const std::vector<Button> of_b = get_buttons(b);
    if (of_a.empty() || of_b.empty()) {
        return a.input == b.input;
    }
    return std::ranges::any_of(of_a, [&](Button button) { return has_item(of_b, button); });
}

std::vector<Binding> get_default_bindings(const Action& action) {
    std::vector<Binding> bound;
    const settings::Value value = action.get_default();
    if (const auto* texts = std::get_if<settings::Value::Texts>(&value.content)) {
        for (const std::string& text : *texts) {
            if (std::optional<Binding> binding = parse_binding(text)) {
                bound.push_back(*std::move(binding));
            }
        }
    }
    return bound;
}

} // namespace

Editor::DeviceKind Editor::get_device_kind(const Binding& binding) {
    if (std::holds_alternative<Stick>(binding.input)) {
        return DeviceKind::Gamepad;
    }
    const std::vector<Button> buttons = get_buttons(binding);
    return !buttons.empty() && buttons.front() >= kFirstPad && buttons.front() < kFirstMouse
               ? DeviceKind::Gamepad
               : DeviceKind::Keyboard;
}

Editor::DeviceKind Editor::parse_device_kind(std::string_view name) {
    return name == "gamepad" ? DeviceKind::Gamepad : DeviceKind::Keyboard;
}

std::vector<std::size_t> Editor::find_bindings(const std::vector<Binding>& bound,
                                               DeviceKind device) {
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < bound.size(); ++i) {
        if (get_device_kind(bound.at(i)) == device) {
            places.push_back(i);
        }
    }
    return places;
}

std::vector<Binding> Editor::filter_bindings(const std::vector<Binding>& bound, DeviceKind device) {
    return bound | std::views::filter([&](const Binding& binding) {
               return get_device_kind(binding) == device;
           }) |
           std::ranges::to<std::vector>();
}

bool Editor::is_changed(const Place& place) {
    return filter_bindings(place.action->get_bindings(), place.device) !=
           filter_bindings(get_default_bindings(*place.action), place.device);
}

bool Editor::is_binding_needed(const Place& place, std::size_t count) const {
    return place.device == DeviceKind::Gamepad && count == 1 &&
           std::ranges::contains(required_, place.action);
}

bool Editor::is_always_covered(const Layer& layer) const {
    return std::ranges::find(layers_, &layer) < std::ranges::find(layers_, &top_layer_);
}

// Only within a layer, or with one that always covers it. The others may share
// buttons on purpose. A hold does not conflict with a press.
std::string Editor::find_conflicts(const Action& action, const Binding& binding) const {
    std::string names;
    for (const Layer* layer : layers_) {
        const bool same_layer = layer == &action.get_layer();
        const bool is_covered = (layer == &top_layer_ && is_always_covered(action.get_layer())) ||
                                (&action.get_layer() == &top_layer_ && is_always_covered(*layer));
        if (!same_layer && !is_covered) {
            continue;
        }
        for (const Action* other : layer->get_actions()) {
            const bool shares =
                other != &action &&
                std::ranges::any_of(other->get_bindings(), [&](const Binding& each) {
                    const bool told_apart =
                        same_layer && (each.press_kind == PressKind::Hold) !=
                                          (binding.press_kind == PressKind::Hold);
                    return has_same_input(each, binding) && !told_apart;
                });
            if (shares) {
                names += (names.empty() ? "" : ", ") + make_sentence(other->get_key());
            }
        }
    }
    return names;
}

std::optional<interface::Controls> Editor::describe_controls(timing::Time now) const {
    if (!is_open_) {
        return std::nullopt;
    }
    interface::Controls controls;
    controls.device = last_device_ == DeviceKind::Gamepad ? "gamepad" : "keyboard";
    controls.told = message_;
    for (const Layer* layer : layers_) {
        interface::ControlGroup group{
            .name = make_sentence(layer->get_name()),
            .help = layer->get_help(),
            .controls = {},
        };
        for (const Action* action : layer->get_actions()) {
            group.controls.push_back({
                .layer = layer->get_name(),
                .name = action->get_key(),
                .title = make_sentence(action->get_key()),
                .help = make_sentence(action->get_help()),
                .keyboard = describe_bindings({.action = action, .device = DeviceKind::Keyboard}),
                .gamepad = describe_bindings({.action = action, .device = DeviceKind::Gamepad}),
            });
        }
        controls.groups.push_back(std::move(group));
    }
    if (listening_) {
        const auto left =
            std::chrono::ceil<std::chrono::seconds>(listening_->since + kMaxListenTime - now);
        controls.listening = {
            .prompt = make_prompt(*listening_),
            .left = static_cast<std::uint64_t>(
                std::clamp(left, std::chrono::seconds(0), kMaxListenTime).count()),
        };
    }
    return controls;
}

interface::DeviceBindings Editor::describe_bindings(const Place& place) const {
    interface::DeviceBindings described{.label = {}, .changed = is_changed(place), .bound = {}};
    const std::vector<Binding> bound = filter_bindings(place.action->get_bindings(), place.device);
    for (const Binding& binding : bound) {
        described.label +=
            (described.label.empty() ? "" : ", ") + make_label(binding, gamepad_type_);
        Binding pressed = binding;
        pressed.press_kind = PressKind::Press;
        described.bound.push_back({
            .label = make_label(pressed, gamepad_type_),
            .way = can_be_held(binding) ? get_press_kind_name(binding.press_kind) : "",
            .shared = find_conflicts(*place.action, binding),
            .needed = is_binding_needed(place, bound.size()),
        });
    }
    return described;
}

std::string Editor::make_prompt(const Listening& listening) {
    const bool gamepad = listening.place.device == DeviceKind::Gamepad;
    const Kind kind = listening.place.action->get_kind();
    if (kind == Kind::Button) {
        return gamepad ? "Press a button on the gamepad." : "Press a key or a mouse button.";
    }
    if (gamepad) {
        return "Push a stick, or press the D-pad.";
    }
    if (listening.direction_keys.empty() && kind == Kind::Look) {
        return "Hold a button and move the mouse, or press the key for up.";
    }
    constexpr std::array<std::string_view, 4> kWays = {"up", "left", "down", "right"};
    return "Press the key for " +
           std::string(kWays.at(std::min(listening.direction_keys.size(), kWays.size() - 1))) + ".";
}

std::optional<Editor::Place> Editor::find_place(const interface::ControlPlace& asked) const {
    for (const Layer* layer : layers_) {
        for (const Action* action : layer->get_actions()) {
            if (asked.layer == layer->get_name() && asked.name == action->get_key()) {
                return Place{.action = action, .device = parse_device_kind(asked.device)};
            }
        }
    }
    return std::nullopt;
}

bool Editor::handle_request(const interface::Request& asked, timing::Time now) {
    if (std::holds_alternative<interface::ShowControls>(asked)) {
        is_open_ = true;
        find_gamepad();
        listening_.reset();
        message_.clear();
    } else if (std::holds_alternative<interface::CloseControls>(asked)) {
        is_open_ = false;
        listening_.reset();
    } else if (std::holds_alternative<interface::StopBinding>(asked)) {
        listening_.reset();
    } else if (const auto* all = std::get_if<interface::ResetControls>(&asked)) {
        for (const Layer* layer : layers_) {
            for (const Action* action : layer->get_actions()) {
                reset({.action = action, .device = parse_device_kind(all->device)});
            }
        }
    } else if (std::holds_alternative<interface::SwapSticks>(asked)) {
        swap_sticks();
    } else {
        return handle_control_request(asked, now);
    }
    return true;
}

// Handles the requests about one action.
bool Editor::handle_control_request(const interface::Request& asked, timing::Time now) {
    if (const auto* one = std::get_if<interface::Bind>(&asked)) {
        if (const std::optional<Place> place = find_place(one->place)) {
            start_listening(*place, one->which, now);
        }
    } else if (const auto* way = std::get_if<interface::SetWay>(&asked)) {
        if (const std::optional<Place> place = find_place(way->place)) {
            set_press_kind(*place, way->which, way->way);
        }
    } else if (const auto* gone = std::get_if<interface::Unbind>(&asked)) {
        if (const std::optional<Place> place = find_place(gone->place)) {
            unbind(*place, gone->which);
        }
    } else if (const auto* changed = std::get_if<interface::ResetControl>(&asked)) {
        if (const std::optional<Place> place = find_place(changed->place)) {
            reset(*place);
        }
    } else {
        return false;
    }
    return true;
}

void Editor::start_listening(const Place& place, std::uint64_t which, timing::Time now) {
    const std::size_t count = find_bindings(place.action->get_bindings(), place.device).size();
    listening_ =
        Listening{.place = place, .replaced = {}, .since = now, .down = {}, .direction_keys = {}};
    if (which > 0 && which <= count) {
        listening_->replaced = static_cast<std::size_t>(which) - 1;
    }
}

void Editor::bind(const Action& action, const std::vector<Binding>& to) {
    settings::Value::Texts texts;
    texts.reserve(to.size());
    for (const Binding& binding : to) {
        texts.push_back(write_binding(binding));
    }
    message_.clear();
    if (const std::optional<std::string> why = settings::set(action, {texts}, true)) {
        logging::log_warning(kLog, "{}.{}: {}", action.get_layer().get_name(), action.get_key(),
                             *why);
        message_ = "This could not be saved.";
    }
}

void Editor::reset(const Place& place) {
    if (!is_changed(place)) {
        return;
    }
    const std::vector<Binding> defaults = get_default_bindings(*place.action);
    std::vector<Binding> to = filter_bindings(defaults, place.device);
    to.append_range(place.action->get_bindings() | std::views::filter([&](const Binding& binding) {
                        return get_device_kind(binding) != place.device;
                    }));
    // Uses the default order if possible, so that the file shows it as
    // unchanged.
    bind(*place.action, std::ranges::is_permutation(to, defaults) ? defaults : to);
}

void Editor::swap_sticks() {
    for (const Layer* layer : layers_) {
        for (const Action* action : layer->get_actions()) {
            std::vector<Binding> to = action->get_bindings();
            for (Binding& binding : to) {
                if (Stick* stick = std::get_if<Stick>(&binding.input)) {
                    *stick = *stick == Stick::Left ? Stick::Right : Stick::Left;
                }
            }
            if (to != action->get_bindings()) {
                bind(*action, to);
            }
        }
    }
}

void Editor::set_press_kind(const Place& place, std::uint64_t which, const std::string& way) {
    std::vector<Binding> to = place.action->get_bindings();
    const std::vector<std::size_t> shown = find_bindings(to, place.device);
    if (which == 0 || which > shown.size()) {
        return;
    }
    Binding& binding = to.at(shown.at(static_cast<std::size_t>(which) - 1));
    if (!can_be_held(binding) || way == get_press_kind_name(binding.press_kind)) {
        return;
    }
    binding.press_kind = way == "tap" ? PressKind::Tap : PressKind::Press;
    binding.hold_seconds = 0.0F;
    if (way == "hold") {
        binding.press_kind = PressKind::Hold;
        const std::vector<Binding> defaults = get_default_bindings(*place.action);
        const auto held = std::ranges::find(defaults, PressKind::Hold, &Binding::press_kind);
        binding.hold_seconds = held == defaults.end() ? kDefaultHoldSeconds : held->hold_seconds;
    }
    bind(*place.action, to);
}

void Editor::unbind(const Place& place, std::uint64_t which) {
    std::vector<Binding> to = place.action->get_bindings();
    const std::vector<std::size_t> shown = find_bindings(to, place.device);
    if (which == 0 || which > shown.size() || is_binding_needed(place, shown.size())) {
        return;
    }
    to.erase(to.begin() +
             static_cast<std::ptrdiff_t>(shown.at(static_cast<std::size_t>(which) - 1)));
    bind(*place.action, to);
}

void Editor::update_last_device(const SDL_Event& event) {
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        last_device_ = DeviceKind::Gamepad;
        gamepad_type_ = SDL_GetGamepadTypeForID(event.gbutton.which);
    } else if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        last_device_ = DeviceKind::Keyboard;
    }
}

// Uses the first gamepad for the labels until one is pressed.
void Editor::find_gamepad() {
    if (gamepad_type_ != SDL_GAMEPAD_TYPE_UNKNOWN) {
        return;
    }
    int count = 0;
    SDL_JoystickID* const gamepads = SDL_GetGamepads(&count);
    if (gamepads != nullptr && count > 0) {
        gamepad_type_ = SDL_GetGamepadTypeForID(*gamepads);
    }
    SDL_free(gamepads);
}

bool Editor::handle(const SDL_Event& event) {
    update_last_device(event);
    const std::optional<Device> device = get_device(event);
    if (!listening_ || !device ||
        (*device == kKeyboard) != (listening_->place.device == DeviceKind::Keyboard)) {
        return false;
    }
    Listening& listening = *listening_;
    const timing::Time when = get_event_time(event);
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
        return event.key.repeat || event.key.scancode == SDL_SCANCODE_F1 ||
               handle_press(listening, static_cast<Button>(event.key.scancode), when);
    case SDL_EVENT_KEY_UP:
        return handle_release(listening, static_cast<Button>(event.key.scancode));
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        return event.button.button > SDL_BUTTON_X2 ||
               handle_press(listening, static_cast<Button>(kFirstMouse + event.button.button),
                            when);
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return handle_release(listening, static_cast<Button>(kFirstMouse + event.button.button));
    case SDL_EVENT_MOUSE_WHEEL:
        return event.wheel.y == 0.0F ||
               handle_press(listening, event.wheel.y > 0.0F ? kWheelUp : kWheelDown, when);
    case SDL_EVENT_MOUSE_MOTION:
        return handle_mouse_motion(listening, event.motion);
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        return event.gbutton.button >= SDL_GAMEPAD_BUTTON_COUNT ||
               handle_press(listening, static_cast<Button>(kFirstPad + event.gbutton.button), when);
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return handle_release(listening, static_cast<Button>(kFirstPad + event.gbutton.button));
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return handle_axis(listening, event.gaxis, when);
    case SDL_EVENT_GAMEPAD_REMOVED:
        listening_.reset();
        return false;
    default:
        return false;
    }
}

void Editor::update(timing::Time now) {
    if (listening_ && listening_->down.empty() && now > listening_->since + kMaxListenTime) {
        listening_.reset();
    }
}

bool Editor::handle_press(Listening& listening, Button button, timing::Time when) {
    listening.since = when;
    if (is_wheel(button)) {
        if (listening.place.action->get_kind() == Kind::Button) {
            finish_listening(listening, {.input = button, .modifiers = listening.down});
        }
        return true;
    }
    const bool dpad = button >= get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP) &&
                      button <= get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    if (listening.place.action->get_kind() != Kind::Button && dpad) {
        finish_listening(listening, {
                                        .input =
                                            FourButtons{
                                                get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP),
                                                get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
                                                get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
                                                get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
                                            },
                                        .modifiers = listening.down,
                                    });
        return true;
    }
    if (!has_item(listening.down, button)) {
        listening.down.push_back(button);
        listening.mouse_pixels = 0.0F;
    }
    return true;
}

// The last button pressed is the new binding, and the others are its
// modifiers.
bool Editor::handle_release(Listening& listening, Button button) {
    if (!has_item(listening.down, button)) {
        return false;
    }
    if (listening.place.action->get_kind() == Kind::Button) {
        std::vector<Button> with = listening.down;
        const Button last = with.back();
        with.pop_back();
        finish_listening(listening, {.input = last, .modifiers = std::move(with)});
        return true;
    }
    std::erase(listening.down, button);
    if (button < kFirstPad) {
        add_direction_key(listening, button);
    }
    return true;
}

void Editor::add_direction_key(Listening& listening, Button button) {
    if (has_item(listening.direction_keys, button)) {
        return;
    }
    listening.direction_keys.push_back(button);
    FourButtons four{};
    if (listening.direction_keys.size() == four.size()) {
        std::ranges::copy(listening.direction_keys, four.begin());
        finish_listening(listening, {.input = four, .modifiers = {}});
    }
}

bool Editor::handle_axis(Listening& listening, const SDL_GamepadAxisEvent& moved,
                         timing::Time when) {
    const float at = std::abs(static_cast<float>(moved.value) / 32767.0F);
    if (moved.axis >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        const auto trigger =
            static_cast<Button>(kFirstTrigger + moved.axis - SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        if (has_item(listening.down, trigger)) {
            return at > kTriggerUp || handle_release(listening, trigger);
        }
        return at > kTriggerDown && handle_press(listening, trigger, when);
    }
    if (listening.place.action->get_kind() != Kind::Button && at >= kStickThreshold) {
        finish_listening(
            listening,
            {
                .input = moved.axis <= SDL_GAMEPAD_AXIS_LEFTY ? Stick::Left : Stick::Right,
                .modifiers = listening.down,
            });
        return true;
    }
    // The game must see the stick return to its centre.
    return at >= kStickDeadZone;
}

bool Editor::handle_mouse_motion(Listening& listening, const SDL_MouseMotionEvent& moved) {
    if (listening.place.action->get_kind() != Kind::Look || listening.down.empty()) {
        return false;
    }
    listening.mouse_pixels += std::abs(moved.xrel) + std::abs(moved.yrel);
    if (listening.mouse_pixels >= kMouseThreshold) {
        finish_listening(listening, {.input = Motion{}, .modifiers = listening.down});
    }
    return true;
}

// Keeps the press kind of the binding that it replaces.
void Editor::finish_listening(const Listening& listening, Binding binding) {
    const Place place = listening.place;
    const std::optional<std::size_t> which = listening.replaced;
    listening_.reset();
    std::vector<Binding> to = place.action->get_bindings();
    const std::vector<std::size_t> shown = find_bindings(to, place.device);
    const std::vector<Binding> defaults =
        filter_bindings(get_default_bindings(*place.action), place.device);
    const Binding* like = nullptr;
    if (which && *which < shown.size()) {
        like = &to.at(shown.at(*which));
    } else if (!defaults.empty()) {
        like = &defaults.front();
    }
    if (like != nullptr && can_be_held(*like) && can_be_held(binding)) {
        binding.press_kind = like->press_kind;
        binding.hold_seconds = like->hold_seconds;
    }
    if (which && *which < shown.size()) {
        to.at(shown.at(*which)) = binding;
    } else {
        to.push_back(binding);
    }
    // Removes duplicates.
    std::vector<Binding> once;
    for (const Binding& each : to) {
        if (!has_item(once, each)) {
            once.push_back(each);
        }
    }
    bind(*place.action, once);
}

} // namespace bindings
