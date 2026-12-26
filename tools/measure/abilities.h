#pragma once

#include <cstdint>
#include <vector>

// Measures how far and how fast a character can move. This runs the game's own scripts
// on small test courses, so the results follow any change to the movement rules.
namespace measure {

// Heights are in cells.
constexpr std::int32_t kLowestLanding = -24;
constexpr std::int32_t kHighestLanding = 8;
constexpr std::int32_t kWidestGap = 24; // cells
// A jump that can be pressed for this long is as easy as a jump can be.
constexpr std::int32_t kEasyTicks = 60;

struct Abilities {
    float run_speed = 0.0F; // metres a second
    // The highest ledge that is walked up, in cells.
    std::int32_t step_up = 0;
    // Ticks after leaving the ground in which the button still works.
    std::int32_t late_ticks = 0;
    // The path of a full jump at running speed: its height in metres at each tick.
    std::vector<float> arc;
    // Ticks in which a press clears a gap, by landing height and gap. 0 if it is
    // too wide or too high.
    std::vector<std::vector<std::int32_t>> windows;
    // Seconds to fall to each height below, starting with one cell.
    std::vector<float> falls;

    // `gap` is in metres and `rise` in cells.
    [[nodiscard]] float get_window(float gap, float rise) const;
    [[nodiscard]] float get_widest_gap(float rise) const;
    [[nodiscard]] float get_arc_height(float along) const;
    [[nodiscard]] float get_jump_seconds(float gap, float rise) const;
    [[nodiscard]] float get_fall_seconds(float cells) const;
};

[[nodiscard]] Abilities measure_abilities();

} // namespace measure
