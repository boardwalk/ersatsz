#pragma once

#include "bindings/bindings.h"
#include "interface/facts.h"
#include "interface/requests.h"
#include "timing/timing.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The controls screen. The interface draws it and sends requests, but while a
// new button is being chosen, the editor gets the events first. F1 cannot be
// bound, because it always opens the menu.
namespace bindings {

class Editor {
public:
    // `top_layer` always covers the layers before it, but not the ones after it.
    // A gamepad always keeps a binding for each of `required`.
    Editor(std::vector<const Layer*> layers, const Layer& top_layer,
           std::vector<const Action*> required)
        : layers_(std::move(layers)), top_layer_(top_layer), required_(std::move(required)) {}

    // Returns true if the interface should not see the event.
    bool handle(const SDL_Event& event);
    // Stops waiting for a button after a few seconds. `now` is SDL's time.
    void update(timing::Time now);

    // Returns false if the request is not for the editor.
    bool handle_request(const interface::Request& asked, timing::Time now);
    [[nodiscard]] std::optional<interface::Controls> describe_controls(timing::Time now) const;

private:
    enum class DeviceKind : std::uint8_t { Keyboard, Gamepad };

    // An action's bindings on one kind of device.
    struct Place {
        const Action* action = nullptr;
        DeviceKind device = DeviceKind::Keyboard;
    };

    // Waiting for a button.
    struct Listening {
        Place place;
        // Nothing if a binding is added.
        std::optional<std::size_t> replaced;
        timing::Time since;
        std::vector<Button> down;
        // The keys so far for a direction, which needs four.
        std::vector<Button> direction_keys;
        float mouse_pixels = 0.0F;
    };

    [[nodiscard]] static DeviceKind get_device_kind(const Binding& binding);
    [[nodiscard]] static DeviceKind parse_device_kind(std::string_view name);
    // Returns the indices of the bindings for that kind of device.
    [[nodiscard]] static std::vector<std::size_t> find_bindings(const std::vector<Binding>& bound,
                                                                DeviceKind device);
    [[nodiscard]] static std::vector<Binding> filter_bindings(const std::vector<Binding>& bound,
                                                              DeviceKind device);
    [[nodiscard]] static bool is_changed(const Place& place);
    // `count` is the number of bindings that the place has.
    [[nodiscard]] bool is_binding_needed(const Place& place, std::size_t count) const;
    [[nodiscard]] bool is_always_covered(const Layer& layer) const;
    // Returns the names of actions that use the same input.
    [[nodiscard]] std::string find_conflicts(const Action& action, const Binding& binding) const;
    [[nodiscard]] interface::DeviceBindings describe_bindings(const Place& place) const;
    [[nodiscard]] static std::string make_prompt(const Listening& listening);
    // Returns nothing for an unknown action.
    [[nodiscard]] std::optional<Place> find_place(const interface::ControlPlace& asked) const;

    void bind(const Action& action, const std::vector<Binding>& to);
    void reset(const Place& place);
    void swap_sticks();
    void start_listening(const Place& place, std::uint64_t which, timing::Time now);
    void set_press_kind(const Place& place, std::uint64_t which, const std::string& way);
    void unbind(const Place& place, std::uint64_t which);
    bool handle_control_request(const interface::Request& asked, timing::Time now);

    void update_last_device(const SDL_Event& event);
    void find_gamepad();
    bool handle_press(Listening& listening, Button button, timing::Time when);
    bool handle_release(Listening& listening, Button button);
    bool handle_axis(Listening& listening, const SDL_GamepadAxisEvent& moved, timing::Time when);
    bool handle_mouse_motion(Listening& listening, const SDL_MouseMotionEvent& moved);
    void add_direction_key(Listening& listening, Button button);
    // Ends the listening, so `listening` is gone afterwards.
    void finish_listening(const Listening& listening, Binding binding);

    std::vector<const Layer*> layers_;
    const Layer& top_layer_;
    std::vector<const Action*> required_;
    bool is_open_ = false;
    // The device that was last used, and the type of the last gamepad.
    DeviceKind last_device_ = DeviceKind::Keyboard;
    SDL_GamepadType gamepad_type_ = SDL_GAMEPAD_TYPE_UNKNOWN;
    std::optional<Listening> listening_;
    std::string message_;
};

} // namespace bindings
