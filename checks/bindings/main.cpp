// Checks the bindings: that every name in the file is understood, that the file
// is used, kept and reread, and that devices do what is bound, layer by layer.
// The events are made up, so no device is needed.

#include "bindings/bindings.h"
#include "checks.h"
#include "common/check.h"
#include "files/files.h"

#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using bindings::Kind;
using check::expect;

const bindings::Layer kPlaying("playing", "What is under.");
const bindings::Action kMove(kPlaying, "move", Kind::Direction, {"pad:left_stick", "keys:w,a,s,d"},
                             "go");
const bindings::Action kJump(kPlaying, "jump", Kind::Button, {"pad:south", "key:space"}, "jump");
const bindings::Action kNear(kPlaying, "near", Kind::Button, {"mouse:wheel_up"}, "go nearer");
const bindings::Action kOpen(kPlaying, "open", Kind::Button, {"key:m"}, "open what is over");
const bindings::Layer kOver("over", "What is over.");
const bindings::Action kClose(kOver, "close", Kind::Button, {"key:m"}, "close it");
const bindings::Action kTurn(kOver, "turn", Kind::Direction, {"pad:left_stick"}, "turn it");

const bindings::Layer kCombined("combined", "Taps, holds and what is held along.");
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
           "keys are named as SDL names them, but for the signs with words of their own");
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
        "a gamepad's buttons and triggers are named");
    expect(is_button("mouse:left", bindings::kFirstMouse + SDL_BUTTON_LEFT) &&
               is_button("mouse:x2", bindings::kFirstMouse + SDL_BUTTON_X2) &&
               is_button("mouse:wheel_up", bindings::kWheelUp) &&
               is_button("mouse:wheel_down", bindings::kWheelDown),
           "the mouse's buttons and wheel are named");
    const std::optional<bindings::Binding> four =
        bindings::parse_binding("keys:up,left,down,right");
    expect(four && four->input == decltype(bindings::Binding::input)(bindings::FourButtons{
                                      SDL_SCANCODE_UP,
                                      SDL_SCANCODE_LEFT,
                                      SDL_SCANCODE_DOWN,
                                      SDL_SCANCODE_RIGHT,
                                  }),
           "four keys are a direction");
    const std::optional<bindings::Binding> held =
        bindings::parse_binding("pad:l1+r1+south (hold 0.5)");
    expect(held &&
               held->input ==
                   decltype(held->input)(bindings::get_pad_button(SDL_GAMEPAD_BUTTON_SOUTH)) &&
               held->modifiers.size() == 2 && held->press_kind == bindings::PressKind::Hold &&
               held->hold_seconds == 0.5F,
           "buttons held along, and the way of pressing, are understood");
    expect(bindings::parse_binding("key:left_shift+mouse:left") &&
               bindings::parse_binding("mouse:right+motion"),
           "a button is of the device before it unless it says");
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
        expect(!bindings::parse_binding(wrong), "what is not a name is not taken for one");
    }
}

void check_devices() {
    bindings::Player player;
    player.set_layers({&kPlaying});
    expect(is_only_press(player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true)), kJump) &&
               player.is_held(kJump),
           "a button does what it is bound to, and holds it");
    player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, false));
    expect(player.is_held(kJump), "one let go before a tick is held until the tick has seen it");
    player.finish_tick();
    expect(!player.is_held(kJump), "and no longer");
    player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true));
    player.handle(SDL_Event{.type = SDL_EVENT_GAMEPAD_REMOVED});
    expect(!player.is_held(kJump), "a gamepad taken away holds nothing");

    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_M, true)), kOpen) &&
               player.handle(make_key_event(SDL_SCANCODE_M, true, true)).empty(),
           "a key that repeats is pressed once");

    player.handle(make_key_event(SDL_SCANCODE_W, true));
    player.handle(make_key_event(SDL_SCANCODE_D, true));
    bindings::Push push = player.get_push(kMove);
    expect(push.x > 0.7F && push.x < 0.71F && push.y > 0.7F && push.y < 0.71F,
           "two keys push between their ways, no harder than one");
    player.handle(make_key_event(SDL_SCANCODE_W, false));
    player.handle(make_key_event(SDL_SCANCODE_D, false));
    player.finish_tick();
    player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 0.1F));
    push = player.get_push(kMove);
    expect(push.x == 0.0F && push.y == 0.0F, "a stick near its middle pushes nothing");
    player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTY, -0.5F));
    push = player.get_push(kMove);
    expect(push.y > 0.49F && push.y < 0.51F, "a stick pushed up pushes up, as far as it is pushed");

    std::vector<bindings::Press> presses = player.handle(make_wheel_event(0.25F, 0));
    expect(presses.size() == 1 && presses.front().count == 0 && presses.front().amount == 0.25F,
           "a wheel turned less than a notch says how far, and is not pressed");
    presses = player.handle(make_wheel_event(2.0F, 2));
    expect(presses.size() == 1 && presses.front().count == 2 && presses.front().amount == 2.0F &&
               player.handle(make_wheel_event(-1.0F, -1)).empty(),
           "a wheel is pressed once a notch, each way by itself");
}

void check_layers() {
    bindings::Player player;
    player.set_layers({&kPlaying});
    player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFTX, 1.0F));
    player.handle(make_button_event(SDL_GAMEPAD_BUTTON_SOUTH, true));
    player.handle(make_key_event(SDL_SCANCODE_M, true));
    player.set_layers({&kPlaying, &kOver});
    expect(!player.is_held(kClose), "what opened a layer is not held in it");
    expect(player.is_held(kJump), "what was held under a layer still is");
    expect(player.get_push(kMove).x == 0.0F && player.get_push(kTurn).x == 1.0F,
           "a stick is the higher layer's while it is there");
    player.handle(make_key_event(SDL_SCANCODE_M, false));
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_M, true)), kClose),
           "what is bound in two layers is the higher one's");
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_SPACE, true)), kJump),
           "what the higher has nothing bound to is the lower one's");
    player.set_layers({&kPlaying});
    expect(player.get_push(kMove).x == 1.0F && !player.is_held(kOpen),
           "a stick is the lower one's again when the higher goes, but not a button");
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
           "a button alone does what it is bound to alone");
    let_go(1.1F, kWest);
    expect(press(2.0F, kL1).empty(), "one held along with others waits");
    expect(is_only_press(press(2.1F, kWest), kFirst) && player.is_held(kFirst) &&
               !player.is_held(kHit),
           "a button with another held does what the two are bound to, and not its own");
    let_go(2.2F, kWest);
    press(2.3F, kR1);
    expect(is_only_press(press(2.4F, kWest), kBoth),
           "of what is bound, that with the most held is done");
    let_go(2.5F, kL1);
    expect(player.is_held(kBoth), "and is held until its own button is let go");
    let_go(2.5F, kWest);
    let_go(2.5F, kR1);
    player.finish_tick();
    expect(!player.is_held(kGuard), "what was held along with something does nothing of its own");
    press(3.0F, kL1);
    expect(is_only_press(let_go(3.1F, kL1), kGuard) && player.is_held(kGuard),
           "and does if nothing came of it, held until a tick has seen it");
    player.finish_tick();
    expect(!player.is_held(kGuard), "and no longer");

    expect(press(4.0F, SDL_GAMEPAD_BUTTON_BACK).empty() &&
               is_only_press(let_go(4.9F, SDL_GAMEPAD_BUTTON_BACK), kBack),
           "a button that can be held long does what it is bound to when it is let go before");
    press(5.0F, SDL_GAMEPAD_BUTTON_BACK);
    expect(player.update_holds(5'900'000'000).empty() &&
               is_only_press(player.update_holds(6'000'000'000), kLeave) &&
               player.is_held(kLeave) && player.update_holds(6'100'000'000).empty(),
           "held for long enough it is done once, and held");
    expect(let_go(6.5F, SDL_GAMEPAD_BUTTON_BACK).empty(), "and not what a press is bound to");
    press(7.0F, SDL_GAMEPAD_BUTTON_BACK);
    expect(is_only_press(let_go(8.5F, SDL_GAMEPAD_BUTTON_BACK), kLeave),
           "held for long enough with nobody asking until it is let go, it is still done");

    expect(!player.should_capture_mouse(), "the mouse is free with nothing held");
    player.handle(set_time(9.0F, make_motion_event(50.0F, 0.0F)));
    player.handle(set_time(9.0F, make_right_button_event(true)));
    expect(player.should_capture_mouse(), "and held with its button");
    player.handle(set_time(9.1F, make_motion_event(2.0F, 1.0F)));
    expect(is_only_press(player.handle(set_time(9.2F, make_right_button_event(false))), kSwing),
           "a tap may shake the mouse a little");
    const bindings::MouseMovement shaken = player.take_mouse_movement(kLook);
    expect(shaken.x == 2.0F && shaken.y == 1.0F && player.take_mouse_movement(kLook).x == 0.0F,
           "the mouse moves only what it is held for, and says how far once");
    player.handle(set_time(10.0F, make_right_button_event(true)));
    player.handle(set_time(10.1F, make_motion_event(20.0F, 0.0F)));
    expect(player.handle(set_time(10.2F, make_right_button_event(false))).empty(),
           "a drag is not a tap");
    player.handle(set_time(11.0F, make_right_button_event(true)));
    expect(player.handle(set_time(11.4F, make_right_button_event(false))).empty(),
           "nor is a long press");

    player.handle(set_time(12.0F, make_axis_event(SDL_GAMEPAD_AXIS_RIGHTX, 1.0F)));
    expect(player.get_push(kLook).x == 1.0F && player.get_push(kAim).x == 0.0F,
           "a stick alone pushes what it is bound to alone");
    press(12.1F, kL1);
    expect(player.get_push(kLook).x == 0.0F && player.get_push(kAim).x == 1.0F,
           "and with a button held, what the two are bound to");
    player.handle(set_time(12.2F, make_axis_event(SDL_GAMEPAD_AXIS_RIGHTX, 0.9F)));
    expect(let_go(12.3F, kL1).empty(), "which uses the button");
}

std::string read_file(const std::filesystem::path& path) {
    return files::read(path).value_or("");
}

bool has_text(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

void check_file(const std::filesystem::path& file) {
    settings::load(file, bindings::kBindings);
    expect(has_text(read_file(file), R"(        -- jump = { "pad:south", "key:space" },)"),
           "a missing file is written, everything commented out as it is bound");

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
           "what the file binds is kept, and what is no action goes");
    expect(has_text(kept, R"(move = { "pad:left_stick", "key:w" }, -- default)") &&
               has_text(kept, "not used, not a list of directions") &&
               kMove.get_bindings().size() == 2 &&
               std::holds_alternative<bindings::FourButtons>(kMove.get_bindings().at(1).input),
           "a direction bound to a button is said to be wrong, and stays as it was");

    bindings::Player player;
    player.set_layers({&kPlaying});
    expect(player.handle(make_key_event(SDL_SCANCODE_SPACE, true)).empty() &&
               player.handle(make_key_event(SDL_SCANCODE_M, true)).empty() &&
               is_only_press(player.handle(make_key_event(SDL_SCANCODE_J, true)), kJump) &&
               is_only_press(player.handle(make_key_event(SDL_SCANCODE_N, true)), kNear),
           "what the file binds is what does it, and nothing else");
    expect(
        is_only_press(player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.6F)), kJump) &&
            player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.45F)).empty() &&
            player.handle(make_axis_event(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.6F)).empty(),
        "a trigger is pressed once it is past half way, and once until it is let go");

    expect(files::write(file, "return { playing = { jump = { \"key:k\" } } }\n"),
           "a file is written");
    settings::reload(bindings::kBindings);
    expect(is_only_press(player.handle(make_key_event(SDL_SCANCODE_K, true)), kJump) &&
               is_only_press(player.handle(make_key_event(SDL_SCANCODE_M, true)), kOpen),
           "a change to the file is followed");
}

int run() {
    // The refused bindings are reported on stderr, which is expected here.
    if (std::freopen("/dev/null", "w", stderr) == nullptr) {
        std::printf("ersatsz-bindingscheck: what the file's reader reports is shown\n");
    }
    check_names();
    check_devices();
    check_layers();
    check_combined_bindings();
    const check::Folder folder("bindingscheck");
    check_file(folder / "bindings.luau");
    check_editor(folder / "edited.luau");
    return check::print_summary("ersatsz-bindingscheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
