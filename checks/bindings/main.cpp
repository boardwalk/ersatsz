// Checks the bindings: that every name in the file is understood, that the file
// is used, kept and reread, and that devices do what is bound, layer by layer.
// The events are made up, so no device is needed.

#include "bindings/bindings.h"
#include "bindings/event_time.h"
#include "checks.h"
#include "common/check.h"
#include "files/files.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <print>
#include <string>
#include <variant>
#include <vector>

namespace {

using bindings::Kind;
using check::expect;

const bindings::Layer kPlaying("playing", "The lower layer.");
const bindings::Action kMove(kPlaying, "move", Kind::Direction, {"pad:left_stick", "keys:w,a,s,d"},
                             "go");
const bindings::Action kJump(kPlaying, "jump", Kind::Button, {"pad:south", "key:space"}, "jump");
const bindings::Action kNear(kPlaying, "near", Kind::Button, {"mouse:wheel_up"}, "go nearer");
const bindings::Action kOpen(kPlaying, "open", Kind::Button, {"key:m"}, "open the upper layer");
const bindings::Layer kOver("over", "The upper layer.");
const bindings::Action kClose(kOver, "close", Kind::Button, {"key:m"}, "close it");
const bindings::Action kTurn(kOver, "turn", Kind::Direction, {"pad:left_stick"}, "turn it");

const bindings::Layer kCombined("combined", "Taps, holds and combinations.");
const bindings::Action kHit(kCombined, "hit", Kind::Button, {"pad:west"}, "hit");
const bindings::Action kFirst(kCombined, "first", Kind::Button, {"pad:l1+west"}, "use the first");
const bindings::Action kBoth(kCombined, "both", Kind::Button, {"pad:l1+r1+west"}, "use both");
const bindings::Action kGuard(kCombined, "guard", Kind::Button, {"pad:l1"}, "guard");
const bindings::Action kBack(kCombined, "back", Kind::Button, {"pad:back"}, "go back");
const bindings::Action kLeave(kCombined, "leave", Kind::Button, {"pad:back (hold 1)"}, "leave");
const bindings::Action kLook(kCombined, "look", Kind::Look,
                             {"pad:right_stick", "mouse:right+motion"}, "look");
const bindings::Action kAim(kCombined, "aim", Kind::Look, {"pad:l1+right_stick"}, "aim");
const bindings::Action kSwing(kCombined, "swing", Kind::Button, {"mouse:right (tap)"}, "swing");

// Gives an event a time, in seconds after the start.
SDL_Event set_time(float seconds, SDL_Event event) {
    event.common.timestamp = static_cast<Uint64>(static_cast<double>(seconds) * 1.0e9);
    return event;
}

timing::Time make_time(float seconds) {
    return bindings::get_event_time(set_time(seconds, {}));
}

SDL_Event make_right_button_event(bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_RIGHT;
    event.button.down = down;
    return event;
}

SDL_Event make_motion_event(float right, float down) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.xrel = right;
    event.motion.yrel = down;
    return event;
}

SDL_Event make_key_event(SDL_Scancode code, bool down, bool repeat = false) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = code;
    event.key.down = down;
    event.key.repeat = repeat;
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

SDL_Event make_wheel_event(float notches, int whole) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.y = notches;
    event.wheel.integer_y = whole;
    return event;
}

bool is_only_press(const std::vector<bindings::Press>& presses, const bindings::Action& action) {
    return presses.size() == 1 && presses.front().action == &action && presses.front().count == 1;
}

void check_names() {
    const auto is_button = [](const char* text, bindings::Button button) {
        return bindings::parse_binding(text) == bindings::Binding{.input = button, .modifiers = {}};
    };
    expect(is_button("key:space", SDL_SCANCODE_SPACE) &&
               is_button("key:left_shift", SDL_SCANCODE_LSHIFT) &&
               is_button("key:comma", SDL_SCANCODE_COMMA) &&
               is_button("key:keypad_plus", SDL_SCANCODE_KP_PLUS) &&
               is_button("key:f12", SDL_SCANCODE_F12),
           "keys have SDL's names, except for signs that have names of their own");
    // SDL renames these on some systems once a window is open.
    expect(is_button("key:left_alt", SDL_SCANCODE_LALT) &&
               is_button("key:right_gui", SDL_SCANCODE_RGUI) &&
               is_button("key:application", SDL_SCANCODE_APPLICATION),
           "keys that SDL renames keep their names");
    expect(
        is_button("pad:south", bindings::get_pad_button(SDL_GAMEPAD_BUTTON_SOUTH)) &&
            is_button("pad:l3", bindings::get_pad_button(SDL_GAMEPAD_BUTTON_LEFT_STICK)) &&
            is_button("pad:r1", bindings::get_pad_button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) &&
            is_button("pad:dpad_right", bindings::get_pad_button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) &&
            is_button("pad:left_paddle1",
                      bindings::get_pad_button(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1)) &&
            is_button("pad:touchpad", bindings::get_pad_button(SDL_GAMEPAD_BUTTON_TOUCHPAD)) &&
            is_button("pad:misc6", bindings::get_pad_button(SDL_GAMEPAD_BUTTON_MISC6)) &&
            is_button("pad:l2", bindings::kFirstTrigger) &&
            is_button("pad:r2", bindings::kFirstTrigger + 1),
        "gamepad buttons and triggers have names");
    expect(is_button("mouse:left", bindings::kFirstMouse + SDL_BUTTON_LEFT) &&
               is_button("mouse:x2", bindings::kFirstMouse + SDL_BUTTON_X2) &&
               is_button("mouse:wheel_up", bindings::kWheelUp) &&
               is_button("mouse:wheel_down", bindings::kWheelDown),
           "mouse buttons and the wheel have names");
    const std::optional<bindings::Binding> four =
        bindings::parse_binding("keys:up,left,down,right");
    expect(four && four->input == decltype(bindings::Binding::input)(bindings::FourButtons{
                                      SDL_SCANCODE_UP,
                                      SDL_SCANCODE_LEFT,
                                      SDL_SCANCODE_DOWN,
                                      SDL_SCANCODE_RIGHT,
                                  }),
           "four keys make a direction");
    const std::optional<bindings::Binding> held =
        bindings::parse_binding("pad:l1+r1+south (hold 0.5)");
    expect(held &&
               held->input ==
                   decltype(held->input)(bindings::get_pad_button(SDL_GAMEPAD_BUTTON_SOUTH)) &&
               held->modifiers.size() == 2 && held->press_kind == bindings::PressKind::Hold &&
               held->hold_seconds == 0.5F,
           "combinations and ways of pressing are read");
    expect(bindings::parse_binding("key:left_shift+mouse:left") &&
               bindings::parse_binding("mouse:right+motion"),
           "a button without a device belongs to the device named before it");
    for (const char* wrong : {
             "",
             "key:",
             "key:nothing",
             "pad:l4",
             "space",
             "keys:w,a,s",
             "keys:w,a,s,d,e",
             "mouse:wheel",
             "mouse:motion",
             "pad:l1+",
             "pad:l1+l1",
             "pad:left_stick+south",
             "mouse:wheel_up+left",
             "mouse:wheel_up (hold)",
             "pad:left_stick (tap)",
             "pad:south (hold 9)",
             "pad:south (hold x)",
             "pad:south (press)",
             "pad:south)",
             "key:Space",
         }) {
        expect(!bindings::parse_binding(wrong), "an unknown name is refused");
    }
}

void check_devices() {
    bindings::Player player;
    player.set_layers({&kPlaying});
    expect(is_only_press(player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true)), kJump) &&
               player.is_held(kJump),
           "a button triggers its action and holds it");
    player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, false));
    expect(player.is_held(kJump),
           "an action released before a tick stays held until the tick has read it");
    player.finish_tick();
    expect(!player.is_held(kJump), "a released action is not held after the tick has read it");
    player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true));
    player.handle(SDL_Event{.type = SDL_EVENT_GAMEPAD_REMOVED});
    expect(!player.is_held(kJump), "disconnecting a gamepad releases everything held on it");

    expect(bindings::get_device(SDL_Event{.type = SDL_EVENT_TEXT_INPUT}) == bindings::kKeyboard,
           "typed text comes from the keyboard");
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_M, true)), kOpen) &&
               player.handle(make_key_event(SDL_SCANCODE_M, true, true)).empty(),
           "a repeating key counts as one press");

    player.handle(make_key_event(SDL_SCANCODE_W, true));
    player.handle(make_key_event(SDL_SCANCODE_D, true));
    bindings::Push push = player.get_push(kMove);
    expect(push.x > 0.7F && push.x < 0.71F && push.y > 0.7F && push.y < 0.71F,
           "two keys push diagonally, no harder than one key does");
    player.handle(make_key_event(SDL_SCANCODE_W, false));
    player.handle(make_key_event(SDL_SCANCODE_D, false));
    player.finish_tick();
    player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.1F));
    push = player.get_push(kMove);
    expect(push.x == 0.0F && push.y == 0.0F, "a stick near its centre does not push");
    player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTY, -0.5F));
    push = player.get_push(kMove);
    expect(push.y > 0.49F && push.y < 0.51F, "a stick pushed up pushes up, as far as it is pushed");

    std::vector<bindings::Press> presses = player.handle(make_wheel_event(0.25F, 0));
    expect(presses.size() == 1 && presses.front().count == 0 && presses.front().amount == 0.25F,
           "a wheel turned less than a notch reports how far, and is not a press");
    presses = player.handle(make_wheel_event(2.0F, 2));
    expect(presses.size() == 1 && presses.front().count == 2 && presses.front().amount == 2.0F &&
               player.handle(make_wheel_event(-1.0F, -1)).empty(),
           "a wheel is a press for each notch, and each direction is separate");
    expect(player.is_held(kNear), "a notch of the wheel holds its action until the next tick");
    player.finish_tick();
    expect(!player.is_held(kNear), "a notch of the wheel is over after the tick");
}

// A player who is alone gets the events of every gamepad.
void check_two_gamepads() {
    bindings::Player player;
    player.set_layers({&kPlaying});
    const auto send = [&](SDL_Event event, SDL_JoystickID pad) {
        event.gdevice.which = pad;
        player.handle(event);
    };
    send(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 1.0F), 1);
    send(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true), 1);
    send(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.004F), 2);
    expect(player.get_push(kMove).x > 0.99F, "a gamepad that trembles does not stop another");
    send(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, false), 2);
    send(SDL_Event{.type = SDL_EVENT_GAMEPAD_REMOVED}, 2);
    player.finish_tick();
    expect(player.is_held(kJump) && player.get_push(kMove).x > 0.99F,
           "a gamepad that goes away takes nothing from another");
    send(SDL_Event{.type = SDL_EVENT_GAMEPAD_REMOVED}, 1);
    expect(!player.is_held(kJump) && player.get_push(kMove).x == 0.0F,
           "a gamepad that goes away lets go of its own buttons and sticks");
}

void check_layers() {
    bindings::Player player;
    player.set_layers({&kPlaying});
    player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 1.0F));
    player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true));
    player.handle(make_key_event(SDL_SCANCODE_M, true));
    player.set_layers({&kPlaying, &kOver});
    expect(!player.is_held(kClose), "the button that opened a layer is not held in that layer");
    expect(player.is_held(kJump), "a button held before a layer opened stays held");
    expect(player.get_push(kMove).x == 0.0F && player.get_push(kTurn).x == 1.0F,
           "the upper layer gets the stick while it is open");
    player.handle(make_key_event(SDL_SCANCODE_M, false));
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_M, true)), kClose),
           "the upper layer wins when both layers bind a button");
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_SPACE, true)), kJump),
           "the lower layer gets what the upper one does not bind");
    player.set_layers({&kPlaying});
    expect(player.get_push(kMove).x == 1.0F && !player.is_held(kOpen),
           "closing the upper layer gives the lower one the stick, but not a held button");
}

void check_combined_bindings() {
    constexpr SDL_GamepadButton kWest = SDL_GAMEPAD_BUTTON_WEST;
    constexpr SDL_GamepadButton kL1 = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    constexpr SDL_GamepadButton kR1 = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    bindings::Player player;
    player.set_layers({&kCombined});
    const auto press = [&](float when, SDL_GamepadButton which) {
        return player.handle(set_time(when, make_button_event(which, true)));
    };
    const auto let_go = [&](float when, SDL_GamepadButton which) {
        return player.handle(set_time(when, make_button_event(which, false)));
    };
    expect(is_only_press(press(1.0F, kWest), kHit),
           "a button pressed alone triggers its own action");
    let_go(1.1F, kWest);
    expect(press(2.0F, kL1).empty(), "a button that is part of a combination waits");
    expect(is_only_press(press(2.1F, kWest), kFirst) && player.is_held(kFirst) &&
               !player.is_held(kHit),
           "a combination triggers its action, and not the actions of its buttons");
    let_go(2.2F, kWest);
    press(2.3F, kR1);
    expect(is_only_press(press(2.4F, kWest), kBoth), "the combination with the most buttons wins");
    let_go(2.5F, kL1);
    expect(player.is_held(kBoth),
           "a combination is held until the button that completed it is released");
    let_go(2.5F, kWest);
    let_go(2.5F, kR1);
    player.finish_tick();
    expect(!player.is_held(kGuard),
           "a button used in a combination does not trigger its own action");
    press(3.0F, kL1);
    expect(is_only_press(let_go(3.1F, kL1), kGuard) && player.is_held(kGuard),
           "an unused combination button triggers its own action on release, held until a tick has "
           "read it");
    player.finish_tick();
    expect(!player.is_held(kGuard), "that action is not held after the tick has read it");

    expect(press(4.0F, SDL_GAMEPAD_BUTTON_BACK).empty() &&
               is_only_press(let_go(4.9F, SDL_GAMEPAD_BUTTON_BACK), kBack),
           "a button that also has a hold triggers its press action when released early");
    press(5.0F, SDL_GAMEPAD_BUTTON_BACK);
    expect(player.update_holds(make_time(5.9F)).empty() &&
               is_only_press(player.update_holds(make_time(6.0F)), kLeave) &&
               player.is_held(kLeave) && player.update_holds(make_time(6.1F)).empty(),
           "a long hold triggers once, and stays held");
    expect(let_go(6.5F, SDL_GAMEPAD_BUTTON_BACK).empty(),
           "releasing a long hold does not trigger the press action");
    press(7.0F, SDL_GAMEPAD_BUTTON_BACK);
    expect(is_only_press(let_go(8.5F, SDL_GAMEPAD_BUTTON_BACK), kLeave),
           "a long hold that is only noticed at its release still triggers");

    SDL_Event event = set_time(3.0F, {});
    bindings::convert_event_time(event, std::chrono::seconds(-2));
    expect(bindings::get_event_time(event) == make_time(1.0F),
           "an event's time is converted to our clock");

    expect(!player.should_capture_mouse(), "the mouse is not captured when nothing is held");
    player.handle(set_time(9.0F, make_motion_event(50.0F, 0.0F)));
    player.handle(set_time(9.0F, make_right_button_event(true)));
    expect(player.should_capture_mouse(), "the mouse is captured while its button is held");
    player.handle(set_time(9.1F, make_motion_event(2.0F, 1.0F)));
    expect(is_only_press(player.handle(set_time(9.2F, make_right_button_event(false))), kSwing),
           "a tap allows the mouse to move a little");
    const bindings::MouseMovement shaken = player.take_mouse_movement(kLook);
    expect(shaken.x == 2.0F && shaken.y == 1.0F && player.take_mouse_movement(kLook).x == 0.0F,
           "the mouse moves only the action whose button is held, and reports each movement once");
    player.handle(set_time(10.0F, make_right_button_event(true)));
    player.handle(set_time(10.1F, make_motion_event(20.0F, 0.0F)));
    expect(player.handle(set_time(10.2F, make_right_button_event(false))).empty(),
           "a drag is not a tap");
    player.handle(set_time(11.0F, make_right_button_event(true)));
    expect(player.handle(set_time(11.4F, make_right_button_event(false))).empty(),
           "a long press is not a tap");

    player.handle(set_time(12.0F, make_axis_event(SDL_GAMEPAD_AXIS_RIGHTX, 1.0F)));
    expect(player.get_push(kLook).x == 1.0F && player.get_push(kAim).x == 0.0F,
           "a stick pushed alone moves what it is bound to alone");
    press(12.1F, kL1);
    expect(player.get_push(kLook).x == 0.0F && player.get_push(kAim).x == 1.0F,
           "a stick pushed with a button held moves what that combination is bound to");
    player.handle(set_time(12.2F, make_axis_event(SDL_GAMEPAD_AXIS_RIGHTX, 0.9F)));
    expect(let_go(12.3F, kL1).empty(), "pushing a stick uses up the button held with it");
}

std::string read_file(const std::filesystem::path& path) {
    return files::read(path).value_or("");
}

bool has_text(const std::string& text, const char* part) {
    return text.contains(part);
}

void check_file(const std::filesystem::path& file) {
    settings::load(file, bindings::kBindings);
    expect(has_text(read_file(file), R"(        -- jump = { "pad:south", "key:space" },)"),
           "a missing file is written, with every binding commented out");

    expect(files::write(file, "return { playing = {\n"
                              "    jump = { \"pad:l2\", \"key:j\" },\n"
                              "    open = {},\n"
                              "    near = \"key:n\",\n"
                              "    move = { \"pad:left_stick\", \"key:w\" },\n"
                              "    fly = { \"key:f\" },\n"
                              "} }\n"),
           "a file is written");
    settings::load(file, bindings::kBindings);
    const std::string kept = read_file(file);
    expect(has_text(kept, R"(jump = { "pad:l2", "key:j" }, -- default { "pad:south")") &&
               has_text(kept, "        open = {}, -- default") && !has_text(kept, "fly"),
           "a rewrite keeps the file's bindings and removes unknown actions");
    expect(has_text(kept, R"(move = { "pad:left_stick", "key:w" }, -- default)") &&
               has_text(kept, "ignored: must be a list of directions") &&
               kMove.get_bindings().size() == 2 &&
               std::holds_alternative<bindings::FourButtons>(kMove.get_bindings().at(1).input),
           "a direction bound to a button is marked as wrong, and keeps its default");

    bindings::Player player;
    player.set_layers({&kPlaying});
    expect(player.handle(make_key_event(SDL_SCANCODE_SPACE, true)).empty() &&
               player.handle(make_key_event(SDL_SCANCODE_M, true)).empty() &&
               is_only_press(player.handle(make_key_event(SDL_SCANCODE_J, true)), kJump) &&
               is_only_press(player.handle(make_key_event(SDL_SCANCODE_N, true)), kNear),
           "the bindings in the file replace the defaults");
    expect(
        is_only_press(player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.6F)), kJump) &&
            player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.45F)).empty() &&
            player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.6F)).empty(),
        "a trigger is pressed once when it passes halfway, until it is released");

    expect(files::write(file, "return { playing = { jump = { \"key:k\" } } }\n"),
           "a file is written");
    settings::reload(bindings::kBindings);
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_K, true)), kJump) &&
               is_only_press(player.handle(make_key_event(SDL_SCANCODE_M, true)), kOpen),
           "a change to the file takes effect");
}

int run() {
    // The refused bindings are reported on stderr, which is expected here.
    if (std::freopen("/dev/null", "w", stderr) == nullptr) {
        std::println("ersatsz-bindingscheck: the errors about the file above are expected");
    }
    check_names();
    check_devices();
    check_two_gamepads();
    check_layers();
    check_combined_bindings();
    check_menu_pad();
    const check::Folder folder("bindingscheck");
    check_file(folder / "bindings.luau");
    check_editor(folder / "edited.luau");
    return check::print_summary("ersatsz-bindingscheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
