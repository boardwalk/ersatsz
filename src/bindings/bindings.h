#pragma once

#include "settings/settings.h"
#include "timing/timing.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The buttons, sticks and keys for each action, read from bindings.luau.
// Declare a Layer, and then an Action in it, with its default bindings. The
// game asks a Player about actions, never about buttons. docs/settings.md
// explains the rules.
namespace bindings {

extern const settings::File kBindings;

// Smaller stick movements are ignored.
constexpr float kStickDeadZone = 0.2F;

// A key by its SDL_Scancode, or a button of a gamepad or the mouse. Triggers
// and wheel steps count as buttons.
using Button = std::uint16_t;
constexpr Button kFirstPad = SDL_SCANCODE_COUNT;
constexpr Button kFirstTrigger = kFirstPad + SDL_GAMEPAD_BUTTON_COUNT;
constexpr Button kFirstMouse = kFirstTrigger + 2;
constexpr Button kWheelUp = kFirstMouse + SDL_BUTTON_X2 + 1;
constexpr Button kWheelDown = kWheelUp + 1;

constexpr Button get_pad_button(SDL_GamepadButton button) {
    return static_cast<Button>(kFirstPad + button);
}

enum class Stick : std::uint8_t { Left, Right };
// Up, left, down and right.
using FourButtons = std::array<Button, 4>;
// Moving the mouse.
struct Motion {
    bool operator==(const Motion&) const = default;
};

enum class PressKind : std::uint8_t { Press, Tap, Hold };

// The modifiers must be held for the binding to work.
struct Binding {
    std::variant<Button, Stick, FourButtons, Motion> input;
    std::vector<Button> modifiers;
    PressKind press_kind = PressKind::Press;
    float hold_seconds = 0.0F;

    bool operator==(const Binding&) const = default;
};

// Look is a direction that can also use the mouse.
enum class Kind : std::uint8_t { Button, Direction, Look };

constexpr float kDefaultHoldSeconds = 0.35F;
// A trigger is released at a lower value than it is pressed.
constexpr float kTriggerDown = 0.5F;
constexpr float kTriggerUp = 0.4F;

// The format is explained in the text of kBindings.
std::optional<Binding> parse_binding(std::string_view text);
std::string write_binding(const Binding& binding);
std::string get_button_name(Button button);

class Action;

// A group of actions, and a section of the file. Layers can cover each other.
class Layer final : public settings::Section {
public:
    Layer(const char* name, const char* help) noexcept : Section(kBindings, name, help) {}

    [[nodiscard]] const std::vector<const Action*>& get_actions() const {
        return actions_;
    }

private:
    friend class Action;

    mutable std::vector<const Action*> actions_;
};

class Action final : public settings::Setting {
public:
    Action(const Layer& layer, const char* name, Kind kind,
           std::initializer_list<const char*> default_value, const char* help) noexcept;

    [[nodiscard]] const Layer& get_layer() const {
        return layer_;
    }
    [[nodiscard]] Kind get_kind() const {
        return kind_;
    }
    [[nodiscard]] const std::vector<Binding>& get_bindings() const {
        settings::require_main_thread();
        return value_.bindings;
    }

    [[nodiscard]] std::string describe_expected() const override;
    bool prepare(const settings::Value& value) const override;
    void prepare_default() const override {
        prepared_ = default_;
    }
    void prepare_current() const override {
        prepared_ = value_;
    }
    [[nodiscard]] bool has_change() const override {
        return prepared_.texts != value_.texts;
    }
    void commit() const override {
        value_ = prepared_;
    }
    [[nodiscard]] settings::Value get_current() const override {
        return {value_.texts};
    }
    [[nodiscard]] settings::Value get_default() const override {
        return {default_.texts};
    }
    [[nodiscard]] settings::Value get_prepared() const override {
        return {prepared_.texts};
    }
    [[nodiscard]] settings::Description describe() const override {
        return {
            .kind = settings::Description::Kind::Texts,
            .min = 0.0F,
            .max = 0.0F,
            .names = {},
        };
    }

private:
    // The bindings as text and parsed.
    struct BoundTexts {
        std::vector<std::string> texts;
        std::vector<Binding> bindings;
    };
    [[nodiscard]] std::optional<BoundTexts> parse_texts(std::vector<std::string> texts) const;

    const Layer& layer_;
    Kind kind_;
    BoundTexts default_;
    mutable BoundTexts value_;
    mutable BoundTexts prepared_;
};

// The wheel can move by several steps, or by less than one. `count` is the
// whole steps, and `amount` the exact movement.
struct Press {
    const Action* action = nullptr;
    int count = 1;
    float amount = 1.0F;
};

// x is right and y is up. The length is at most 1.
struct Push {
    float x = 0.0F;
    float y = 0.0F;
};

// In pixels, right and down.
struct MouseMovement {
    float x = 0.0F;
    float y = 0.0F;
};

// 0 for the keyboard and mouse. A gamepad has its SDL number plus 1.
using Device = std::int64_t;
constexpr Device kKeyboard = 0;

// Returns nothing for events from other devices.
std::optional<Device> get_device(const SDL_Event& event);

// Turns the events of one player's devices into actions.
class Player {
public:
    // The last one is on top.
    void set_layers(std::vector<const Layer*> layers) {
        layers_ = std::move(layers);
    }

    std::vector<Press> handle(const SDL_Event& event);
    // Call every frame. Returns actions whose button has now been held for
    // long enough. `now` is the time of the frame.
    std::vector<Press> update_holds(timing::Time now);
    // For when release events may be lost, as when the window loses focus.
    void release_all() {
        held_buttons_.clear();
        axes_ = {};
    }
    // A button counts as held until this is called, so that short taps are not
    // lost.
    void finish_tick();

    [[nodiscard]] bool is_held(const Action& action) const;
    [[nodiscard]] Push get_push(const Action& action) const;
    // Returns the movement since the last call.
    MouseMovement take_mouse_movement(const Action& action);
    // True while mouse movement is bound to something.
    [[nodiscard]] bool should_capture_mouse() const {
        return !find_active_bindings(Motion{}).empty();
    }

private:
    struct ActiveBinding {
        const Action* action = nullptr;
        const Binding* binding = nullptr;
    };
    // Something that a held button does. `is_new` lasts until the next tick.
    struct HeldAction {
        const Action* action = nullptr;
        PressKind press_kind = PressKind::Press;
        float hold_seconds = 0.0F;
        bool is_direction = false;
        bool is_on = false;
        bool is_new = false;
        bool is_done = false;
    };
    // `pad` is the gamepad that it is on, or 0.
    struct PadButton {
        Button button = 0;
        SDL_JoystickID pad = 0;
    };
    // Also released buttons, until the next tick. `should_wait` means that its
    // own action only starts on release.
    struct HeldButton {
        Button button = 0;
        SDL_JoystickID pad = 0;
        bool is_down = true;
        timing::Time since;
        float mouse_pixels = 0.0F;
        bool should_wait = false;
        bool was_used = false;
        std::vector<HeldAction> actions;

        [[nodiscard]] bool is_same(const PadButton& other) const {
            return button == other.button && pad == other.pad;
        }
    };

    using Input = decltype(Binding::input);
    [[nodiscard]] std::vector<ActiveBinding> find_active_bindings(const Input& input) const;
    [[nodiscard]] bool has_buttons_down(const std::vector<Button>& buttons) const;
    [[nodiscard]] bool is_modifier(Button button) const;
    void use_modifiers(const std::vector<ActiveBinding>& bindings);
    std::vector<Press> process(const SDL_Event& event);
    std::vector<Press> handle_axis(const SDL_GamepadAxisEvent& event, timing::Time when);
    void handle_mouse_motion(const SDL_MouseMotionEvent& event);
    std::vector<Press> handle_button(PadButton button, bool is_down, bool repeated,
                                     timing::Time when);
    std::vector<Press> begin_press(PadButton button, bool repeated, timing::Time when);
    std::vector<Press> end_press(PadButton button, timing::Time when);
    void add_wheel_step(Button way, const std::vector<ActiveBinding>& turned, timing::Time when);
    // Of several gamepads, the one whose stick is pushed furthest counts.
    [[nodiscard]] Push find_furthest_push(Stick stick) const;
    [[nodiscard]] bool is_direction_held(Button button, const Action& action) const;

    std::vector<const Layer*> layers_;
    std::vector<HeldButton> held_buttons_;
    std::map<SDL_JoystickID, std::array<float, SDL_GAMEPAD_AXIS_COUNT>> axes_;
    std::vector<std::pair<const Action*, MouseMovement>> mouse_movements_;
};

} // namespace bindings
