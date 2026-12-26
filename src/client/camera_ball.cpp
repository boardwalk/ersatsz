#include "client/camera_ball.h"

#include "ease/ease.h"

#include <algorithm>
#include <cmath>

namespace client {

namespace {

float get_length(world::Vec3 v) {
    return std::hypot(v.x, v.y, v.z);
}

} // namespace

void CameraBall::put_at(const world::Position& at, const Anchor& anchor) {
    at_ = at;
    anchor_ = anchor;
    speed_ = {};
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
    const auto step = [&](float value, float speed, float target) {
        ease::Spring spring{.value = value, .speed = speed};
        spring.step(target, target, in ? coming_in : going_out, seconds);
        return spring.value;
    };
    const world::Vec3 off(step(from.x, speed_.x, to.x), step(from.y, speed_.y, to.y),
                          step(from.z, speed_.z, to.z));
    return world::get_offset(at_, world::add_offset(anchor.pivot, off));
}

void CameraBall::finish_move(const world::Position& at, const Anchor& anchor, float seconds) {
    if (seconds > 0.0F) {
        speed_ = (world::get_offset(anchor.pivot, at) - follow_anchor(anchor)) * (1.0F / seconds);
    }
    at_ = at;
    anchor_ = anchor;
}

void CameraBall::move_through(const world::Portal& portal) {
    at_ = world::get_exit_position(portal, at_);
    anchor_.pivot = world::get_exit_position(portal, anchor_.pivot);
    anchor_.wanted = world::get_exit_position(portal, anchor_.wanted);
    speed_ = world::rotate_quarters(speed_, portal.quarter_turns);
}

} // namespace client
