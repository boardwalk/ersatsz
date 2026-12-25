// Checks the bindings editor: what it shows, what it hears and what it changes.

#include "bindings/editor.h"

#include "bindings/labels.h"
#include "checks.h"
#include "common/check.h"
#include "files/files.h"
#include "timing/timing.h"

#include <cstdio>
#include <string>

namespace {

using bindings::Kind;
using check::expect;

const bindings::Layer kField("field", "The lower layer.");
const bindings::Action kRun(kField, "run", Kind::Direction, {"pad:left_stick", "keys:w,a,s,d"},
                            "run");
const bindings::Action kSee(kField, "see", Kind::Look, {"pad:right_stick", "mouse:right+motion"},
                            "look round");
const bindings::Action kLeap(kField, "leap", Kind::Button, {"pad:south", "key:space"}, "leap");
const bindings::Action kReturn(kField, "go_home", Kind::Button, {"pad:back"}, "go home");
const bindings::Action kQuit(kField, "quit", Kind::Button, {"pad:back (hold 1)"}, "quit");
const bindings::Action kChart(kField, "chart", Kind::Button, {"key:m"}, "see the chart");
const bindings::Layer kPaper("paper", "A layer that is sometimes on.");
const bindings::Action kFold(kPaper, "fold", Kind::Button, {"key:m"}, "put the chart away");
const bindings::Layer kAlways("always", "The top layer.");
const bindings::Action kOptions(kAlways, "options", Kind::Button, {"pad:start", "key:o"},
                                "options");
const bindings::Layer kMenus("menus", "A layer over the top one that is sometimes on.");
const bindings::Action kUndo(kMenus, "undo", Kind::Button, {"pad:east", "key:o"}, "undo");

constexpr timing::Time kStart;
constexpr std::chrono::seconds kSecond(1);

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
        : editor_({&kField, &kPaper, &kAlways, &kMenus}, kAlways, {&kOptions, &kUndo}) {
        ask(interface::ShowControls{});
        ask(interface::ControlsDevice{.device = device});
        ask(interface::EditControl{.layer = layer, .name = name});
    }

    void ask(const interface::Request& asked) {
        expect(editor_.handle_request(asked, kStart), "the editor handles this event");
    }
    bool handle(const SDL_Event& event) {
        return editor_.handle(event);
    }
    void wait(timing::Duration since_start) {
        editor_.update(kStart + since_start);
    }
    [[nodiscard]] interface::Controls describe_controls() const {
        return editor_.describe_controls(kStart).value_or(interface::Controls{});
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
           "gamepad buttons are named as they are printed on that gamepad");
    expect(label("pad:start (tap)", SDL_GAMEPAD_TYPE_PS4) == "Options (tap)" &&
               label("pad:back (hold 1)", SDL_GAMEPAD_TYPE_PS4) == "Share (hold 1 s)" &&
               label("pad:back (hold)", SDL_GAMEPAD_TYPE_PS5) == "Create (hold)" &&
               label("pad:left_paddle1", SDL_GAMEPAD_TYPE_PS5) == "Left paddle1",
           "a button's name includes how it is pressed");
    expect(label("keys:w,a,s,d", SDL_GAMEPAD_TYPE_UNKNOWN) == "W A S D" &&
               label("keys:up,left,down,right", SDL_GAMEPAD_TYPE_UNKNOWN) == "Arrow keys" &&
               label("pad:dpad", SDL_GAMEPAD_TYPE_UNKNOWN) == "D-pad" &&
               label("mouse:right+motion", SDL_GAMEPAD_TYPE_UNKNOWN) ==
                   "Right click + move mouse" &&
               label("mouse:wheel_up", SDL_GAMEPAD_TYPE_UNKNOWN) == "Wheel up",
           "directions and mouse movement have readable names");
}

void check_shown_controls() {
    Editing pad("gamepad", "field", "leap");
    const interface::Controls told = pad.describe_controls();
    const interface::ControlGroup& field = told.groups.at(0);
    expect(told.groups.size() == 4 && field.name == "Field" &&
               field.controls.at(3).title == "Go home" &&
               field.controls.at(0).bound == "Left stick" && field.controls.at(5).bound.empty(),
           "the editor lists every action, with its binding on the device shown");
    bool any = false;
    for (const interface::ControlGroup& group : told.groups) {
        for (const interface::Control& control : group.controls) {
            any = any || control.changed || control.shared;
        }
    }
    pad.ask(interface::ControlsDevice{.device = "keyboard"});
    expect(!any && !pad.describe_controls().groups.at(0).controls.at(5).shared,
           "a press and a hold do not conflict, nor do a layer and one that is sometimes over it");
}

void check_binding_buttons() {
    Editing pad("gamepad", "field", "leap");
    pad.ask(interface::Bind{.which = 1});
    expect(!pad.get_edited().asked.empty() && pad.get_edited().left == 5,
           "the editor asks for a button to press");
    expect(!pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, false)),
           "releasing a button that was already held does not bind it");
    expect(pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true)) &&
               pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_WEST, true)) &&
               !pad.get_edited().asked.empty() &&
               pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false)),
           "the editor takes the buttons that are pressed");
    expect(write_bindings(kLeap) == "pad:l1+west | key:space" && pad.get_edited().asked.empty() &&
               pad.get_edited().changed,
           "releasing the buttons replaces the binding, on that device only");
    pad.ask(interface::Bind{.which = 0});
    pad.handle(make_axis_event(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8F));
    pad.handle(make_axis_event(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.1F));
    expect(write_bindings(kLeap) == "pad:l1+west | key:space | pad:r2",
           "a binding can be added to the ones already there");
    pad.ask(interface::SetWay{.which = 2, .way = "hold"});
    expect(write_bindings(kLeap) == "pad:l1+west | key:space | pad:r2 (hold)" &&
               pad.get_edited().bound.at(1).way == "hold",
           "a binding can be changed to a hold");
    pad.ask(interface::Unbind{.which = 1});
    expect(write_bindings(kLeap) == "key:space | pad:r2 (hold)", "a binding can be removed");
    pad.ask(interface::ResetControl{});
    expect(write_bindings(kLeap) == "pad:south | key:space" && !pad.get_edited().changed,
           "an action can be reset to its default bindings");

    pad.ask(interface::Bind{.which = 1});
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_START, true));
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_START, false));
    expect(pad.get_edited().bound.at(0).shared == "Options",
           "the editor lists the actions that share a button");
    pad.ask(interface::ResetControl{});

    pad.ask(interface::EditControl{.layer = "field", .name = "quit"});
    pad.ask(interface::Bind{.which = 1});
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_NORTH, true));
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_NORTH, false));
    expect(write_bindings(kQuit) == "pad:north (hold 1)",
           "rebinding a hold to another button keeps it a hold");
    pad.ask(interface::ResetControl{});

    pad.ask(interface::EditControl{.layer = "always", .name = "options"});
    pad.ask(interface::Unbind{.which = 1});
    expect(write_bindings(kOptions) == "pad:start | key:o" && pad.get_edited().bound.at(0).needed,
           "the last gamepad binding that opens the menu cannot be removed");
    pad.ask(interface::EditControl{.layer = "menus", .name = "undo"});
    pad.ask(interface::Unbind{.which = 1});
    expect(write_bindings(kUndo) == "pad:east | key:o" && pad.get_edited().bound.at(0).needed,
           "the last gamepad binding that goes back cannot be removed");
    pad.ask(interface::ControlsDevice{.device = "keyboard"});
    expect(pad.get_edited().bound.at(0).shared.empty(),
           "a layer that is sometimes over the top one conflicts with it");
}

void check_other_devices() {
    Editing keys("keyboard", "field", "leap");
    keys.ask(interface::Bind{.which = 1});
    expect(keys.handle(make_key_event(SDL_SCANCODE_ESCAPE, true)) &&
               keys.handle(make_key_event(SDL_SCANCODE_ESCAPE, false)) &&
               write_bindings(kLeap) == "pad:south | key:escape",
           "Escape can be bound");
    keys.ask(interface::ResetControl{});
    keys.ask(interface::Bind{.which = 1});
    expect(keys.handle(make_key_event(SDL_SCANCODE_F1, true)) &&
               !keys.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true)) &&
               !keys.handle(make_motion_event(50.0F)),
           "the editor lets other devices and mouse movement through, and takes F1 without binding "
           "it");
    keys.wait(5 * kSecond);
    expect(!keys.get_edited().asked.empty(),
           "the editor still waits for a button after five seconds");
    keys.wait((5 * kSecond) + std::chrono::nanoseconds(1));
    expect(keys.get_edited().asked.empty() && write_bindings(kLeap) == "pad:south | key:space",
           "the editor stops asking after a while, and changes nothing");

    keys.ask(interface::EditControl{.layer = "field", .name = "run"});
    keys.ask(interface::Bind{.which = 1});
    for (const SDL_Scancode code :
         {SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L}) {
        keys.handle(make_key_event(code, true));
        keys.handle(make_key_event(code, false));
    }
    expect(write_bindings(kRun) == "pad:left_stick | keys:i,j,k,l",
           "a direction is bound to four keys, one after another");

    keys.ask(interface::EditControl{.layer = "field", .name = "see"});
    keys.ask(interface::Bind{.which = 1});
    keys.handle(make_mouse_event(SDL_BUTTON_MIDDLE, true));
    keys.handle(make_motion_event(30.0F));
    expect(write_bindings(kSee) == "pad:right_stick | mouse:middle+motion",
           "looking can be bound to the mouse with a button held");

    keys.ask(interface::ControlsDevice{.device = "gamepad"});
    keys.ask(interface::SwapSticks{});
    expect(write_bindings(kRun) == "pad:right_stick | keys:i,j,k,l" &&
               write_bindings(kSee) == "pad:left_stick | mouse:middle+motion",
           "the two sticks can be swapped");
    keys.ask(interface::EditControl{.layer = "field", .name = "run"});
    keys.ask(interface::Bind{.which = 1});
    keys.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.4F));
    keys.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.9F));
    expect(write_bindings(kRun) == "pad:left_stick | keys:i,j,k,l",
           "a direction can go back to a stick by pushing it");
    keys.ask(interface::ResetControls{});
    expect(write_bindings(kSee) == "pad:right_stick | mouse:middle+motion",
           "a reset affects only the device shown");
    keys.ask(interface::ControlsDevice{.device = "keyboard"});
    keys.ask(interface::ResetControls{});
    expect(write_bindings(kSee) == "pad:right_stick | mouse:right+motion" &&
               write_bindings(kRun) == "pad:left_stick | keys:w,a,s,d",
           "a reset then affects the other device when it is shown");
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
    expect(files::read(file).value_or("").contains(R"(leap = { "key:space" }, -- default)"),
           "a change is written to the file");
    settings::load(std::nullopt, bindings::kBindings);
}
