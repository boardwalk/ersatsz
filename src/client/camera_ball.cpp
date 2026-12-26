#include "client/camera_ball.h"

#include "ease/ease.h"

#include <algorithm>
#include <cmath>

namespace client {

namespace {

float get_length(world::Vec3 v) {
    return std::hypot(v.x, v.y, v.z);
}

// Returns where a spring with this speed takes `from`.
world::Vec3 step_toward(world::Vec3 from, world::Vec3 speed, world::Vec3 to, float half_life,
                        float seconds) {
    const auto step = [&](float value, float value_speed, float target) {
        ease::Spring spring{.value = value, .speed = value_speed};
        spring.step(target, target, half_life, seconds);
        return spring.value;
    };
    return {step(from.x, speed.x, to.x), step(from.y, speed.y, to.y), step(from.z, speed.z, to.z)};
}

} // namespace

void CameraBall::put_at(const world::Position& at, const Anchor& anchor) {
    at_ = at;
    anchor_ = anchor;
    speed_ = {};
    full_speed_ = {};
}

// The ball follows the camera's turns by its share of the wanted distance, so
// that a turn does not fling it past a character that it is close to.
world::Vec3 CameraBall::follow_anchor(const Anchor& anchor) const {
    const world::Vec3 off = world::get_offset(anchor_.pivot, at_);
    const world::Vec3 before = world::get_offset(anchor_.pivot, anchor_.wanted);
    const world::Vec3 now = world::get_offset(anchor.pivot, anchor.wanted);
    const float share = std::min(1.0F, get_length(off) / std::max(get_length(before), 1.0e-3F));
    return off + ((now - before) * share);
}

world::Vec3 CameraBall::calculate_move(const Anchor& anchor, const world::Position& goal,
                                       float coming_in, float going_out, float seconds) const {
    const world::Vec3 from = follow_anchor(anchor);
    const world::Vec3 wanted = world::get_offset(anchor.pivot, anchor.wanted);
    const world::Vec3 to = world::get_offset(anchor.pivot, goal);
    const bool in = get_length(to - wanted) > get_length(from - wanted);
    const world::Vec3 off = step_toward(from, speed_, to, in ? coming_in : going_out, seconds);
    return world::get_offset(at_, world::add_offset(anchor.pivot, off));
}

world::Vec3 CameraBall::calculate_pass(const world::Position& goal, float half_life,
                                       float seconds) const {
    return step_toward({}, full_speed_, world::get_offset(at_, goal), half_life, seconds);
}

void CameraBall::finish_move(const world::Position& at, const Anchor& anchor, float seconds) {
    if (seconds > 0.0F) {
        speed_ = (world::get_offset(anchor.pivot, at) - follow_anchor(anchor)) * (1.0F / seconds);
        full_speed_ = world::get_offset(at_, at) * (1.0F / seconds);
    }
    at_ = at;
    anchor_ = anchor;
}

void CameraBall::move_through(const world::Portal& portal) {
    at_ = world::get_exit_position(portal, at_);
    anchor_.pivot = world::get_exit_position(portal, anchor_.pivot);
    anchor_.wanted = world::get_exit_position(portal, anchor_.wanted);
    speed_ = world::rotate_quarters(speed_, portal.quarter_turns);
    full_speed_ = world::rotate_quarters(full_speed_, portal.quarter_turns);
}

} // namespace client
