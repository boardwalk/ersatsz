#include "client/cursor.h"

#include "bindings/event_time.h"

#include <chrono>
#include <cmath>

namespace client {

namespace {

using std::chrono::milliseconds;

// It hides once the mouse has been still for this long.
constexpr milliseconds kLinger{2000};
// Less movement than this does not count, in window units. It starts anew after a pause.
constexpr float kLeastMovement = 4.0F;
constexpr milliseconds kPause{250};

} // namespace

void Cursor::handle_event(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION: {
        const timing::Time now = bindings::get_event_time(event);
        moved_ = now - moved_at_ > kPause ? 0.0F : moved_;
        moved_ += std::hypot(event.motion.xrel, event.motion.yrel);
        moved_at_ = now;
        if (moved_ >= kLeastMovement) {
            use_mouse(now);
        }
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        use_mouse(bindings::get_event_time(event));
        break;
    default:
        break;
    }
}

bool Cursor::update(timing::Time now) {
    // It counts as used when the game starts.
    used_at_ = used_at_.value_or(now);
    if (!shown_ || now - *used_at_ < kLinger) {
        return false;
    }
    shown_ = false;
    SDL_HideCursor();
    return true;
}

bool Cursor::is_ignoring(const SDL_Event& event) const {
    return !shown_ && event.type == SDL_EVENT_MOUSE_MOTION;
}

void Cursor::use_mouse(timing::Time now) {
    used_at_ = now;
    if (!shown_) {
        shown_ = true;
        SDL_ShowCursor();
    }
}

} // namespace client
