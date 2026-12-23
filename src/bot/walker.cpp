#include "bot/walker.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace bot {

namespace {

// Close enough to a place to count as there.
constexpr float kArrive = 0.35F;
// Slow down inside this distance, so as not to run past.
constexpr float kSlowWithin = 1.2F;
// How far ahead of the feet to look for a drop or a step, and from how high.
constexpr float kLookAhead = 0.8F;
constexpr float kLookFrom = 1.2F;
// Ground ahead that is more than this below the feet is a drop, and more than
// this above them is a step. A ramp is neither.
constexpr float kDrop = 0.75F;
constexpr float kStep = 0.6F;

} // namespace

Walker::Walker(const std::vector<world::Position>& circuit) : circuit_(circuit) {}

sim::Input Walker::input(const sim::Simulation& simulation, sim::CharacterId who) {
    const sim::CharacterView character = simulation.get_character(who);
    if (circuit_.empty()) {
        return {};
    }
    world::Vec3 to = world::get_offset(character.feet, circuit_.at(next_));
    float distance = std::sqrt((to.x * to.x) + (to.z * to.z));
    // Carried off by a portal on the way to a place: that is having got there.
    const bool carried = simulation.count_portals_used(who) != portals_;
    portals_ = simulation.count_portals_used(who);
    if (carried || (character.on_ground && distance < kArrive && std::abs(to.y) < 0.5F)) {
        reached_ += 1;
        next_ = (next_ + 1) % circuit_.size();
        to = world::get_offset(character.feet, circuit_.at(next_));
        distance = std::sqrt((to.x * to.x) + (to.z * to.z));
    }
    if (distance < 0.01F) {
        return {};
    }
    const float x = to.x / distance;
    const float z = to.z / distance;
    const float speed = std::min(distance / kSlowWithin, 1.0F);

    // Jump when there is a step up just ahead, or nothing to stand on. Hold
    // the button while in the air, for the whole height of the jump, and let
    // go for a tick on landing so that the next press counts as a new one.
    const world::Position ahead =
        world::add_offset(character.feet, {x * kLookAhead, kLookFrom, z * kLookAhead});
    const std::optional<float> ground =
        simulation.measure_ground_below(who, ahead, kLookFrom + kDrop);
    const bool drop = !ground.has_value();
    const bool step_up = ground.has_value() && *ground < kLookFrom - kStep;
    if (character.on_ground) {
        holding_jump_ = !holding_jump_ && (step_up || drop);
    }

    sim::Input input;
    input.move_x = static_cast<std::int8_t>(std::lround(x * speed * 127.0F));
    input.move_z = static_cast<std::int8_t>(std::lround(z * speed * 127.0F));
    input.buttons = holding_jump_ ? sim::kJump : 0;
    input.use = simulation.find_usable_object(who).value_or(0);
    return input;
}

} // namespace bot
