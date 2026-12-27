#include "abilities.h"

#include "scripts.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "sim/scripts.h"
#include "sim/sim.h"
#include "work/work.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace measure {

namespace {

// The usual rate, which every simulation here has.
constexpr auto kTickSeconds = static_cast<float>(timing::TickRate().get_seconds());
constexpr sim::CharacterId kRunner = 1;
constexpr world::Cell kOrigin = {40, 80, 40};
constexpr std::int32_t kLaneWidth = 6; // cells
constexpr std::int32_t kRunUp = 12;    // cells
constexpr std::int32_t kLongest = 300; // ticks
// Long enough to run up and stand at the wall.
constexpr std::int32_t kAtWall = 90; // ticks

struct Footing {
    float along = 0.0F; // metres from the edge
    float height = 0.0F;
    bool on_ground = false;
};

// Courses side by side: a platform, a gap, and a platform at another height. Each
// has a gap one cell wider than the last.
class Course {
public:
    explicit Course(std::int32_t rise, std::int32_t lanes = kWidestGap + 1)
        : rise_(rise),
          simulation_(make_pieces(rise, lanes), {}, {}, sim::load_kinds(get_scripts())) {}

    // Runs at the gap, and holds jump from `press` on. Stops once it lands or falls.
    [[nodiscard]] std::vector<Footing> run(std::int32_t gap, std::optional<std::int32_t> press) {
        const world::Position edge =
            world::make_position(kOrigin + world::Cell(0, 0, get_lane(gap)));
        simulation_.add_character(
            kRunner, world::add_offset(edge, {-kRunUp * world::kCellSize, 0.0F, 0.0F}));
        std::vector<Footing> steps;
        for (std::int32_t tick = 0; tick < kLongest; ++tick) {
            sim::Input input = sim::make_push_input(1.0F, 0.0F);
            if (press && tick >= *press) {
                sim::push_control(input, sim::kJumpControl);
            }
            simulation_.step({{kRunner, input}});
            const sim::CharacterView view = simulation_.get_character(kRunner);
            const world::Vec3 from_edge = world::get_offset(edge, view.feet);
            steps.push_back(
                {.along = from_edge.x, .height = from_edge.y, .on_ground = view.on_ground});
            if (has_landed(steps.back(), gap) || is_below(steps.back())) {
                break;
            }
        }
        static_cast<void>(simulation_.remove_character(kRunner));
        return steps;
    }

    // Without a jump.
    [[nodiscard]] bool can_walk_up() {
        return has_landed(run(0, std::nullopt).back(), 0);
    }

    [[nodiscard]] bool can_clear(std::int32_t gap, std::int32_t press) {
        return has_landed(run(gap, press).back(), gap);
    }

private:
    static std::int32_t get_lane(std::int32_t gap) {
        return gap * kLaneWidth;
    }

    static std::vector<world::Piece> make_pieces(std::int32_t rise, std::int32_t lanes) {
        constexpr std::int32_t kThickness = 2;
        std::vector<world::Piece> pieces;
        for (std::int32_t gap = 0; gap < lanes; ++gap) {
            const std::int32_t side = get_lane(gap) - 2;
            const std::int32_t bottom = std::min(rise, 0) - kThickness;
            pieces.push_back(world::make_grid_piece(
                world::Shape::Box, {
                                       .low = kOrigin + world::Cell(-2 * kRunUp, -kThickness, side),
                                       .size = {2 * kRunUp, kThickness, 4},
                                   }));
            pieces.push_back(world::make_grid_piece(
                world::Shape::Box,
                {.low = kOrigin + world::Cell(gap, bottom, side), .size = {60, rise - bottom, 4}}));
        }
        return pieces;
    }

    [[nodiscard]] bool has_landed(const Footing& at, std::int32_t gap) const {
        const float far_edge = static_cast<float>(gap) * world::kCellSize;
        const float top = static_cast<float>(rise_) * world::kCellSize;
        return at.on_ground && at.along > far_edge && std::abs(at.height - top) < 0.1F;
    }

    [[nodiscard]] bool is_below(const Footing& at) const {
        return at.height < (static_cast<float>(std::min(rise_, 0)) * world::kCellSize) - 1.0F;
    }

    std::int32_t rise_;
    sim::Simulation simulation_;
};

// The first tick in the air of a run without a jump.
std::int32_t find_leaving_tick(Course& course) {
    const std::vector<Footing> steps = course.run(kWidestGap, std::nullopt);
    const auto left = std::ranges::find_if(
        steps, [](const Footing& at) { return at.along > 0.0F && !at.on_ground; });
    if (left == steps.end()) {
        throw std::runtime_error("a character does not run off the edge of the test course");
    }
    return static_cast<std::int32_t>(left - steps.begin());
}

float get_highest(const std::vector<Footing>& steps) {
    return std::ranges::max_element(steps, {}, &Footing::height)->height;
}

// Returns the ticks in which a press clears the gap. The last press that jumps at
// all is the best one, so this only has to look for the first.
std::int32_t measure_window(Course& course, std::int32_t gap, std::int32_t last_press) {
    if (gap == 0) {
        return course.can_clear(gap, kAtWall) ? kEasyTicks : 0;
    }
    if (!course.can_clear(gap, last_press)) {
        return 0;
    }
    std::int32_t fails = last_press - kEasyTicks;
    std::int32_t clears = last_press;
    while (clears - fails > 1) {
        const std::int32_t middle = fails + ((clears - fails) / 2);
        (course.can_clear(gap, middle) ? clears : fails) = middle;
    }
    return last_press - clears + 1;
}

std::vector<std::int32_t> measure_windows(std::int32_t rise, std::int32_t last_press) {
    Course course(rise);
    std::vector<std::int32_t> windows;
    for (std::int32_t gap = 0; gap <= kWidestGap; ++gap) {
        windows.push_back(measure_window(course, gap, last_press));
        if (windows.back() == 0) {
            break;
        }
    }
    windows.resize(kWidestGap + 1, 0);
    return windows;
}

float measure_fall(std::int32_t cells) {
    Course course(-cells, 1);
    const std::vector<Footing> steps = course.run(0, std::nullopt);
    const auto air = std::ranges::count_if(
        steps, [](const Footing& at) { return at.along > 0.0F && !at.on_ground; });
    return static_cast<float>(air) * kTickSeconds;
}

// Reads a list between its entries, and past its end returns the last one.
template <typename Number> float interpolate(const std::vector<Number>& values, float at) {
    const float clamped = std::clamp(at, 0.0F, static_cast<float>(values.size() - 1));
    const auto below = static_cast<std::size_t>(clamped);
    const std::size_t above = std::min(below + 1, values.size() - 1);
    const float share = clamped - static_cast<float>(below);
    return (static_cast<float>(values.at(below)) * (1.0F - share)) +
           (static_cast<float>(values.at(above)) * share);
}

// Part of a cell more counts as a whole one.
std::size_t get_rise_index(float rise) {
    const auto cells = static_cast<std::int32_t>(std::ceil(rise - 0.01F));
    return static_cast<std::size_t>(std::max(cells, kLowestLanding) - kLowestLanding);
}

} // namespace

float Abilities::get_window(float gap, float rise) const {
    const std::size_t index = get_rise_index(rise);
    if (index >= windows.size() || gap > get_widest_gap(rise)) {
        return 0.0F;
    }
    return std::max(interpolate(windows.at(index), gap / world::kCellSize), 1.0F);
}

float Abilities::get_widest_gap(float rise) const {
    const std::size_t index = get_rise_index(rise);
    if (index >= windows.size()) {
        return -1.0F;
    }
    const auto cleared =
        std::ranges::count_if(windows.at(index), [](std::int32_t each) { return each > 0; });
    return static_cast<float>(cleared - 1) * world::kCellSize;
}

float Abilities::get_arc_height(float along) const {
    return interpolate(arc, along / (run_speed * kTickSeconds));
}

// Going up takes at least the time that the jump needs to get that high.
float Abilities::get_jump_seconds(float gap, float rise) const {
    const auto high_enough = std::ranges::find_if(
        arc, [rise](float height) { return height >= rise * world::kCellSize; });
    const auto rising = static_cast<float>(high_enough - arc.begin()) * kTickSeconds;
    return std::max(gap / run_speed, rising);
}

float Abilities::get_fall_seconds(float cells) const {
    return interpolate(falls, cells - 1.0F);
}

Abilities measure_abilities() {
    Abilities found;
    Course flat(0);
    const std::int32_t leaving = find_leaving_tick(flat);
    const std::vector<Footing> run = flat.run(kWidestGap, std::nullopt);
    constexpr std::int32_t kSteady = 20;
    found.run_speed = (run.at(static_cast<std::size_t>(leaving - 1)).along -
                       run.at(static_cast<std::size_t>(leaving - 1 - kSteady)).along) /
                      (static_cast<float>(kSteady) * kTickSeconds);
    while (get_highest(flat.run(kWidestGap, leaving + found.late_ticks + 1)) > 0.5F) {
        found.late_ticks += 1;
    }
    for (const Footing& at : flat.run(kWidestGap, leaving - 1)) {
        if (at.along > 0.0F) {
            found.arc.push_back(at.height);
        }
    }
    while (found.step_up < kHighestLanding && Course(found.step_up + 1, 1).can_walk_up()) {
        found.step_up += 1;
    }
    const std::int32_t last_press = leaving + found.late_ticks;
    std::vector<work::Task<std::vector<std::int32_t>>> tasks;
    for (std::int32_t rise = kLowestLanding; rise <= kHighestLanding; ++rise) {
        tasks.push_back(
            work::start_task([rise, last_press] { return measure_windows(rise, last_press); }));
    }
    for (auto& task : tasks) {
        found.windows.push_back(task.take());
    }
    for (std::int32_t cells = 1; cells <= -kLowestLanding; ++cells) {
        found.falls.push_back(measure_fall(cells));
    }
    return found;
}

} // namespace measure
