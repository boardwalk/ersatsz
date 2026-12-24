#pragma once

#include "timing/timing.h"

#include <SDL3/SDL.h>

// SDL gives events a time from its own clock. The frame loop changes them to
// ours as they arrive, so no other code sees SDL's time.
namespace bindings {

// Returns what to add to SDL's time to get ours. Measure it every frame, since
// the two clocks slowly drift apart.
[[nodiscard]] timing::Duration measure_clock_offset();

void convert_event_time(SDL_Event& event, timing::Duration offset);

// Only for events with a converted time.
[[nodiscard]] timing::Time get_event_time(const SDL_Event& event);

} // namespace bindings
