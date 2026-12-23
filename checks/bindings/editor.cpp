// Checks the bindings editor: what it shows, what it hears and what it changes.

#include "bindings/editor.h"

#include "bindings/labels.h"
#include "checks.h"
#include "common/check.h"
#include "files/files.h"

#include <cstdio>
#include <string>

namespace {

using bindings::Kind;
using check::expect;

const bindings::Layer kField("field", "What is under.");
const bindings::Action kRun(kField, "run", Kind::Direction, {"pad:left_stick", "keys:w,a,s,d"},
                            "run");
const bindings::Action kSee(kField, "see", Kind::Look, {"pad:right_stick", "mouse:right+motion"},
                            "look round");
const bindings::Action kLeap(kField, "leap", Kind::Button, {"pad:south", "key:space"}, "leap");
const bindings::Action kReturn(kField, "go_home", Kind::Button, {"pad:back"}, "go home");
const bindings::Action kQuit(kField, "quit", Kind::Button, {"pad:back (hold 1)"}, "quit");
const bindings::Action kChart(kField, "chart", Kind::Button, {"key:m"}, "see the chart");
const bindings::Layer kPaper("paper", "What is over it sometimes.");
const bindings::Action kFold(kPaper, "fold", Kind::Button, {"key:m"}, "put the chart away");
const bindings::Layer kAlways("always", "What is over all.");
const bindings::Action kOptions(kAlways, "options", Kind::Button, {"pad:start"}, "options");

constexpr Uint64 kSecond = 1'000'000'000;

SDL_Event make_key_event(SDL_Scancode code, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = code;
    event.key.down = down;
    return event;
}

SDL_Event make_button_event(SDL_GamepadButton which, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    event.gbutton.button = static_cast<Uint8>(which);
    event.gbutton.down = down;
    return event;
}

SDL_Event make_axis_event(SDL_GamepadAxis which, float to) {
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.axis = static_cast<Uint8>(which);
    event.gaxis.value = static_cast<Sint16>(to * 32767.0F);
    return event;
}

SDL_Event make_mouse_event(Uint8 which, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = which;
    event.button.down = down;
    return event;
}

SDL_Event make_motion_event(float right) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.xrel = right;
    return event;
}

// An editor with one action open for editing.
class Editing {
public:
    Editing(const char* device, const char* layer, const char* name)
        : editor_({&kField, &kPaper, &kAlways}, kAlways, kOptions) {
        ask(interface::ShowControls{});
        ask(interface::ControlsDevice{.device = device});
        ask(interface::EditControl{.layer = layer, .name = name});
    }

    void ask(const interface::Request& asked) {
        expect(editor_.handle_request(asked, 0), "what is the editor's to do is done by it");
    }
    bool handle(const SDL_Event& event) {
        return editor_.handle(event);
    }
    void wait(Uint64 now) {
        editor_.update(now);
    }
    [[nodiscard]] interface::Controls describe_controls() const {
        return editor_.describe_controls(0).value_or(interface::Controls{});
    }
    [[nodiscard]] interface::EditedControl get_edited() const {
        return describe_controls().editing.value_or(interface::EditedControl{});
    }

private:
    bindings::Editor editor_;
};

std::string write_bindings(const bindings::Action& action) {
    std::string all;
    for (const bindings::Binding& binding : action.get_bindings()) {
        all += (all.empty() ? "" : " | ") + bindings::write_binding(binding);
    }
    return all;
}

void check_labels() {
    const auto label = [](const char* text, SDL_GamepadType type) {
        const std::optional<bindings::Binding> binding = bindings::parse_binding(text);
        return binding && bindings::write_binding(*binding) == text
                   ? bindings::make_label(*binding, type)
                   : std::string("wrong");
    };
    expect(label("pad:l1+south", SDL_GAMEPAD_TYPE_PS5) == "L1 + Cross" &&
               label("pad:l1+south", SDL_GAMEPAD_TYPE_XBOXONE) == "LB + A" &&
               label("pad:l1+south", SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO) == "L + B" &&
               label("pad:l1+south", SDL_GAMEPAD_TYPE_UNKNOWN) == "LB + A",
           "a gamepad's buttons are called what is printed on them");
    expect(label("pad:start (tap)", SDL_GAMEPAD_TYPE_PS4) == "Options (tap)" &&
               label("pad:back (hold 1)", SDL_GAMEPAD_TYPE_PS4) == "Share (hold 1 s)" &&
               label("pad:back (hold)", SDL_GAMEPAD_TYPE_PS5) == "Create (hold)" &&
               label("pad:left_paddle1", SDL_GAMEPAD_TYPE_PS5) == "Left paddle1",
           "and how they are pressed is said");
    expect(label("keys:w,a,s,d", SDL_GAMEPAD_TYPE_UNKNOWN) == "W A S D" &&
               label("keys:up,left,down,right", SDL_GAMEPAD_TYPE_UNKNOWN) == "Arrow keys" &&
               label("pad:dpad", SDL_GAMEPAD_TYPE_UNKNOWN) == "D-pad" &&
               label("mouse:right+motion", SDL_GAMEPAD_TYPE_UNKNOWN) ==
                   "Right click + move mouse" &&
               label("mouse:wheel_up", SDL_GAMEPAD_TYPE_UNKNOWN) == "Wheel up",
           "directions and the mouse are called what they are");
}

void check_shown_controls() {
    Editing pad("gamepad", "field", "leap");
    const interface::Controls told = pad.describe_controls();
    const interface::ControlGroup& field = told.groups.at(0);
    expect(told.groups.size() == 3 && field.name == "Field" &&
               field.controls.at(3).title == "Go home" &&
               field.controls.at(0).bound == "Left stick" && field.controls.at(5).bound.empty(),
           "everything is shown, with what does it on the device shown");
    bool any = false;
    for (const interface::ControlGroup& group : told.groups) {
        for (const interface::Control& control : group.controls) {
            any = any || control.changed || control.shared;
        }
    }
    pad.ask(interface::ControlsDevice{.device = "keyboard"});
    expect(
        !any && !pad.describe_controls().groups.at(0).controls.at(5).shared,
        "a press and a hold, or a layer and one over it sometimes, do not get in each other's way");
}

void check_binding_buttons() {
    Editing pad("gamepad", "field", "leap");
    pad.ask(interface::Bind{.which = 1});
    expect(!pad.get_edited().asked.empty() && pad.get_edited().left == 5,
           "what to press is asked for");
    expect(!pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, false)),
           "what was held before is not taken when it is let go");
    expect(pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true)) &&
               pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_WEST, true)) &&
               !pad.get_edited().asked.empty() &&
               pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false)),
           "what is pressed is the editor's");
    expect(write_bindings(kLeap) == "pad:l1+west | key:space" && pad.get_edited().asked.empty() &&
               pad.get_edited().changed,
           "and is bound in place of what was, on that device only, once let go");
    pad.ask(interface::Bind{.which = 0});
    pad.handle(make_axis_event(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8F));
    pad.handle(make_axis_event(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.1F));
    expect(write_bindings(kLeap) == "pad:l1+west | key:space | pad:r2", "or as one more");
    pad.ask(interface::SetWay{.which = 2, .way = "hold"});
    expect(write_bindings(kLeap) == "pad:l1+west | key:space | pad:r2 (hold)" &&
               pad.get_edited().bound.at(1).way == "hold",
           "it can be made to be held");
    pad.ask(interface::Unbind{.which = 1});
    expect(write_bindings(kLeap) == "key:space | pad:r2 (hold)", "one can be taken away");
    pad.ask(interface::ResetControl{});
    expect(write_bindings(kLeap) == "pad:south | key:space" && !pad.get_edited().changed,
           "and all put back as it was");

    pad.ask(interface::Bind{.which = 1});
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_START, true));
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_START, false));
    expect(pad.get_edited().bound.at(0).shared == "Options",
           "what is done by the same button is said");
    pad.ask(interface::ResetControl{});

    pad.ask(interface::EditControl{.layer = "field", .name = "quit"});
    pad.ask(interface::Bind{.which = 1});
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_NORTH, true));
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_NORTH, false));
    expect(write_bindings(kQuit) == "pad:north (hold 1)",
           "what is held still is, on another button");
    pad.ask(interface::ResetControl{});

    pad.ask(interface::EditControl{.layer = "always", .name = "options"});
    pad.ask(interface::Unbind{.which = 1});
    expect(write_bindings(kOptions) == "pad:start" && pad.get_edited().bound.at(0).needed,
           "the last way in from a gamepad cannot be taken away");
}

void check_other_devices() {
    Editing keys("keyboard", "field", "leap");
    keys.ask(interface::Bind{.which = 1});
    expect(!keys.handle(make_key_event(SDL_SCANCODE_ESCAPE, true)) &&
               keys.handle(make_key_event(SDL_SCANCODE_F1, true)) &&
               !keys.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true)) &&
               !keys.handle(make_motion_event(50.0F)),
           "Escape, another device and the mouse moving are not the editor's, and F1 is nobody's");
    keys.wait(5 * kSecond);
    expect(!keys.get_edited().asked.empty(), "it waits");
    keys.wait((5 * kSecond) + 1);
    expect(keys.get_edited().asked.empty() && write_bindings(kLeap) == "pad:south | key:space",
           "but not for ever, and nothing is changed");

    keys.ask(interface::EditControl{.layer = "field", .name = "run"});
    keys.ask(interface::Bind{.which = 1});
    for (const SDL_Scancode code :
         {SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L}) {
        keys.handle(make_key_event(code, true));
        keys.handle(make_key_event(code, false));
    }
    expect(write_bindings(kRun) == "pad:left_stick | keys:i,j,k,l",
           "a direction is four keys, one after another");

    keys.ask(interface::EditControl{.layer = "field", .name = "see"});
    keys.ask(interface::Bind{.which = 1});
    keys.handle(make_mouse_event(SDL_BUTTON_MIDDLE, true));
    keys.handle(make_motion_event(30.0F));
    expect(write_bindings(kSee) == "pad:right_stick | mouse:middle+motion",
           "looking can be the mouse, with something held");

    keys.ask(interface::ControlsDevice{.device = "gamepad"});
    keys.ask(interface::SwapSticks{});
    expect(write_bindings(kRun) == "pad:right_stick | keys:i,j,k,l" &&
               write_bindings(kSee) == "pad:left_stick | mouse:middle+motion",
           "the sticks can be swapped");
    keys.ask(interface::EditControl{.layer = "field", .name = "run"});
    keys.ask(interface::Bind{.which = 1});
    keys.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.4F));
    keys.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.9F));
    expect(write_bindings(kRun) == "pad:left_stick | keys:i,j,k,l", "or one of them pushed for");
    keys.ask(interface::ResetControls{});
    expect(write_bindings(kSee) == "pad:right_stick | mouse:middle+motion",
           "everything is put back on the device shown, and not on the other");
    keys.ask(interface::ControlsDevice{.device = "keyboard"});
    keys.ask(interface::ResetControls{});
    expect(write_bindings(kSee) == "pad:right_stick | mouse:right+motion" &&
               write_bindings(kRun) == "pad:left_stick | keys:w,a,s,d",
           "and then on that");
}

} // namespace

void check_editor(const std::filesystem::path& file) {
    check_labels();
    check_shown_controls();
    settings::load(file, bindings::kBindings);
    check_binding_buttons();
    check_other_devices();
    Editing pad("gamepad", "field", "leap");
    pad.ask(interface::Unbind{.which = 1});
    expect(files::read(file).value_or("").find(R"(leap = { "key:space" }, -- default)") !=
               std::string::npos,
           "a change is written to the file");
    settings::load(std::nullopt, bindings::kBindings);
}
