#include "client/doorways.h"

#include "world/orientation.h"

#include <algorithm>
#include <cmath>

namespace client {

namespace {

// 1 for one who goes through forwards, and -1 from the other side.
float get_side(const world::Portal& portal, world::Vec3 way) {
    return world::rotate_back(portal.orientation, way).x < 0.0F ? -1.0F : 1.0F;
}

} // namespace

world::Vec3 get_way_through(const world::Portal& portal, const world::Position& place) {
    const world::Vec3 forward = world::get_forward(portal.orientation);
    return world::get_distance_through(portal, place) < 0.0F ? forward : forward * -1.0F;
}

world::Position get_middle(const sim::BodyView& body) {
    return world::add_offset(body.feet, sim::get_middle(body.shape));
}

bool is_in_doorway(const world::Portal& portal, const world::Position& middle) {
    constexpr float kReach = 2.0F; // metres
    const world::Vec3 reach = world::get_forward(portal.orientation) * kReach;
    return std::abs(world::get_distance_through(portal, middle)) < kReach &&
           world::is_portal_crossed(portal, world::add_offset(middle, reach * -1.0F),
                                    world::add_offset(middle, reach));
}

bool is_passing(const world::Portal& portal, world::Vec3 way, const world::Position& eye) {
    // In metres. Any closer and its near plane would clip the doorway.
    constexpr float kClose = 0.2F;
    const world::Vec3 at =
        world::rotate_back(portal.orientation, world::get_offset(portal.position, eye));
    const float past = at.x * get_side(portal, way);
    const bool is_inside = at.y >= 0.0F && at.y <= world::kPortalHeight &&
                           std::abs(at.z) <= world::kPortalWidth * 0.5F;
    return past > 0.0F || (past > -kClose && is_inside);
}

sim::BodyView move_through(sim::BodyView character, const world::Portal& portal) {
    character.feet = world::get_exit_position(portal, character.feet);
    character.velocity = world::rotate(portal.turn, character.velocity);
    character.orientation = portal.turn * character.orientation;
    character.ground_up = world::rotate(portal.turn, character.ground_up);
    character.shape = sim::rotate(portal.turn, character.shape);
    return character;
}

sim::BodyView move_back_through(sim::BodyView character, const world::Portal& portal) {
    character.feet = world::get_entry_position(portal, character.feet);
    character.velocity = world::rotate_back(portal.turn, character.velocity);
    character.orientation = world::invert(portal.turn) * character.orientation;
    character.ground_up = world::rotate_back(portal.turn, character.ground_up);
    character.shape = sim::rotate(world::invert(portal.turn), character.shape);
    return character;
}

world::Position find_pass_goal(const world::Portal& portal, world::Vec3 way,
                               const world::Position& eye) {
    constexpr float kPast = 1.0F;
    constexpr float kBefore = 0.6F;
    constexpr float kMargin = 0.5F;
    // In the doorway's own directions.
    const world::Vec3 from =
        world::rotate_back(portal.orientation, world::get_offset(portal.position, eye));
    const float half_width = (world::kPortalWidth * 0.5F) - kMargin;
    world::Vec3 goal(0.0F, std::clamp(from.y, kMargin, world::kPortalHeight - kMargin),
                     std::clamp(from.z, -half_width, half_width));
    const bool is_in_front = std::hypot(from.y - goal.y, from.z - goal.z) <= kMargin;
    goal.x = (is_in_front ? kPast : -kBefore) * get_side(portal, way);
    return world::add_offset(portal.position, world::rotate(portal.orientation, goal));
}

render::Mat4 get_doorway_transform(const world::Portal& portal, const world::Position& view) {
    const render::Vec3 half(kDoorwayThickness * 0.5F, world::kPortalHeight * 0.5F,
                            world::kPortalWidth * 0.5F);
    const world::Vec3 middle = world::get_offset(view, world::get_portal_middle(portal));
    const auto [x, y, z, w] = portal.orientation;
    return render::make_transform({middle.x, middle.y, middle.z}, render::Quat(x, y, z, w), half);
}

} // namespace client
