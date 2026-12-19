#pragma once

#include "interface/host.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <set>

namespace client {

// An event from the player's devices as the interface is given it, if it is
// one the interface hears of. Places on the window are made points of the
// interface's, `points` to a unit of the window's own.
std::optional<interface::Event> interface_event(const SDL_Event& event, float points);

// What the stage is given of the events, once the interface has had each
// and taken it or not: all of one that was not taken, but for a key, a
// button or a mouse button let go that the stage was never given pressed.
// Of one that was taken: a key, a button or a mouse button let go, if the
// stage was given it pressed, so that the stage does not go on holding it;
// a stick or trigger moved as let go back to rest, so that the stage does
// not keep it where it was when the interface took it; and nothing else.
//
// So what is typed into the interface never reaches the stage, pressed or
// let go, nor anything that keeps what the stage is given.
class StageShare {
public:
    [[nodiscard]] std::optional<SDL_Event> of(const SDL_Event& event, bool taken);

private:
    // What the stage has been given pressed and not yet let go: the keys,
    // the mouse's buttons and each gamepad's.
    std::set<std::uint64_t> held_;
};

} // namespace client
