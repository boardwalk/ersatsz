#pragma once

#include "timing/timing.h"

#include <SDL3/SDL.h>

#include <optional>

namespace client {

// Decides when the mouse's cursor is shown: while the mouse is in use, and for a moment
// after.
class Cursor {
public:
    // Call for every event, once its time is converted.
    void handle_event(const SDL_Event& event);

    // Hides or shows the cursor. Returns true if it is hidden from now on.
    bool update(timing::Time now);

    // A hidden cursor stays where it is for the interface, whatever shakes the desk.
    [[nodiscard]] bool is_ignoring(const SDL_Event& event) const;

private:
    void use_mouse(timing::Time now);

    bool shown_ = true;
    std::optional<timing::Time> used_at_;
    // Of the movement so far, in window units.
    float moved_ = 0.0F;
    timing::Time moved_at_;
};

} // namespace client
