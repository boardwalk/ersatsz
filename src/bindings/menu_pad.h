#pragma once

#include "timing/timing.h"

#include <SDL3/SDL.h>

#include <array>
#include <functional>
#include <map>
#include <optional>

// Gamepads in menus: the left stick acts as the D-pad, and a held button repeats.
namespace bindings {

class MenuPad {
public:
    // Offers an event to the menus. Returns whether they used it.
    using Send = std::function<bool(const SDL_Event&, bool repeated)>;

    // Call for every event, and offers it to the menus unless it was `taken`. Returns
    // whether it was used.
    bool handle(const SDL_Event& event, bool taken, const Send& send);

    // Repeats the buttons that are held. Call once a frame.
    void update(timing::Time now, const Send& send);

private:
    struct Pad {
        std::array<float, 2> stick{}; // right and down, from -1 to 1
        // The way the stick is pushed, as a button of the D-pad.
        std::optional<Uint8> way;
        // The last press that the menus used, while it is held.
        std::optional<SDL_Event> held;
        std::optional<timing::Time> next;
    };

    static void keep(Pad& pad, const SDL_Event& event, bool used);
    static void release(Pad& pad, Uint8 button);

    std::map<SDL_JoystickID, Pad> pads_;
};

} // namespace bindings
