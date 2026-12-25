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

    // Waiting for a button.
    struct Listening {
        // Nothing if a binding is added.
        std::optional<std::size_t> replaced;
        timing::Time since;
        std::vector<Button> down;
        // The keys so far for a direction, which needs four.
        std::vector<Button> direction_keys;
        float mouse_pixels = 0.0F;
    };

    [[nodiscard]] static DeviceKind get_device_kind(const Binding& binding);
    // Returns the indices of the bindings for the device on the screen.
    [[nodiscard]] std::vector<std::size_t> find_shown(const std::vector<Binding>& bound) const;
    [[nodiscard]] std::vector<Binding> filter_shown(const std::vector<Binding>& bound) const;
    [[nodiscard]] bool is_changed(const Action& action) const;
    // `count` is the number of bindings for the device on the screen.
    [[nodiscard]] bool is_binding_needed(const Action& action, std::size_t count) const;
    [[nodiscard]] bool is_always_covered(const Layer& layer) const;
    // Returns the names of actions that use the same input.
    [[nodiscard]] std::string find_conflicts(const Action& action, const Binding& binding) const;
    [[nodiscard]] interface::EditedControl describe_edited_control(const Action& action,
                                                                   timing::Time now) const;
    [[nodiscard]] std::string make_prompt(const Action& action, const Listening& listening) const;

    void begin_editing(const std::string& layer, const std::string& name);
    void bind(const Action& action, const std::vector<Binding>& to);
    void reset(const Action& action);
    void swap_sticks();
    void set_press_kind(std::uint64_t which, const std::string& way);
    void unbind(std::uint64_t which);
    bool handle_control_request(const interface::Request& asked, timing::Time now);

    void update_last_device(const SDL_Event& event);
    void find_gamepad();
    bool handle_press(Listening& listening, Button button, timing::Time when);
    bool handle_release(Listening& listening, Button button);
    bool handle_axis(Listening& listening, const SDL_GamepadAxisEvent& moved, timing::Time when);
    bool handle_mouse_motion(Listening& listening, const SDL_MouseMotionEvent& moved);
    void add_direction_key(Listening& listening, Button button);
    void finish_listening(Binding binding, std::optional<std::size_t> which);

    std::vector<const Layer*> layers_;
    const Layer& top_layer_;
    std::vector<const Action*> required_;
    bool is_open_ = false;
    DeviceKind shown_ = DeviceKind::Keyboard;
    // The device that was last used, and the type of the last gamepad.
    DeviceKind last_device_ = DeviceKind::Keyboard;
    SDL_GamepadType gamepad_type_ = SDL_GAMEPAD_TYPE_UNKNOWN;
    const Action* editing_ = nullptr;
    std::optional<Listening> listening_;
    std::string message_;
};

} // namespace bindings
