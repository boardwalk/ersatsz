// Checks the editor of the bindings: what it shows of them, what it makes of
// what is pressed for it, and what it changes.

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

SDL_Event key(SDL_Scancode code, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = code;
    event.key.down = down;
    return event;
}

SDL_Event button(SDL_GamepadButton which, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    event.gbutton.button = static_cast<Uint8>(which);
    event.gbutton.down = down;
    return event;
}

SDL_Event axis(SDL_GamepadAxis which, float to) {
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.axis = static_cast<Uint8>(which);
    event.gaxis.value = static_cast<Sint16>(to * 32767.0F);
    return event;
}

SDL_Event mouse(Uint8 which, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = which;
    event.button.down = down;
    return event;
}

SDL_Event motion(float right) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.xrel = right;
    return event;
}

// An editor with one of the actions being edited.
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
    bool hear(const SDL_Event& event) {
        return editor_.handle(event);
    }
    void wait(Uint64 now) {
        editor_.update(now);
    }
    [[nodiscard]] interface::Controls told() const {
        return editor_.describe_controls(0).value_or(interface::Controls{});
    }
    [[nodiscard]] interface::EditedControl edited() const {
        return told().editing.value_or(interface::EditedControl{});
    }

private:
    bindings::Editor editor_;
};

std::string texts_of(const bindings::Action& action) {
    std::string all;
    for (const bindings::Binding& binding : action.get_bindings()) {
        all += (all.empty() ? "" : " | ") + bindings::write_binding(binding);
    }
    return all;
}

void checks_labels() {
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

void checks_shown() {
    Editing pad("gamepad", "field", "leap");
    const interface::Controls told = pad.told();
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
        !any && !pad.told().groups.at(0).controls.at(5).shared,
        "a press and a hold, or a layer and one over it sometimes, do not get in each other's way");
}

void checks_buttons() {
    Editing pad("gamepad", "field", "leap");
    pad.ask(interface::Bind{.which = 1});
    expect(!pad.edited().asked.empty() && pad.edited().left == 5, "what to press is asked for");
    expect(!pad.hear(button(SDL_GAMEPAD_BUTTON_SOUTH, false)),
           "what was held before is not taken when it is let go");
    expect(pad.hear(button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true)) &&
               pad.hear(button(SDL_GAMEPAD_BUTTON_WEST, true)) && !pad.edited().asked.empty() &&
               pad.hear(button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false)),
           "what is pressed is the editor's");
    expect(texts_of(kLeap) == "pad:l1+west | key:space" && pad.edited().asked.empty() &&
               pad.edited().changed,
           "and is bound in place of what was, on that device only, once let go");
    pad.ask(interface::Bind{.which = 0});
    pad.hear(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8F));
    pad.hear(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.1F));
    expect(texts_of(kLeap) == "pad:l1+west | key:space | pad:r2", "or as one more");
    pad.ask(interface::SetWay{.which = 2, .way = "hold"});
    expect(texts_of(kLeap) == "pad:l1+west | key:space | pad:r2 (hold)" &&
               pad.edited().bound.at(1).way == "hold",
           "it can be made to be held");
    pad.ask(interface::Unbind{.which = 1});
    expect(texts_of(kLeap) == "key:space | pad:r2 (hold)", "one can be taken away");
    pad.ask(interface::ResetControl{});
    expect(texts_of(kLeap) == "pad:south | key:space" && !pad.edited().changed,
           "and all put back as it was");

    pad.ask(interface::Bind{.which = 1});
    pad.hear(button(SDL_GAMEPAD_BUTTON_START, true));
    pad.hear(button(SDL_GAMEPAD_BUTTON_START, false));
    expect(pad.edited().bound.at(0).shared == "Options", "what is done by the same button is said");
    pad.ask(interface::ResetControl{});

    pad.ask(interface::EditControl{.layer = "field", .name = "quit"});
    pad.ask(interface::Bind{.which = 1});
    pad.hear(button(SDL_GAMEPAD_BUTTON_NORTH, true));
    pad.hear(button(SDL_GAMEPAD_BUTTON_NORTH, false));
    expect(texts_of(kQuit) == "pad:north (hold 1)", "what is held still is, on another button");
    pad.ask(interface::ResetControl{});

    pad.ask(interface::EditControl{.layer = "always", .name = "options"});
    pad.ask(interface::Unbind{.which = 1});
    expect(texts_of(kOptions) == "pad:start" && pad.edited().bound.at(0).needed,
           "the last way in from a gamepad cannot be taken away");
}

void checks_others() {
    Editing keys("keyboard", "field", "leap");
    keys.ask(interface::Bind{.which = 1});
    expect(!keys.hear(key(SDL_SCANCODE_ESCAPE, true)) && keys.hear(key(SDL_SCANCODE_F1, true)) &&
               !keys.hear(button(SDL_GAMEPAD_BUTTON_SOUTH, true)) && !keys.hear(motion(50.0F)),
           "Escape, another device and the mouse moving are not the editor's, and F1 is nobody's");
    keys.wait(5 * kSecond);
    expect(!keys.edited().asked.empty(), "it waits");
    keys.wait((5 * kSecond) + 1);
    expect(keys.edited().asked.empty() && texts_of(kLeap) == "pad:south | key:space",
           "but not for ever, and nothing is changed");

    keys.ask(interface::EditControl{.layer = "field", .name = "run"});
    keys.ask(interface::Bind{.which = 1});
    for (const SDL_Scancode code :
         {SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L}) {
        keys.hear(key(code, true));
        keys.hear(key(code, false));
    }
    expect(texts_of(kRun) == "pad:left_stick | keys:i,j,k,l",
           "a direction is four keys, one after another");

    keys.ask(interface::EditControl{.layer = "field", .name = "see"});
    keys.ask(interface::Bind{.which = 1});
    keys.hear(mouse(SDL_BUTTON_MIDDLE, true));
    keys.hear(motion(30.0F));
    expect(texts_of(kSee) == "pad:right_stick | mouse:middle+motion",
           "looking can be the mouse, with something held");

    keys.ask(interface::ControlsDevice{.device = "gamepad"});
    keys.ask(interface::SwapSticks{});
    expect(texts_of(kRun) == "pad:right_stick | keys:i,j,k,l" &&
               texts_of(kSee) == "pad:left_stick | mouse:middle+motion",
           "the sticks can be swapped");
    keys.ask(interface::EditControl{.layer = "field", .name = "run"});
    keys.ask(interface::Bind{.which = 1});
    keys.hear(axis(SDL_GAMEPAD_AXIS_LEFTX, 0.4F));
    keys.hear(axis(SDL_GAMEPAD_AXIS_LEFTX, 0.9F));
    expect(texts_of(kRun) == "pad:left_stick | keys:i,j,k,l", "or one of them pushed for");
    keys.ask(interface::ResetControls{});
    expect(texts_of(kSee) == "pad:right_stick | mouse:middle+motion",
           "everything is put back on the device shown, and not on the other");
    keys.ask(interface::ControlsDevice{.device = "keyboard"});
    keys.ask(interface::ResetControls{});
    expect(texts_of(kSee) == "pad:right_stick | mouse:right+motion" &&
               texts_of(kRun) == "pad:left_stick | keys:w,a,s,d",
           "and then on that");
}

} // namespace

void checks_editor(const std::filesystem::path& file) {
    checks_labels();
    checks_shown();
    settings::load(file, bindings::kBindings);
    checks_buttons();
    checks_others();
    Editing pad("gamepad", "field", "leap");
    pad.ask(interface::Unbind{.which = 1});
    expect(files::read(file).value_or("").find(R"(leap = { "key:space" }, -- default)") !=
               std::string::npos,
           "a change is written to the file");
    settings::load(std::nullopt, bindings::kBindings);
}
