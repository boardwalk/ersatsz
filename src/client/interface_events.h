#pragma once

#include "interface/host.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <set>

namespace client {

// Returns nothing for events the interface has no use for. `points` is the
// number of interface points in one window coordinate.
std::optional<interface::Event> convert_event(const SDL_Event& event, float points);

// Picks the events the stage gets once the interface has had its turn. The
// stage gets the release of each press it saw, even if the interface took it.
class StageEventFilter {
public:
    [[nodiscard]] std::optional<SDL_Event> filter(const SDL_Event& event, bool taken);

private:
    // Key and button codes the stage has seen pressed but not released.
    std::set<std::uint64_t> held_;
};

} // namespace client
