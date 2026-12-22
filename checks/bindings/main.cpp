// Checks the bindings: that everything the file can name is understood and
// nothing else is; that what the file binds is used, kept and followed; and
// that a player's devices do what is bound, layer over layer. No device is
// needed: the events are made up. Works in a folder of its own under the
// system's temporary folder, and takes it away after.
//
//     ersatsz-bindingscheck

#include "bindings/bindings.h"
#include "common/check.h"
#include "files/files.h"

#include <cstdio>
#include <filesystem>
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

SDL_Event key(SDL_Scancode code, bool down, bool repeat = false) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = code;
    event.key.down = down;
    event.key.repeat = repeat;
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

SDL_Event wheel(float notches, int whole) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.y = notches;
    event.wheel.integer_y = whole;
    return event;
}

bool only(const std::vector<bindings::Press>& presses, const bindings::Action& action) {
    return presses.size() == 1 && presses.front().action == &action && presses.front().times == 1;
}

void checks_names() {
    const auto is_button = [](const char* text, bindings::Button button) {
        return bindings::binding_of(text) == bindings::Binding(button);
    };
    expect(is_button("key:space", SDL_SCANCODE_SPACE) &&
               is_button("key:left_shift", SDL_SCANCODE_LSHIFT) &&
               is_button("key:comma", SDL_SCANCODE_COMMA) &&
               is_button("key:keypad_plus", SDL_SCANCODE_KP_PLUS) &&
               is_button("key:f12", SDL_SCANCODE_F12),
           "keys are named as SDL names them, but for the signs with words of their own");
    expect(is_button("pad:south", bindings::pad(SDL_GAMEPAD_BUTTON_SOUTH)) &&
               is_button("pad:l3", bindings::pad(SDL_GAMEPAD_BUTTON_LEFT_STICK)) &&
               is_button("pad:r1", bindings::pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) &&
               is_button("pad:dpad_right", bindings::pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) &&
               is_button("pad:left_paddle1", bindings::pad(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1)) &&
               is_button("pad:touchpad", bindings::pad(SDL_GAMEPAD_BUTTON_TOUCHPAD)) &&
               is_button("pad:misc6", bindings::pad(SDL_GAMEPAD_BUTTON_MISC6)) &&
               is_button("pad:l2", bindings::kFirstTrigger) &&
               is_button("pad:r2", bindings::kFirstTrigger + 1),
           "a gamepad's buttons and triggers are named");
    expect(is_button("mouse:left", bindings::kFirstMouse + SDL_BUTTON_LEFT) &&
               is_button("mouse:x2", bindings::kFirstMouse + SDL_BUTTON_X2) &&
               is_button("mouse:wheel_up", bindings::kWheelUp) &&
               is_button("mouse:wheel_down", bindings::kWheelDown),
           "the mouse's buttons and wheel are named");
    expect(bindings::binding_of("keys:up,left,down,right") == bindings::Binding(bindings::Four{
                                                                  SDL_SCANCODE_UP,
                                                                  SDL_SCANCODE_LEFT,
                                                                  SDL_SCANCODE_DOWN,
                                                                  SDL_SCANCODE_RIGHT,
                                                              }),
           "four keys are a direction");
    for (const char* wrong : {
             "",
             "key:",
             "key:nothing",
             "pad:l4",
             "space",
             "keys:w,a,s",
             "keys:w,a,s,d,e",
             "mouse:wheel",
             "key:Space",
         }) {
        expect(!bindings::binding_of(wrong), "what is not a name is not taken for one");
    }
}

void checks_devices() {
    bindings::Player player;
    player.play({&kPlaying});
    expect(only(player.handle(button(SDL_GAMEPAD_BUTTON_SOUTH, true)), kJump) && player.held(kJump),
           "a button does what it is bound to, and holds it");
    player.handle(button(SDL_GAMEPAD_BUTTON_SOUTH, false));
    expect(player.held(kJump), "one let go before a tick is held until the tick has seen it");
    player.ticked();
    expect(!player.held(kJump), "and no longer");
    player.handle(button(SDL_GAMEPAD_BUTTON_SOUTH, true));
    player.handle(SDL_Event{.type = SDL_EVENT_GAMEPAD_REMOVED});
    expect(!player.held(kJump), "a gamepad taken away holds nothing");

    expect(only(player.handle(key(SDL_SCANCODE_M, true)), kOpen) &&
               player.handle(key(SDL_SCANCODE_M, true, true)).empty(),
           "a key that repeats is pressed once");

    player.handle(key(SDL_SCANCODE_W, true));
    player.handle(key(SDL_SCANCODE_D, true));
    bindings::Push push = player.pushed(kMove);
    expect(push.x > 0.7F && push.x < 0.71F && push.y > 0.7F && push.y < 0.71F,
           "two keys push between their ways, no harder than one");
    player.handle(key(SDL_SCANCODE_W, false));
    player.handle(key(SDL_SCANCODE_D, false));
    player.ticked();
    player.handle(axis(SDL_GAMEPAD_AXIS_LEFTX, 0.1F));
    push = player.pushed(kMove);
    expect(push.x == 0.0F && push.y == 0.0F, "a stick near its middle pushes nothing");
    player.handle(axis(SDL_GAMEPAD_AXIS_LEFTY, -0.5F));
    push = player.pushed(kMove);
    expect(push.y > 0.49F && push.y < 0.51F, "a stick pushed up pushes up, as far as it is pushed");

    std::vector<bindings::Press> presses = player.handle(wheel(0.25F, 0));
    expect(presses.size() == 1 && presses.front().times == 0 && presses.front().far == 0.25F,
           "a wheel turned less than a notch says how far, and is not pressed");
    presses = player.handle(wheel(2.0F, 2));
    expect(presses.size() == 1 && presses.front().times == 2 && presses.front().far == 2.0F &&
               player.handle(wheel(-1.0F, -1)).empty(),
           "a wheel is pressed once a notch, each way by itself");
}

void checks_layers() {
    bindings::Player player;
    player.play({&kPlaying});
    player.handle(axis(SDL_GAMEPAD_AXIS_LEFTX, 1.0F));
    player.handle(button(SDL_GAMEPAD_BUTTON_SOUTH, true));
    player.handle(key(SDL_SCANCODE_M, true));
    player.play({&kPlaying, &kOver});
    expect(!player.held(kClose), "what opened a layer is not held in it");
    expect(player.held(kJump), "what was held under a layer still is");
    expect(player.pushed(kMove).x == 0.0F && player.pushed(kTurn).x == 1.0F,
           "a stick is the higher layer's while it is there");
    player.handle(key(SDL_SCANCODE_M, false));
    expect(only(player.handle(key(SDL_SCANCODE_M, true)), kClose),
           "what is bound in two layers is the higher one's");
    expect(only(player.handle(key(SDL_SCANCODE_SPACE, true)), kJump),
           "what the higher has nothing bound to is the lower one's");
    player.play({&kPlaying});
    expect(player.pushed(kMove).x == 1.0F && !player.held(kOpen),
           "a stick is the lower one's again when the higher goes, but not a button");
}

std::string text_of(const std::filesystem::path& path) {
    return files::read(path).value_or("");
}

bool has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

void checks_file(const std::filesystem::path& file) {
    settings::load(file, bindings::kBindings);
    expect(has(text_of(file), R"(        -- jump = { "pad:south", "key:space" },)"),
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
    const std::string kept = text_of(file);
    expect(has(kept, R"(jump = { "pad:l2", "key:j" }, -- default { "pad:south")") &&
               has(kept, "        open = {}, -- default") && !has(kept, "fly"),
           "what the file binds is kept, and what is no action goes");
    expect(has(kept, R"(move = { "pad:left_stick", "key:w" }, -- default)") &&
               has(kept, "not used, not a list of directions") && kMove.bound().size() == 2 &&
               std::holds_alternative<bindings::Four>(kMove.bound().at(1)),
           "a direction bound to a button is said to be wrong, and stays as it was");

    bindings::Player player;
    player.play({&kPlaying});
    expect(player.handle(key(SDL_SCANCODE_SPACE, true)).empty() &&
               player.handle(key(SDL_SCANCODE_M, true)).empty() &&
               only(player.handle(key(SDL_SCANCODE_J, true)), kJump) &&
               only(player.handle(key(SDL_SCANCODE_N, true)), kNear),
           "what the file binds is what does it, and nothing else");
    expect(only(player.handle(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.6F)), kJump) &&
               player.handle(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.45F)).empty() &&
               player.handle(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.6F)).empty(),
           "a trigger is pressed once it is past half way, and once until it is let go");

    expect(files::write(file, "return { playing = { jump = { \"key:k\" } } }\n"),
           "a file is written");
    settings::reread(bindings::kBindings);
    expect(only(player.handle(key(SDL_SCANCODE_K, true)), kJump) &&
               only(player.handle(key(SDL_SCANCODE_M, true)), kOpen),
           "a change to the file is followed");
}

int run() {
    // What is refused is reported, which is expected here; only what this
    // program says is wanted.
    if (std::freopen("/dev/null", "w", stderr) == nullptr) {
        std::printf("ersatsz-bindingscheck: what the file's reader reports is shown\n");
    }
    checks_names();
    checks_devices();
    checks_layers();
    const check::Folder folder("bindingscheck");
    checks_file(folder / "bindings.luau");
    return check::summary("ersatsz-bindingscheck");
}

} // namespace

int main() {
    return check::guarded(run);
}
