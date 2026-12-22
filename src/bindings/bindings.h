#pragma once

#include "settings/settings.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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
// what was done and which way is pushed, by action, and never by button.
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

constexpr Button pad(SDL_GamepadButton button) {
    return static_cast<Button>(kFirstPad + button);
}

// A gamepad's stick.
enum class Stick : std::uint8_t { Left, Right };
// Four buttons that push up, left, down and right.
using Four = std::array<Button, 4>;
// The mouse moved.
struct Motion {
    bool operator==(const Motion&) const = default;
};

// How a button does what it is bound to: when it is pressed, when it is let
// go soon after, or when it has been held for a time.
enum class Way : std::uint8_t { Press, Tap, Hold };

// Something an action is bound to: what is pressed, pushed or moved, the
// buttons that must be held for it to count, and the way of pressing it, with
// for how many seconds if that is holding it.
struct Binding {
    std::variant<Button, Stick, Four, Motion> input;
    std::vector<Button> with;
    Way way = Way::Press;
    float hold = 0.0F;

    bool operator==(const Binding&) const = default;
};

// What an action is: a button; a direction, which a stick or four buttons
// push; or looking round, which the mouse can do besides.
enum class Kind : std::uint8_t { Button, Direction, Look };

// How many seconds a button is held for, unless the binding says.
constexpr float kHold = 0.35F;
// A trigger is pressed past the first of these, of 1, and let go short of the
// second.
constexpr float kTriggerDown = 0.5F;
constexpr float kTriggerUp = 0.4F;

// A binding as the file writes it, if that is one: see kBindings' text. And
// how the file writes one, and a button.
std::optional<Binding> binding_of(std::string_view text);
std::string text_of(const Binding& binding);
std::string name_of(Button button);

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
        settings::main_thread_only();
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

// An action was done by a button: `times` times, and how far, which is once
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

// How far the mouse has moved, in pixels right and down.
struct Moved {
    float x = 0.0F;
    float y = 0.0F;
};

// A device a player plays with: the keyboard with the mouse, or a gamepad.
// Nought is the keyboard, and a gamepad is one more than SDL's number for
// it.
using Device = std::int64_t;
constexpr Device kKeyboard = 0;

// The device an event is from, if it is from one a player plays with.
std::optional<Device> device_of(const SDL_Event& event);

// What one player does with their devices, known only from the events it is
// given and never asked of the devices themselves. Whoever gives it events
// gives it those of that player's own devices.
//
// What is pressed is for the highest of the layers in force that has it
// bound with what is held along with it, and there for the binding with the
// most held along: with L1 held, South is what L1 and South are bound to if
// they are, and what South is if not. Until it is let go it stays that
// layer's: a button that opens the map does nothing in the map until it is
// pressed again. Pushing a stick or moving the mouse goes the same way, by
// what is held at the time.
//
// A button does what it is bound to at once, unless it has to wait to know
// what is meant: if it is also bound to being held, or is held along with
// something else in a layer in force, it does it when it is let go, and not
// at all if it has done one of those by then. A direction never waits.
//
// A button pressed counts as held until a tick has seen it, even if it is let
// go first: however long a frame is, a tap within it is not lost.
class Player {
public:
    // The layers in force, the lowest first.
    void play(std::vector<const Layer*> layers) {
        layers_ = std::move(layers);
    }

    // Takes an event, and gives what was done by it, in the order the
    // actions were declared.
    std::vector<Press> handle(const SDL_Event& event);
    // What has been done by holding a button until `now`, in nanoseconds as
    // SDL tells the time of events: to be asked every frame.
    std::vector<Press> waited(Uint64 now);
    // Forgets everything held and pushed: what of it is let go may not be
    // heard.
    void let_go_all() {
        downs_.clear();
        axes_ = {};
    }
    // A tick has seen what is held: what was pressed and let go since the
    // last tick is held no longer.
    void ticked();

    [[nodiscard]] bool held(const Action& action) const;
    [[nodiscard]] Push pushed(const Action& action) const;
    // How far the mouse has moved for an action since this was last asked.
    Moved moved(const Action& action);
    // Whether moving the mouse now is for an action, so that it should not
    // be stopped by the edge of the screen.
    [[nodiscard]] bool holds_mouse() const {
        return !chosen(Motion{}).empty();
    }

private:
    // Something bound to an input that is what the input now does.
    struct Chosen {
        const Action* action = nullptr;
        const Binding* binding = nullptr;
    };
    // An action a button that is down is for: whether it is doing it, until
    // let go; and whether it did since the last tick.
    struct Doing {
        const Action* action = nullptr;
        Way way = Way::Press;
        float hold = 0.0F;
        bool directs = false;
        bool on = false;
        bool fresh = false;
        bool done = false;
    };
    // A button that is down, or was since the last tick: since when; how far
    // the mouse has moved since, in pixels; whether what it does alone waits
    // for it to be let go; and whether it has been used for something else.
    struct Down {
        Button button = 0;
        bool down = true;
        Uint64 since = 0;
        float moved = 0.0F;
        bool waits = false;
        bool used = false;
        std::vector<Doing> doing;
    };

    using Input = decltype(Binding::input);
    [[nodiscard]] std::vector<Chosen> chosen(const Input& input) const;
    [[nodiscard]] bool all_down(const std::vector<Button>& buttons) const;
    [[nodiscard]] bool goes_with_others(Button button) const;
    void use(const std::vector<Chosen>& chosen);
    std::vector<Press> happened(const SDL_Event& event);
    std::vector<Press> move(const SDL_GamepadAxisEvent& moved);
    void move(const SDL_MouseMotionEvent& moved);
    std::vector<Press> change(Button button, bool down, bool repeated, Uint64 when);
    std::vector<Press> press(Button button, bool repeated, Uint64 when);
    std::vector<Press> let_go(Button button, Uint64 when);
    [[nodiscard]] bool four_held(Button button, const Action& action) const;

    std::vector<const Layer*> layers_;
    std::vector<Down> downs_;
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes_{};
    std::vector<std::pair<const Action*, Moved>> moved_;
};

} // namespace bindings
