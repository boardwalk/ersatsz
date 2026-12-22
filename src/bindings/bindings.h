#pragma once

#include "settings/settings.h"

#include <SDL3/SDL.h>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Bindings: which button, stick or key does what.
//
// What a player can do is a set of actions, each declared once, with the
// layer it is in, its name, whether it is a button or a direction, what it
// is bound to unless the player says otherwise, and what it does:
//
//     const bindings::Layer kWorld("world", "Playing in the world.");
//     const bindings::Action kJump(kWorld, "jump", bindings::Kind::Button,
//                                  {"pad:south", "key:space"}, "jump");
//
// What each is bound to is in a file of its own, bindings.luau, handled as
// settings.luau is (settings/settings.h):
//
//     return {
//         world = {
//             jump = { "pad:west", "key:space" },
//         },
//     }
//
// Keys go by where they are on the keyboard, named as they are on a US one,
// so that a binding is the same place on every keyboard. kBindings' text
// says how everything is named.
//
// The game asks a Player, which hears one player's devices, what is held,
// what was pressed and which way is pushed, by action, and never by button.
namespace bindings {

// bindings.luau.
extern const settings::File kBindings;

// A stick this close to its middle counts as not pushed.
constexpr float kStickDeadZone = 0.2F;

// Anything that is pressed and let go: a key by its SDL_Scancode, and after
// those the buttons of a gamepad, its two triggers, the buttons of the mouse,
// and its wheel, turned away from the player or towards them, which is only
// ever pressed and never held.
using Button = std::uint16_t;
constexpr Button kFirstPad = SDL_SCANCODE_COUNT;
constexpr Button kFirstTrigger = kFirstPad + SDL_GAMEPAD_BUTTON_COUNT;
constexpr Button kFirstMouse = kFirstTrigger + 2;
constexpr Button kWheelUp = kFirstMouse + SDL_BUTTON_X2 + 1;
constexpr Button kWheelDown = kWheelUp + 1;
constexpr std::size_t kButtons = kWheelDown + 1;

constexpr Button key(SDL_Scancode code) {
    return static_cast<Button>(code);
}
constexpr Button pad(SDL_GamepadButton button) {
    return static_cast<Button>(kFirstPad + button);
}

// A gamepad's stick.
enum class Stick : std::uint8_t { Left, Right };
// Four buttons that push up, left, down and right.
using Four = std::array<Button, 4>;
// What an action can be bound to: a button's to a button, and a direction's
// to a stick or four buttons.
using Binding = std::variant<Button, Stick, Four>;
enum class Kind : std::uint8_t { Button, Direction };

// A binding as the file writes it, if that is one: see kBindings' text.
std::optional<Binding> binding_of(std::string_view text);

class Action;

// Actions that are looked at together: a section of the file. Which layers
// are in force changes as a player plays, one over another (Player::play).
class Layer final : public settings::Section {
public:
    Layer(const char* name, const char* help) noexcept : Section(kBindings, name, help) {}

    [[nodiscard]] const std::vector<const Action*>& actions() const {
        return actions_;
    }

private:
    friend class Action;

    mutable std::vector<const Action*> actions_;
};

// Something a player can do, and what it is bound to: a list of texts in the
// file, or just one.
class Action final : public settings::Setting {
public:
    Action(const Layer& layer, const char* name, Kind kind,
           std::initializer_list<const char*> fallback, const char* help) noexcept;

    [[nodiscard]] const Layer& layer() const {
        return layer_;
    }
    [[nodiscard]] Kind kind() const {
        return kind_;
    }
    [[nodiscard]] const std::vector<Binding>& bound() const {
        return value_.to;
    }

    [[nodiscard]] std::string expected() const override;
    bool stage(const settings::Given& given) const override;
    void stage_default() const override {
        staged_ = fallback_;
    }
    void stage_current() const override {
        staged_ = value_;
    }
    [[nodiscard]] bool staged_differs() const override {
        return staged_.texts != value_.texts;
    }
    void commit() const override {
        value_ = staged_;
    }
    [[nodiscard]] settings::Given current() const override {
        return {value_.texts};
    }
    [[nodiscard]] settings::Given fallback() const override {
        return {fallback_.texts};
    }
    [[nodiscard]] settings::Given staged() const override {
        return {staged_.texts};
    }
    [[nodiscard]] settings::Description describe() const override {
        return {
            .kind = settings::Description::Kind::Texts,
            .least = 0.0F,
            .most = 0.0F,
            .names = {},
        };
    }

private:
    // What it is bound to, as written and as understood.
    struct Bound {
        std::vector<std::string> texts;
        std::vector<Binding> to;
    };
    [[nodiscard]] std::optional<Bound> understood(std::vector<std::string> texts) const;

    const Layer& layer_;
    Kind kind_;
    Bound fallback_;
    mutable Bound value_;
    mutable Bound staged_;
};

// An action's button was pressed: `times` times, and how far, which is once
// and 1 but for the wheel. That goes by notches, and a wheel with none
// between them goes far less than one at a time, and is pressed each time it
// has gone a whole one: what is done so many times goes by `times`, and what
// can be done by any amount by `far`.
struct Press {
    const Action* action = nullptr;
    int times = 1;
    float far = 1.0F;
};

// Which way a player is pushing: x to the right and y up or away, no longer
// than 1.
struct Push {
    float x = 0.0F;
    float y = 0.0F;
};

// What one player does with their devices, known only from the events it is
// given and never asked of the devices themselves. Whoever gives it events
// gives it those of that player's own devices.
//
// What is pressed is for the highest of the layers in force that has
// something bound to it, and until it is let go it stays that layer's: a
// button that opens the map does nothing in the map until it is pressed
// again. Pushing a stick is for the highest that has it bound at the time.
//
// A button pressed counts as held until a tick has seen it, even if it is let
// go first: however long a frame is, a tap within it is not lost.
class Player {
public:
    // The layers in force, the lowest first.
    void play(std::vector<const Layer*> layers) {
        layers_ = std::move(layers);
    }

    // Takes an event, and gives what was pressed by it, in the order the
    // actions were declared.
    std::vector<Press> handle(const SDL_Event& event);
    // A tick has seen what is held: what was pressed and let go since the
    // last tick is held no longer.
    void ticked() {
        pressed_.reset();
    }

    [[nodiscard]] bool held(const Action& action) const;
    [[nodiscard]] Push pushed(const Action& action) const;
    // Whether a button is held, whatever it is bound to.
    [[nodiscard]] bool held(Button button) const {
        return down_[button] || pressed_[button];
    }

private:
    std::vector<Press> press(Button button, int times, float far);
    std::vector<Press> move(const SDL_GamepadAxisEvent& moved);
    std::vector<Press> change(Button button, bool down, bool repeated);
    [[nodiscard]] bool held_for(Button button, const Layer& layer) const {
        return held(button) && owners_.at(button) == &layer;
    }
    [[nodiscard]] Push stick(Stick stick, const Layer& layer) const;

    std::vector<const Layer*> layers_;
    std::bitset<kButtons> down_;
    // Pressed since the last tick.
    std::bitset<kButtons> pressed_;
    // Whose each button is, as it was last pressed: nobody's if nothing was
    // bound to it.
    std::array<const Layer*, kButtons> owners_{};
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes_{};
};

} // namespace bindings
