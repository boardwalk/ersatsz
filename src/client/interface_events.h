#pragma once

#include "interface/host.h"

#include <SDL3/SDL.h>

#include <optional>

namespace client {

// An event from the player's devices as the interface is given it, if it is
// one the interface hears of. Places on the window are made points of the
// interface's, `points` to a unit of the window's own.
std::optional<interface::Event> interface_event(const SDL_Event& event, float points);

// What the stage is given of an event, once the interface has had it and
// taken it or not. All of it if not taken. If taken: a key, button or mouse
// button let go all the same, since the stage may have seen it pressed; a
// stick or trigger moved as let go back to rest, so that the stage does not
// keep it where it was when the interface took it; and nothing else.
std::optional<SDL_Event> stage_share(const SDL_Event& event, bool taken);

} // namespace client
