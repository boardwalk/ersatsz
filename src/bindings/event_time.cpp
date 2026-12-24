#include "bindings/event_time.h"

#include <chrono>

namespace bindings {

namespace {

timing::Time make_time(Uint64 nanoseconds) {
    return timing::Time(std::chrono::duration_cast<timing::Duration>(
        std::chrono::duration<Uint64, std::nano>(nanoseconds)));
}

} // namespace

timing::Duration measure_clock_offset() {
    const timing::Time sdl_time = make_time(SDL_GetTicksNS());
    return timing::get_time() - sdl_time;
}

void convert_event_time(SDL_Event& event, timing::Duration offset) {
    const timing::Time time = make_time(event.common.timestamp) + offset;
    event.common.timestamp = static_cast<Uint64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count());
}

timing::Time get_event_time(const SDL_Event& event) {
    return make_time(event.common.timestamp);
}

} // namespace bindings
