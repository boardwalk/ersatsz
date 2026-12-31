#pragma once

#include "bindings/bindings.h"
#include "bindings/editor.h"
#include "bindings/menu_pad.h"
#include "client/cursor.h"
#include "client/interface_events.h"
#include "client/interfaces.h"
#include "client/stage.h"
#include "render/renderer.h"
#include "timing/timing.h"

#include <SDL3/SDL.h>

#include <map>
#include <vector>

// The window: its events, full screen, text input and mouse capture.
namespace client {

// Returns null on failure, with the reason in SDL_GetError().
[[nodiscard]] SDL_Window* open_window();

// Lets the renderer use the window without depending on SDL.
[[nodiscard]] render::Window describe_window(SDL_Window* window);

struct WindowRequests {
    bool quit = false;
    bool leave = false; // to the menu
    bool screenshot = false;
    // To another screen or refresh rate.
    bool display_changed = false;
    bool toggle_fullscreen = false;
    bool fullscreen_changed = false; // by the system
};

// The window's own bindings, such as screenshots, tracked for each device.
class WindowControls {
public:
    // Returns whether the window used the event.
    bool handle_event(Interfaces* interfaces, const Stage& stage, const SDL_Event& event,
                      WindowRequests& requests);

    // Call for every event. Returns whether it was used.
    bool send_to_interface(Interfaces* interfaces, const Stage& stage, const SDL_Event& event,
                           bool taken);

    // Handles buttons that are held for a while, and hides the cursor when the mouse is not
    // in use.
    void update(Interfaces* interfaces, const Stage& stage, timing::Time now,
                WindowRequests& requests);

private:
    struct DeviceState {
        DeviceState();

        bindings::Player menu_player; // gets each event first
        bindings::Player player;
        SDL_Event last_event{};
    };

    static bool handle_presses(Interfaces* interfaces, const Stage& stage,
                               const DeviceState& device,
                               const std::vector<bindings::Press>& presses,
                               WindowRequests& requests);

    std::map<bindings::Device, DeviceState> devices_;
    bindings::MenuPad menu_pad_;
    Cursor cursor_;
};

// Offers each event to the bindings editor, the window and the interface, and
// adds the rest to `stage_events`, which is null in a replay.
[[nodiscard]] WindowRequests handle_events(Interfaces* interfaces, Stage& stage,
                                           WindowControls& controls, bindings::Editor& editor,
                                           StageEventFilter& stage_filter,
                                           std::vector<SDL_Event>* stage_events);

// Updates text input and mouse capture. Returns the pixels per window unit.
[[nodiscard]] float update_window(SDL_Window* window, const Stage& stage,
                                  const Interfaces* interfaces);

// In milliseconds, or 0 if unknown.
[[nodiscard]] double get_display_period(SDL_Window* window);

[[nodiscard]] bool is_hidden(SDL_Window* window);

[[nodiscard]] bool is_fullscreen(SDL_Window* window);

// Applies the setting to the window, or the other way round if the system
// changed the window. `fullscreen` is the last known state.
void update_fullscreen(SDL_Window* window, const WindowRequests& requests, bool& fullscreen);

} // namespace client
