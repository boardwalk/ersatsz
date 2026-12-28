#include "bindings/menu_pad.h"

#include "bindings/checks.h"
#include "common/check.h"

#include <chrono>
#include <vector>

using check::expect;

namespace {

SDL_Event make_button_event(SDL_GamepadButton which, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    event.gbutton.button = static_cast<Uint8>(which);
    event.gbutton.down = down;
    return event;
}

SDL_Event make_stick_event(SDL_GamepadAxis which, float to) {
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.axis = static_cast<Uint8>(which);
    event.gaxis.value = static_cast<Sint16>(to * 32767.0F);
    return event;
}

} // namespace

void check_menu_pad() {
    bindings::MenuPad pad;
    std::vector<Uint8> pressed;
    bool is_open = true;
    std::size_t repeats = 0;
    const bindings::MenuPad::Send send = [&](const SDL_Event& event, bool repeated) {
        repeats += repeated ? 1 : 0;
        if (is_open && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            pressed.push_back(event.gbutton.button);
        }
        return is_open;
    };
    timing::Time now;
    // Lets some time pass, and returns how many presses came in it.
    const auto wait = [&](int milliseconds) {
        const std::size_t before = pressed.size();
        for (int passed = 0; passed < milliseconds; passed += 10) {
            now += std::chrono::milliseconds(10);
            pad.update(now, send);
        }
        return pressed.size() - before;
    };

    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_DPAD_DOWN, true), false, send);
    expect(pressed.size() == 1 && wait(350) == 0 && wait(500) >= 4 && repeats == pressed.size() - 1,
           "a held button repeats after a moment, and the menus can tell");
    pad.handle(make_button_event(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false), true, send);
    expect(wait(1000) == 0, "a released button stops, even if something else took the release");

    pressed.clear();
    pad.handle(make_stick_event(SDL_GAMEPAD_AXIS_LEFTX, 0.3F), false, send);
    expect(pressed.empty(), "a stick pushed a little does nothing");
    pad.handle(make_stick_event(SDL_GAMEPAD_AXIS_LEFTX, 0.9F), false, send);
    pad.handle(make_stick_event(SDL_GAMEPAD_AXIS_LEFTY, 0.95F), false, send);
    pad.handle(make_stick_event(SDL_GAMEPAD_AXIS_LEFTX, 0.8F), false, send);
    expect(pressed == std::vector<Uint8>{SDL_GAMEPAD_BUTTON_DPAD_RIGHT} && wait(1000) >= 4,
           "the stick presses the D-pad once and repeats, and keeps its way near a diagonal");
    pressed.clear();
    pad.handle(make_stick_event(SDL_GAMEPAD_AXIS_LEFTX, 0.0F), false, send);
    expect(pressed == std::vector<Uint8>{SDL_GAMEPAD_BUTTON_DPAD_DOWN},
           "the stick can go straight to another way");
    is_open = false;
    static_cast<void>(wait(1000));
    is_open = true;
    expect(wait(1000) == 0, "nothing repeats into a menu that opens later");
}
