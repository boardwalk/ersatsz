#pragma once

#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

// A player's input for one tick: the state of their controls, by name. The
// simulation gives no meaning to a name. The script of the character does.
namespace sim {

// A control that is not at rest. Each part goes from -1 to 1, in whole steps.
// A held button is (1, 0, 0), and a stick is (right, forward, 0).
struct Control {
    std::string name;
    std::array<std::int16_t, 3> value{};

    bool operator==(const Control&) const = default;
};
inline constexpr float kControlSteps = 32767.0F;

// Sorted by name, with each name once and no control at rest.
struct Input {
    std::vector<Control> controls;

    bool operator==(const Input&) const = default;
};

// Limits on what another machine may send.
inline constexpr std::size_t kMaxControls = 24;
inline constexpr std::size_t kMaxControlName = 16;

[[nodiscard]] inline const Control* find_control(const Input& input, std::string_view name) {
    const auto found = std::ranges::lower_bound(input.controls, name, {}, &Control::name);
    return found != input.controls.end() && found->name == name ? &*found : nullptr;
}

// Returns zero for a control at rest.
[[nodiscard]] inline world::Vec3 get_control(const Input& input, std::string_view name) {
    const Control* found = find_control(input, name);
    if (found == nullptr) {
        return {};
    }
    return {static_cast<float>(found->value[0]) / kControlSteps,
            static_cast<float>(found->value[1]) / kControlSteps,
            static_cast<float>(found->value[2]) / kControlSteps};
}

// Rounds the value to whole steps. Zero puts the control at rest.
inline void set_control(Input& input, std::string_view name, world::Vec3 value) {
    const auto round = [](float part) {
        return static_cast<std::int16_t>(
            std::lround(std::clamp(part, -1.0F, 1.0F) * kControlSteps));
    };
    const std::array<std::int16_t, 3> steps = {round(value.x), round(value.y), round(value.z)};
    const auto found = std::ranges::lower_bound(input.controls, name, {}, &Control::name);
    const bool exists = found != input.controls.end() && found->name == name;
    if (steps == std::array<std::int16_t, 3>{}) {
        if (exists) {
            input.controls.erase(found);
        }
    } else if (exists) {
        found->value = steps;
    } else {
        input.controls.insert(found, {.name = std::string(name), .value = steps});
    }
}

// Pushes a button down.
inline void push_control(Input& input, std::string_view name) {
    set_control(input, name, {1.0F, 0.0F, 0.0F});
}

// Makes an input from the names of held buttons.
[[nodiscard]] inline Input make_input(std::initializer_list<std::string_view> held) {
    Input input;
    for (const std::string_view name : held) {
        push_control(input, name);
    }
    return input;
}

// The names that the game's own programs use. A script may read any name.
inline constexpr std::string_view kMoveControl = "move";
inline constexpr std::string_view kJumpControl = "jump";
inline constexpr std::string_view kUseControl = "use";

// Makes an input that pushes the stick. With no camera in the input, right is
// east and forward is north.
[[nodiscard]] inline Input make_push_input(float east, float south) {
    Input input;
    set_control(input, kMoveControl, {east, -south, 0.0F});
    return input;
}

// An input with every control that the game's client sends, so that the wire
// can be trained to compress their names.
[[nodiscard]] inline Input make_sample_input() {
    Input input = make_push_input(0.5F, 0.5F);
    set_control(input, "camera", {0.5F, 0.5F, 0.5F});
    constexpr std::array<std::string_view, 13> kButtons = {
        "sprint", "fly_down", "toggle_flying", "jump",   "use",    "slot_1", "slot_2",
        "slot_3", "slot_4",   "slot_5",        "slot_6", "slot_7", "slot_8",
    };
    for (const std::string_view name : kButtons) {
        push_control(input, name);
    }
    return input;
}

// Combines two ticks' inputs into one. A control that is at rest in the later
// tick keeps its earlier value, so that a short press is not lost.
[[nodiscard]] inline Input merge_inputs(const Input& earlier, Input later) {
    for (const Control& control : earlier.controls) {
        // Clients refuse an input with more.
        if (later.controls.size() >= kMaxControls) {
            break;
        }
        if (find_control(later, control.name) == nullptr) {
            const auto at =
                std::ranges::lower_bound(later.controls, control.name, {}, &Control::name);
            later.controls.insert(at, control);
        }
    }
    return later;
}

// Guesses the next input: the same.
[[nodiscard]] inline Input predict_input(Input input) {
    return input;
}

// The names of the controls that are not at rest, in order.
[[nodiscard]] inline std::vector<std::string> get_held_controls(const Input& input) {
    std::vector<std::string> names;
    names.reserve(input.controls.size());
    for (const Control& control : input.controls) {
        names.push_back(control.name);
    }
    return names;
}

// Only the names of the old controls are kept, so that a player who just looks
// around does not change the simulation.
struct Controls {
    Input now;
    std::vector<std::string> held_before;
};

} // namespace sim
