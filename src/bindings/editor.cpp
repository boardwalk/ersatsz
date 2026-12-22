#include "bindings/editor.h"

#include "bindings/labels.h"
#include "logging/logging.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <ranges>
#include <string_view>
#include <utility>

namespace bindings {

namespace {

const logging::Tag kLog("bindings");

// Nothing pressed for this long, in nanoseconds, what was to be bound stays as
// it was.
constexpr Uint64 kWaits = 5'000'000'000;
// A stick is meant once it is pushed this far, and the mouse once it has
// moved this many pixels with something held.
constexpr float kStickMeant = 0.7F;
constexpr float kMouseMeant = 20.0F;

template <typename List, typename One> bool contains(const List& list, const One& one) {
    return std::ranges::find(list, one) != std::ranges::end(list);
}

bool is_wheel(Button button) {
    return button == kWheelUp || button == kWheelDown;
}

// Whether a binding can be a tap or a hold.
bool has_ways(const Binding& binding) {
    const Button* button = std::get_if<Button>(&binding.input);
    return button != nullptr && !is_wheel(*button);
}

const char* way_name(Way way) {
    switch (way) {
    case Way::Press:
        return "press";
    case Way::Tap:
        return "tap";
    case Way::Hold:
        break;
    }
    return "hold";
}

// The buttons an input is made of: none for a stick or the mouse.
std::vector<Button> buttons_of(const Binding& binding) {
    if (const Button* button = std::get_if<Button>(&binding.input)) {
        return {*button};
    }
    if (const Four* four = std::get_if<Four>(&binding.input)) {
        return {four->begin(), four->end()};
    }
    return {};
}

// Whether two bindings are done by the same thing with the same held.
bool same_input(const Binding& a, const Binding& b) {
    if (!std::ranges::is_permutation(a.with, b.with)) {
        return false;
    }
    const std::vector<Button> of_a = buttons_of(a);
    const std::vector<Button> of_b = buttons_of(b);
    if (of_a.empty() || of_b.empty()) {
        return a.input == b.input;
    }
    return std::ranges::any_of(of_a, [&](Button button) { return contains(of_b, button); });
}

std::vector<Binding> fallback_of(const Action& action) {
    std::vector<Binding> bound;
    const settings::Given given = action.fallback();
    if (const auto* texts = std::get_if<settings::Given::Texts>(&given.value)) {
        for (const std::string& text : *texts) {
            if (std::optional<Binding> binding = binding_of(text)) {
                bound.push_back(*std::move(binding));
            }
        }
    }
    return bound;
}

} // namespace

Editor::Shown Editor::shown_of(const Binding& binding) {
    if (std::holds_alternative<Stick>(binding.input)) {
        return Shown::Gamepad;
    }
    const std::vector<Button> buttons = buttons_of(binding);
    return !buttons.empty() && buttons.front() >= kFirstPad && buttons.front() < kFirstMouse
               ? Shown::Gamepad
               : Shown::Keyboard;
}

std::vector<std::size_t> Editor::places(const std::vector<Binding>& bound) const {
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < bound.size(); ++i) {
        if (shown_of(bound.at(i)) == shown_) {
            places.push_back(i);
        }
    }
    return places;
}

std::vector<Binding> Editor::on_shown(const std::vector<Binding>& bound) const {
    std::vector<Binding> list;
    std::ranges::copy_if(bound, std::back_inserter(list),
                         [&](const Binding& binding) { return shown_of(binding) == shown_; });
    return list;
}

bool Editor::changed(const Action& action) const {
    return on_shown(action.bound()) != on_shown(fallback_of(action));
}

// What else a binding of an action's does at the same time, or would do and
// cannot: another action of its layer done by the same thing, but for one
// held and the other not; or one of the layer over all, or under that. Two
// layers one of which lies over the other only sometimes are meant to share.
std::string Editor::shared_with(const Action& action, const Binding& binding) const {
    std::string names;
    for (const Layer* layer : layers_) {
        const bool same_layer = layer == &action.layer();
        if (!same_layer && layer != &over_ && &action.layer() != &over_) {
            continue;
        }
        for (const Action* other : layer->actions()) {
            const bool shares =
                other != &action && std::ranges::any_of(other->bound(), [&](const Binding& each) {
                    const bool told_apart =
                        same_layer && (each.way == Way::Hold) != (binding.way == Way::Hold);
                    return same_input(each, binding) && !told_apart;
                });
            if (shares) {
                names += (names.empty() ? "" : ", ") + sentence_of(other->key());
            }
        }
    }
    return names;
}

// ---- What it shows ----

std::optional<interface::Controls> Editor::tell(Uint64 now) const {
    if (!open_) {
        return std::nullopt;
    }
    interface::Controls controls;
    controls.device = shown_ == Shown::Gamepad ? "gamepad" : "keyboard";
    controls.told = told_;
    for (const Layer* layer : layers_) {
        interface::ControlGroup group{.name = sentence_of(layer->name()), .controls = {}};
        for (const Action* action : layer->actions()) {
            interface::Control control{
                .layer = layer->name(),
                .name = action->key(),
                .title = sentence_of(action->key()),
                .bound = {},
                .changed = changed(*action),
                .shared = false,
            };
            for (const Binding& binding : on_shown(action->bound())) {
                control.bound += (control.bound.empty() ? "" : ", ") + label_of(binding, type_);
                control.shared = control.shared || !shared_with(*action, binding).empty();
            }
            group.controls.push_back(std::move(control));
        }
        controls.groups.push_back(std::move(group));
    }
    if (editing_ != nullptr) {
        controls.editing = edited(*editing_, now);
    }
    return controls;
}

interface::EditedControl Editor::edited(const Action& action, Uint64 now) const {
    interface::EditedControl edited{
        .title = sentence_of(action.key()),
        .help = sentence_of(action.help()),
        .bound = {},
        .changed = changed(action),
        .asked = {},
        .left = 0,
    };
    const std::vector<Binding> bound = on_shown(action.bound());
    for (const Binding& binding : bound) {
        Binding pressed = binding;
        pressed.way = Way::Press;
        edited.bound.push_back({
            .label = label_of(pressed, type_),
            .way = has_ways(binding) ? way_name(binding.way) : "",
            .shared = shared_with(action, binding),
            .needed = &action == &needed_ && shown_ == Shown::Gamepad && bound.size() == 1,
        });
    }
    if (listening_) {
        edited.asked = asked_for(action, *listening_);
        const Uint64 waited = now > listening_->since ? now - listening_->since : 0;
        edited.left = (kWaits - std::min(waited, kWaits) + 999'999'999) / 1'000'000'000;
    }
    return edited;
}

std::string Editor::asked_for(const Action& action, const Listening& listening) const {
    const bool gamepad = shown_ == Shown::Gamepad;
    if (action.kind() == Kind::Button) {
        return gamepad ? "Press a button on the gamepad." : "Press a key or a mouse button.";
    }
    if (gamepad) {
        return "Push a stick, or press the D-pad.";
    }
    if (listening.four.empty() && action.kind() == Kind::Look) {
        return "Hold a button and move the mouse, or press the key for up.";
    }
    constexpr std::array<std::string_view, 4> kWays = {"up", "left", "down", "right"};
    return "Press the key for " +
           std::string(kWays.at(std::min(listening.four.size(), kWays.size() - 1))) + ".";
}

// ---- What is asked of it ----

bool Editor::request(const interface::Request& asked, Uint64 now) {
    if (std::holds_alternative<interface::ShowControls>(asked)) {
        open_ = true;
        shown_ = used_;
        find_gamepad();
        editing_ = nullptr;
        listening_.reset();
        told_.clear();
        return true;
    }
    if (std::holds_alternative<interface::CloseControls>(asked)) {
        open_ = false;
        editing_ = nullptr;
        listening_.reset();
        return true;
    }
    if (const auto* device = std::get_if<interface::ControlsDevice>(&asked)) {
        shown_ = device->device == "gamepad" ? Shown::Gamepad : Shown::Keyboard;
        listening_.reset();
        return true;
    }
    if (const auto* control = std::get_if<interface::EditControl>(&asked)) {
        edit(control->layer, control->name);
        return true;
    }
    if (std::holds_alternative<interface::ResetControls>(asked)) {
        for (const Layer* layer : layers_) {
            for (const Action* action : layer->actions()) {
                reset(*action);
            }
        }
        return true;
    }
    if (std::holds_alternative<interface::SwapSticks>(asked)) {
        swap_sticks();
        return true;
    }
    return change_one(asked, now);
}

// What is asked of the action being edited.
bool Editor::change_one(const interface::Request& asked, Uint64 now) {
    if (std::holds_alternative<interface::DoneControl>(asked)) {
        editing_ = nullptr;
        listening_.reset();
    } else if (const auto* one = std::get_if<interface::Bind>(&asked)) {
        if (editing_ != nullptr) {
            const std::size_t count = on_shown(editing_->bound()).size();
            listening_ = Listening{.which = {}, .since = now, .down = {}, .four = {}};
            if (one->which > 0 && one->which <= count) {
                listening_->which = static_cast<std::size_t>(one->which) - 1;
            }
        }
    } else if (std::holds_alternative<interface::StopBinding>(asked)) {
        listening_.reset();
    } else if (const auto* way = std::get_if<interface::SetWay>(&asked)) {
        set_way(way->which, way->way);
    } else if (const auto* gone = std::get_if<interface::Unbind>(&asked)) {
        unbind(gone->which);
    } else if (std::holds_alternative<interface::ResetControl>(asked)) {
        if (editing_ != nullptr) {
            reset(*editing_);
        }
    } else {
        return false;
    }
    return true;
}

void Editor::edit(const std::string& layer, const std::string& name) {
    listening_.reset();
    for (const Layer* each : layers_) {
        for (const Action* action : each->actions()) {
            if (layer == each->name() && name == action->key()) {
                editing_ = action;
            }
        }
    }
}

void Editor::bind(const Action& action, const std::vector<Binding>& to) {
    settings::Given::Texts texts;
    texts.reserve(to.size());
    for (const Binding& binding : to) {
        texts.push_back(text_of(binding));
    }
    told_.clear();
    if (const std::optional<std::string> why = settings::set(action, {texts}, true)) {
        logging::warn(kLog, "{}.{}: {}", action.layer().name(), action.key(), *why);
        told_ = "This couldn't be saved.";
    }
}

// Back to what it is by default on the device shown, whatever it is bound to
// on the other.
void Editor::reset(const Action& action) {
    if (!changed(action)) {
        return;
    }
    const std::vector<Binding> fallback = fallback_of(action);
    std::vector<Binding> to = on_shown(fallback);
    std::ranges::copy_if(action.bound(), std::back_inserter(to),
                         [&](const Binding& binding) { return shown_of(binding) != shown_; });
    // In the order it has by default, if that is what it then is.
    bind(action, std::ranges::is_permutation(to, fallback) ? fallback : to);
}

void Editor::swap_sticks() {
    for (const Layer* layer : layers_) {
        for (const Action* action : layer->actions()) {
            std::vector<Binding> to = action->bound();
            for (Binding& binding : to) {
                if (Stick* stick = std::get_if<Stick>(&binding.input)) {
                    *stick = *stick == Stick::Left ? Stick::Right : Stick::Left;
                }
            }
            if (to != action->bound()) {
                bind(*action, to);
            }
        }
    }
}

void Editor::set_way(std::uint64_t which, const std::string& way) {
    if (editing_ == nullptr) {
        return;
    }
    std::vector<Binding> to = editing_->bound();
    const std::vector<std::size_t> shown = places(to);
    if (which == 0 || which > shown.size()) {
        return;
    }
    Binding& binding = to.at(shown.at(static_cast<std::size_t>(which) - 1));
    if (!has_ways(binding) || way == way_name(binding.way)) {
        return;
    }
    binding.way = way == "tap" ? Way::Tap : Way::Press;
    binding.hold = 0.0F;
    if (way == "hold") {
        binding.way = Way::Hold;
        // For as long as it is held by default, if it is.
        const std::vector<Binding> fallback = fallback_of(*editing_);
        const auto held = std::ranges::find(fallback, Way::Hold, &Binding::way);
        binding.hold = held == fallback.end() ? kHold : held->hold;
    }
    bind(*editing_, to);
}

void Editor::unbind(std::uint64_t which) {
    if (editing_ == nullptr) {
        return;
    }
    std::vector<Binding> to = editing_->bound();
    const std::vector<std::size_t> shown = places(to);
    const bool needed = editing_ == &needed_ && shown_ == Shown::Gamepad && shown.size() == 1;
    if (which == 0 || which > shown.size() || needed) {
        return;
    }
    to.erase(to.begin() +
             static_cast<std::ptrdiff_t>(shown.at(static_cast<std::size_t>(which) - 1)));
    bind(*editing_, to);
}

// ---- What it hears ----

// Which kind of device is being used, by what is pressed.
void Editor::heard(const SDL_Event& event) {
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        used_ = Shown::Gamepad;
        type_ = SDL_GetGamepadTypeForID(event.gbutton.which);
    } else if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        used_ = Shown::Keyboard;
    }
}

// Where no gamepad has been pressed yet, the first there is says what its
// buttons are called.
void Editor::find_gamepad() {
    if (type_ != SDL_GAMEPAD_TYPE_UNKNOWN) {
        return;
    }
    int count = 0;
    SDL_JoystickID* const gamepads = SDL_GetGamepads(&count);
    if (gamepads != nullptr && count > 0) {
        type_ = SDL_GetGamepadTypeForID(*gamepads);
    }
    SDL_free(gamepads);
}

bool Editor::takes(const SDL_Event& event) {
    heard(event);
    const std::optional<Device> device = device_of(event);
    if (!listening_ || editing_ == nullptr || !device ||
        (*device == kKeyboard) != (shown_ == Shown::Keyboard)) {
        return false;
    }
    Listening& listening = *listening_;
    const Uint64 when = event.common.timestamp;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
        if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
            return false;
        }
        return event.key.repeat || event.key.scancode == SDL_SCANCODE_F1 ||
               pressed(listening, static_cast<Button>(event.key.scancode), when);
    case SDL_EVENT_KEY_UP:
        return let_go(listening, static_cast<Button>(event.key.scancode));
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        return event.button.button > SDL_BUTTON_X2 ||
               pressed(listening, static_cast<Button>(kFirstMouse + event.button.button), when);
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return let_go(listening, static_cast<Button>(kFirstMouse + event.button.button));
    case SDL_EVENT_MOUSE_WHEEL:
        return event.wheel.y == 0.0F ||
               pressed(listening, event.wheel.y > 0.0F ? kWheelUp : kWheelDown, when);
    case SDL_EVENT_MOUSE_MOTION:
        return dragged(listening, event.motion);
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        return event.gbutton.button >= SDL_GAMEPAD_BUTTON_COUNT ||
               pressed(listening, static_cast<Button>(kFirstPad + event.gbutton.button), when);
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return let_go(listening, static_cast<Button>(kFirstPad + event.gbutton.button));
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return pushed(listening, event.gaxis);
    case SDL_EVENT_GAMEPAD_REMOVED:
        listening_.reset();
        return false;
    default:
        return false;
    }
}

void Editor::waited(Uint64 now) {
    if (listening_ && listening_->down.empty() && now > listening_->since + kWaits) {
        listening_.reset();
    }
}

bool Editor::pressed(Listening& listening, Button button, Uint64 when) {
    listening.since = when;
    if (is_wheel(button)) {
        if (editing_->kind() == Kind::Button) {
            chosen({.input = button, .with = listening.down}, listening.which);
        }
        return true;
    }
    const bool dpad =
        button >= pad(SDL_GAMEPAD_BUTTON_DPAD_UP) && button <= pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    if (editing_->kind() != Kind::Button && dpad) {
        chosen(
            {
                .input =
                    Four{
                        pad(SDL_GAMEPAD_BUTTON_DPAD_UP),
                        pad(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
                        pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
                        pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
                    },
                .with = listening.down,
            },
            listening.which);
        return true;
    }
    if (!contains(listening.down, button)) {
        listening.down.push_back(button);
        listening.moved = 0.0F;
    }
    return true;
}

// Whatever was pressed last is what is bound, with what was held then: once
// any of it is let go, there is no more to come. What was pressed before it
// was waited for is nothing to the editor.
bool Editor::let_go(Listening& listening, Button button) {
    if (!contains(listening.down, button)) {
        return false;
    }
    if (editing_->kind() == Kind::Button) {
        std::vector<Button> with = listening.down;
        const Button last = with.back();
        with.pop_back();
        chosen({.input = last, .with = std::move(with)}, listening.which);
        return true;
    }
    std::erase(listening.down, button);
    if (button < kFirstPad) {
        four_key(listening, button);
    }
    return true;
}

// The next of the four keys of a direction, each a different one.
void Editor::four_key(Listening& listening, Button button) {
    if (contains(listening.four, button)) {
        return;
    }
    listening.four.push_back(button);
    Four four{};
    if (listening.four.size() == four.size()) {
        std::ranges::copy(listening.four, four.begin());
        chosen({.input = four, .with = {}}, listening.which);
    }
}

bool Editor::pushed(Listening& listening, const SDL_GamepadAxisEvent& moved) {
    const float at = std::abs(static_cast<float>(moved.value) / 32767.0F);
    if (moved.axis >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        const auto trigger =
            static_cast<Button>(kFirstTrigger + moved.axis - SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        if (contains(listening.down, trigger)) {
            return at > kTriggerUp || let_go(listening, trigger);
        }
        return at > kTriggerDown && pressed(listening, trigger, moved.timestamp);
    }
    if (editing_->kind() != Kind::Button && at >= kStickMeant) {
        chosen(
            {
                .input = moved.axis <= SDL_GAMEPAD_AXIS_LEFTY ? Stick::Left : Stick::Right,
                .with = listening.down,
            },
            listening.which);
        return true;
    }
    // One going back to rest is let by, for whoever had it pushed.
    return at >= kStickDeadZone;
}

bool Editor::dragged(Listening& listening, const SDL_MouseMotionEvent& moved) {
    if (editing_->kind() != Kind::Look || listening.down.empty()) {
        return false;
    }
    listening.moved += std::abs(moved.xrel) + std::abs(moved.yrel);
    if (listening.moved >= kMouseMeant) {
        chosen({.input = Motion{}, .with = listening.down}, listening.which);
    }
    return true;
}

// Something has been pressed to be bound. It is pressed as what it replaces
// was, or as the action is by default.
void Editor::chosen(Binding binding, std::optional<std::size_t> which) {
    listening_.reset();
    std::vector<Binding> to = editing_->bound();
    const std::vector<std::size_t> shown = places(to);
    const std::vector<Binding> fallback = on_shown(fallback_of(*editing_));
    const Binding* like = nullptr;
    if (which && *which < shown.size()) {
        like = &to.at(shown.at(*which));
    } else if (!fallback.empty()) {
        like = &fallback.front();
    }
    if (like != nullptr && has_ways(*like) && has_ways(binding)) {
        binding.way = like->way;
        binding.hold = like->hold;
    }
    if (which && *which < shown.size()) {
        to.at(shown.at(*which)) = binding;
    } else {
        to.push_back(binding);
    }
    // Only once, if it was bound to that already.
    std::vector<Binding> once;
    for (const Binding& each : to) {
        if (!contains(once, each)) {
            once.push_back(each);
        }
    }
    bind(*editing_, once);
}

} // namespace bindings
