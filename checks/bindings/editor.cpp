// Checks the bindings editor: what it shows, what it hears and what it changes.

#include "bindings/editor.h"

#include "bindings/labels.h"
#include "checks.h"
#include "common/check.h"
#include "files/files.h"
#include "timing/timing.h"

#include <cstdint>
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

// An editor, and the action and device that the requests are about.
class Editing {
public:
    Editing(const char* device, const char* layer, const char* name)
        : editor_({&kField, &kPaper, &kAlways, &kMenus}, kAlways, {&kOptions, &kUndo}),
          place_{.layer = layer, .name = name, .device = device} {
        ask(interface::ShowControls{});
    }

    void show_device(const char* device) {
        place_.device = device;
    }
    void choose_control(const char* layer, const char* name) {
        place_.layer = layer;
        place_.name = name;
    }
    void bind(std::uint64_t which) {
        ask(interface::Bind{.place = place_, .which = which});
    }
    void set_way(std::uint64_t which, const char* way) {
        ask(interface::SetWay{.place = place_, .which = which, .way = way});
    }
    void unbind(std::uint64_t which) {
        ask(interface::Unbind{.place = place_, .which = which});
    }
    void reset_control() {
        ask(interface::ResetControl{.place = place_});
    }
    void reset_controls() {
        ask(interface::ResetControls{.device = place_.device});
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
    [[nodiscard]] interface::DeviceBindings get_bindings() const {
        for (const interface::ControlGroup& group : describe_controls().groups) {
            for (const interface::Control& control : group.controls) {
                if (control.layer == place_.layer && control.name == place_.name) {
                    return place_.device == "gamepad" ? control.gamepad : control.keyboard;
                }
            }
        }
        return {};
    }
    // Returns zero if it is not waiting for a button.
    [[nodiscard]] std::uint64_t get_seconds_left() const {
        const interface::Controls controls = describe_controls();
        return controls.listening ? controls.listening->left : 0;
    }

private:
    bindings::Editor editor_;
    interface::ControlPlace place_;
};

std::string write_bindings(const bindings::Action& action) {
    std::string all;
    for (const bindings::Binding& binding : action.get_bindings()) {
        all += (all.empty() ? "" : " | ") + bindings::write_binding(binding);
    }
    return all;
}

void check_shown_controls() {
    const Editing pad("gamepad", "field", "leap");
    const interface::Controls told = pad.describe_controls();
    const interface::ControlGroup& field = told.groups.at(0);
    expect(told.groups.size() == 4 && field.name == "Field" &&
               field.controls.at(3).title == "Go home" &&
               field.controls.at(0).gamepad.label == "Left stick" &&
               field.controls.at(5).gamepad.label.empty() &&
               !field.controls.at(5).keyboard.label.empty(),
           "the editor lists every action, with its bindings on each kind of device");
    bool any = false;
    for (const interface::ControlGroup& group : told.groups) {
        for (const interface::Control& control : group.controls) {
            any = any || control.gamepad.changed || control.keyboard.changed;
            for (const interface::Bound& bound : control.gamepad.bound) {
                any = any || !bound.shared.empty();
            }
        }
    }
    expect(!any && field.controls.at(5).keyboard.bound.at(0).shared.empty(),
           "a press and a hold do not conflict, nor do a layer and one that is sometimes over it");
}

void check_binding_buttons() {
    Editing pad("gamepad", "field", "leap");
    pad.bind(1);
    expect(pad.get_seconds_left() == 5, "the editor asks for a button to press");
    expect(!pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, false)),
           "releasing a button that was already held does not bind it");
    expect(pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true)) &&
               pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_WEST, true)) &&
               pad.describe_controls().listening.has_value() &&
               pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false)),
           "the editor takes the buttons that are pressed");
    expect(write_bindings(kLeap) == "pad:l1+west | key:space" &&
               !pad.describe_controls().listening.has_value() && pad.get_bindings().changed,
           "releasing the buttons replaces the binding, on that device only");
    pad.bind(0);
    pad.handle(make_axis_event(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8F));
    pad.handle(make_axis_event(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.1F));
    expect(write_bindings(kLeap) == "pad:l1+west | key:space | pad:r2",
           "a binding can be added to the ones already there");
    pad.set_way(2, "hold");
    expect(write_bindings(kLeap) == "pad:l1+west | key:space | pad:r2 (hold)" &&
               pad.get_bindings().bound.at(1).way == "hold",
           "a binding can be changed to a hold");
    pad.unbind(1);
    expect(write_bindings(kLeap) == "key:space | pad:r2 (hold)", "a binding can be removed");
    pad.reset_control();
    expect(write_bindings(kLeap) == "pad:south | key:space" && !pad.get_bindings().changed,
           "an action can be reset to its default bindings");

    pad.bind(1);
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_START, true));
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_START, false));
    expect(pad.get_bindings().bound.at(0).shared == "Options",
           "the editor lists the actions that share a button");
    pad.reset_control();

    pad.choose_control("field", "quit");
    pad.bind(1);
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_NORTH, true));
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_NORTH, false));
    expect(write_bindings(kQuit) == "pad:north (hold 1)",
           "rebinding a hold to another button keeps it a hold");
    pad.reset_control();

    pad.choose_control("always", "options");
    pad.unbind(1);
    expect(write_bindings(kOptions) == "pad:start | key:o" && pad.get_bindings().bound.at(0).needed,
           "the last gamepad binding that opens the menu cannot be removed");
    pad.choose_control("menus", "undo");
    pad.unbind(1);
    expect(write_bindings(kUndo) == "pad:east | key:o" && pad.get_bindings().bound.at(0).needed,
           "the last gamepad binding that goes back cannot be removed");
    pad.show_device("keyboard");
    expect(pad.get_bindings().bound.at(0).shared.empty(),
           "a layer that is sometimes over the top one conflicts with it");
}

void check_other_devices() {
    Editing keys("keyboard", "field", "leap");
    keys.bind(1);
    expect(keys.handle(make_key_event(SDL_SCANCODE_ESCAPE, true)) &&
               keys.handle(make_key_event(SDL_SCANCODE_ESCAPE, false)) &&
               write_bindings(kLeap) == "pad:south | key:escape",
           "Escape can be bound");
    keys.reset_control();
    keys.bind(1);
    expect(keys.handle(make_key_event(SDL_SCANCODE_F1, true)) &&
               !keys.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true)) &&
               !keys.handle(make_motion_event(50.0F)),
           "the editor lets other devices and mouse movement through, and takes F1 without binding "
           "it");
    keys.wait(5 * kSecond);
    expect(keys.describe_controls().listening.has_value(),
           "the editor still waits for a button after five seconds");
    keys.wait((5 * kSecond) + std::chrono::nanoseconds(1));
    expect(!keys.describe_controls().listening.has_value() &&
               write_bindings(kLeap) == "pad:south | key:space",
           "the editor stops asking after a while, and changes nothing");

    keys.choose_control("field", "run");
    keys.bind(1);
    for (const SDL_Scancode code :
         {SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L}) {
        keys.handle(make_key_event(code, true));
        keys.handle(make_key_event(code, false));
    }
    expect(write_bindings(kRun) == "pad:left_stick | keys:i,j,k,l",
           "a direction is bound to four keys, one after another");

    keys.choose_control("field", "see");
    keys.bind(1);
    keys.handle(make_mouse_event(SDL_BUTTON_MIDDLE, true));
    keys.handle(make_motion_event(30.0F));
    expect(write_bindings(kSee) == "pad:right_stick | mouse:middle+motion",
           "looking can be bound to the mouse with a button held");

    keys.show_device("gamepad");
    keys.ask(interface::SwapSticks{});
    expect(write_bindings(kRun) == "pad:right_stick | keys:i,j,k,l" &&
               write_bindings(kSee) == "pad:left_stick | mouse:middle+motion",
           "the two sticks can be swapped");
    keys.choose_control("field", "run");
    keys.bind(1);
    keys.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.4F));
    keys.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.9F));
    expect(write_bindings(kRun) == "pad:left_stick | keys:i,j,k,l",
           "a direction can go back to a stick by pushing it");
    keys.reset_controls();
    expect(write_bindings(kSee) == "pad:right_stick | mouse:middle+motion",
           "a reset affects only the device that it names");
    keys.show_device("keyboard");
    keys.reset_controls();
    expect(write_bindings(kSee) == "pad:right_stick | mouse:right+motion" &&
               write_bindings(kRun) == "pad:left_stick | keys:w,a,s,d",
           "the other device is reset by naming it");
}

} // namespace

void check_editor(const std::filesystem::path& file) {
    check_shown_controls();
    settings::load(file, bindings::kBindings);
    check_binding_buttons();
    check_other_devices();
    Editing pad("gamepad", "field", "leap");
    pad.unbind(1);
    expect(files::read(file).value_or("").contains(R"(leap = { "key:space" }, -- default)"),
           "a change is written to the file");
    settings::load(std::nullopt, bindings::kBindings);
}
