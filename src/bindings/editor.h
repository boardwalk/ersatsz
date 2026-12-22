#pragma once

#include "bindings/bindings.h"
#include "interface/facts.h"
#include "interface/requests.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The editor of the bindings: what the player sees of what each action is
// bound to, and changes. The interface draws what it tells (tell) and asks of
// it (request); but what is pressed to be bound to something the editor hears
// itself, before the interface (takes).
//
// It shows one kind of device at a time, the one that was being used when it
// was opened unless told otherwise, and changes only what is bound on that.
// Every change is in force at once, and written to the file.
//
// Escape and F1 cannot be bound: they get the player out of here, and in.
namespace bindings {

class Editor {
public:
    // The layers, in the order they are shown; the one of them that lies over
    // all the others, whatever is going on; and an action that something on a
    // gamepad always has to do, or whoever has only that would be locked out.
    Editor(std::vector<const Layer*> layers, const Layer& over, const Action& needed)
        : layers_(std::move(layers)), over_(over), needed_(needed) {}

    // Hears every event, and whether it is taken: it is while something is
    // to be pressed to be bound, if it is of the kind of device shown.
    bool takes(const SDL_Event& event);
    // At `now`, as SDL tells the time of events: nothing pressed for some
    // seconds, it is no longer waited for.
    void waited(Uint64 now);

    // Does what the interface asks, if that is the editor's to do.
    bool request(const interface::Request& asked, Uint64 now);
    // What there is to show, while it is open.
    [[nodiscard]] std::optional<interface::Controls> tell(Uint64 now) const;

private:
    enum class Shown : std::uint8_t { Keyboard, Gamepad };

    // Waiting for something to be pressed: which of what the action is bound
    // to it is to replace, or nothing for one more; since when; what is held,
    // in the order it was pressed; the keys there are of the four of a
    // direction; and how far the mouse has moved with something held.
    struct Listening {
        std::optional<std::size_t> which;
        Uint64 since = 0;
        std::vector<Button> down;
        std::vector<Button> four;
        float moved = 0.0F;
    };

    [[nodiscard]] static Shown shown_of(const Binding& binding);
    // Which of what an action is bound to is on the device shown.
    [[nodiscard]] std::vector<std::size_t> places(const std::vector<Binding>& bound) const;
    [[nodiscard]] std::vector<Binding> on_shown(const std::vector<Binding>& bound) const;
    [[nodiscard]] bool changed(const Action& action) const;
    [[nodiscard]] std::string shared_with(const Action& action, const Binding& binding) const;
    [[nodiscard]] interface::EditedControl edited(const Action& action, Uint64 now) const;
    [[nodiscard]] std::string asked_for(const Action& action, const Listening& listening) const;

    void edit(const std::string& layer, const std::string& name);
    void bind(const Action& action, const std::vector<Binding>& to);
    void reset(const Action& action);
    void swap_sticks();
    void set_way(std::uint64_t which, const std::string& way);
    void unbind(std::uint64_t which);
    bool change_one(const interface::Request& asked, Uint64 now);

    void heard(const SDL_Event& event);
    void find_gamepad();
    bool pressed(Listening& listening, Button button, Uint64 when);
    bool let_go(Listening& listening, Button button);
    bool pushed(Listening& listening, const SDL_GamepadAxisEvent& moved);
    bool dragged(Listening& listening, const SDL_MouseMotionEvent& moved);
    void four_key(Listening& listening, Button button);
    void chosen(Binding binding, std::optional<std::size_t> which);

    std::vector<const Layer*> layers_;
    const Layer& over_;
    const Action& needed_;
    bool open_ = false;
    Shown shown_ = Shown::Keyboard;
    // The kind of device last pressed, and the last gamepad's type.
    Shown used_ = Shown::Keyboard;
    SDL_GamepadType type_ = SDL_GAMEPAD_TYPE_UNKNOWN;
    const Action* editing_ = nullptr;
    std::optional<Listening> listening_;
    std::string told_;
};

} // namespace bindings
