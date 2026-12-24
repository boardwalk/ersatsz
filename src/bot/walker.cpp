#include "bot/walker.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace bot {

namespace {

// In metres.
constexpr float kArriveDistance = 0.35F;
constexpr float kSlowDistance = 1.2F;
constexpr float kLookAhead = 0.8F;
constexpr float kLookHeight = 1.2F;
// Ramps stay within these.
constexpr float kDropHeight = 0.75F;
constexpr float kStepHeight = 0.6F;

} // namespace

Walker::Walker(const std::vector<world::Position>& circuit) : circuit_(circuit) {}

sim::Input Walker::choose_input(const sim::Simulation& simulation, sim::CharacterId who) {
    const sim::CharacterView character = simulation.get_character(who);
    if (circuit_.empty()) {
        return {};
    }
    world::Vec3 to = world::get_offset(character.feet, circuit_.at(next_));
    float distance = std::sqrt((to.x * to.x) + (to.z * to.z));
    // Portals take the character away before it can stand on them.
    const bool carried = simulation.count_portals_used(who) != portals_;
    portals_ = simulation.count_portals_used(who);
    if (carried || (character.on_ground && distance < kArriveDistance && std::abs(to.y) < 0.5F)) {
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
    const float speed = std::min(distance / kSlowDistance, 1.0F);

    // Holds the button in the air for a full jump, and releases it on landing
    // so that the next press counts.
    const world::Position ahead =
        world::add_offset(character.feet, {x * kLookAhead, kLookHeight, z * kLookAhead});
    const std::optional<float> ground =
        simulation.measure_ground_below(who, ahead, kLookHeight + kDropHeight);
    const bool drop = !ground.has_value();
    const bool step_up = ground.has_value() && *ground < kLookHeight - kStepHeight;
    if (character.on_ground) {
        holding_jump_ = !holding_jump_ && (step_up || drop);
    }

    sim::Input input = sim::make_push_input(x * speed, z * speed);
    if (holding_jump_) {
        sim::push_control(input, sim::kJumpControl);
    }
    // Presses again every other tick while something can be used.
    holding_use_ = !holding_use_ && simulation.find_usable_object(who).has_value();
    if (holding_use_) {
        sim::push_control(input, sim::kUseControl);
    }
    return input;
}

} // namespace bot
