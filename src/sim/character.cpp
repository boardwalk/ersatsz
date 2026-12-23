#include "sim/character.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sim {

namespace {

// Speed along the ground.
struct Speed {
    float x = 0.0F;
    float z = 0.0F;
};

// Moves `from` towards `to` by at most `most`.
Speed approach(Speed from, Speed to, float most) {
    const float x = to.x - from.x;
    const float z = to.z - from.z;
    const float distance = std::sqrt((x * x) + (z * z));
    if (distance <= most) {
        return to;
    }
    return {.x = from.x + (x * (most / distance)), .z = from.z + (z * (most / distance))};
}

Speed update_run_speed(Controller& controller, const Body& body, const Input& input,
                       bool grounded) {
    float ask_x = static_cast<float>(input.move_x) / 127.0F;
    float ask_z = static_cast<float>(input.move_z) / 127.0F;
    const float ask = std::sqrt((ask_x * ask_x) + (ask_z * ask_z));
    const bool asking = ask > 0.05F;
    if (asking) {
        controller.facing = {ask_x / ask, 0.0F, ask_z / ask};
    }
    if (ask > 1.0F) {
        ask_x /= ask;
        ask_z /= ask;
    }
    float change = grounded ? kGroundBrake : kAirBrake;
    if (asking) {
        change = grounded ? kGroundPickUp : kAirPickUp;
    }
    const world::Vec3 velocity = body.get_velocity();
    return approach({.x = velocity.x, .z = velocity.z},
                    {.x = ask_x * kRunSpeed, .z = ask_z * kRunSpeed}, change * kTickSeconds);
}

// Returns true if a jump starts this tick.
bool update_jump(Controller& c, const Input& input, bool grounded) {
    if (grounded) {
        c.ticks_on_ground = static_cast<std::uint16_t>(std::min(c.ticks_on_ground + 1, 60000));
        c.late_jump = kLateJumpTicks;
    } else {
        c.ticks_on_ground = 0;
        c.late_jump = static_cast<std::uint8_t>(std::max(c.late_jump - 1, 0));
    }
    const bool pressed = (input.buttons & kJump) != 0 && (c.buttons & kJump) == 0;
    if (pressed) {
        c.early_jump = kEarlyJumpTicks;
    } else {
        c.early_jump = static_cast<std::uint8_t>(std::max(c.early_jump - 1, 0));
    }
    c.buttons = input.buttons;
    if (c.early_jump == 0 || c.late_jump == 0) {
        return false;
    }
    c.early_jump = 0;
    c.late_jump = 0;
    c.ticks_on_ground = 0;
    c.jumping = true;
    return true;
}

// Follows the slope, so that ramps are run at the same speed as flat ground.
world::Vec3 get_slope_velocity(const Body& body, Speed along) {
    const world::Vec3 normal = body.get_ground_normal();
    const float slope = -((normal.x * along.x) + (normal.z * along.z)) / normal.y;
    return {along.x, slope, along.z};
}

// Returns the vertical speed in the air. Only jumps go up, so running off the
// top of a ramp does not launch the character.
float update_rise_speed(Controller& c, const Body& body, bool jump, bool stepped_off) {
    float rise = body.get_velocity().y;
    if (jump) {
        rise = kJumpSpeed;
    } else if (c.jumping && (c.buttons & kJump) == 0) {
        rise = std::min(rise, kShortHopSpeed);
        c.jumping = false;
    } else if (stepped_off) {
        rise = std::min(rise, 0.0F);
    }
    if (rise <= 0.0F) {
        c.jumping = false;
    }
    const float gravity = rise > 0.0F ? kRiseGravity : kFallGravity;
    return std::max(rise - (gravity * kTickSeconds), -kFallSpeedLimit);
}

// Goes back to the last safe position after a fall. Otherwise remembers this
// one, if it is safe.
void update_safe_position(Controller& c, Body& body, world::Vec3 position, float fall_limit) {
    if (position.y < fall_limit) {
        body.set_position(c.safe_position);
        body.set_velocity({});
        c.falls += 1;
        c.ticks_on_ground = 0;
        c.late_jump = 0;
        c.early_jump = 0;
        c.jumping = false;
    } else if (c.ticks_on_ground >= kSafeTicks &&
               body.has_ground_below(position + world::Vec3(0.0F, 0.25F, 0.0F), 0.75F)) {
        c.safe_position = position;
    }
}

void fly(Controller& controller, Body& body, const Input& input) {
    float ask_x = static_cast<float>(input.move_x) / 127.0F;
    float ask_z = static_cast<float>(input.move_z) / 127.0F;
    const float ask = std::sqrt((ask_x * ask_x) + (ask_z * ask_z));
    if (ask > 0.05F) {
        controller.facing = {ask_x / ask, 0.0F, ask_z / ask};
    }
    if (ask > 1.0F) {
        ask_x /= ask;
        ask_z /= ask;
    }
    const float up =
        ((input.buttons & kJump) != 0 ? 1.0F : 0.0F) - ((input.buttons & kDown) != 0 ? 1.0F : 0.0F);
    const world::Vec3 speed = world::Vec3(ask_x, up, ask_z) * kFlySpeed;
    body.set_position(body.get_position() + (speed * kTickSeconds));
    body.set_velocity(speed);
    controller.buttons = input.buttons;
    controller.jumping = false;
    controller.ticks_on_ground = 0;
    controller.late_jump = 0;
    controller.early_jump = 0;
}

} // namespace

Input make_walk_input(world::Vec3 velocity) {
    const auto to_input = [](float speed) {
        return static_cast<std::int8_t>(
            std::clamp(std::round(speed / kRunSpeed * 127.0F), -127.0F, 127.0F));
    };
    return {.move_x = to_input(velocity.x), .move_z = to_input(velocity.z), .buttons = 0};
}

void step_character(Controller& controller, Body& body, const Input& input, float fall_limit) {
    if ((controller.modes & kFlying) != 0) {
        fly(controller, body, input);
        return;
    }
    const bool grounded = body.is_on_ground();
    // Left the ground without jumping.
    const bool stepped_off = !grounded && controller.ticks_on_ground > 0;
    const Speed speed = update_run_speed(controller, body, input, grounded);
    const bool jump = update_jump(controller, input, grounded);
    const bool walking = grounded && !jump;

    // Walking also presses straight into the ground, which stops the character
    // from sliding down slopes.
    world::Vec3 velocity;
    world::Vec3 move;
    if (walking) {
        velocity = get_slope_velocity(body, speed);
        move = velocity - (body.get_ground_normal() * (kFallGravity * kTickSeconds));
        controller.jumping = false;
    } else {
        velocity =
            world::Vec3(speed.x, update_rise_speed(controller, body, jump, stepped_off), speed.z);
        move = velocity;
    }

    const float old_height = body.get_position().y;
    const float gravity = velocity.y > 0.0F ? kRiseGravity : kFallGravity;
    body.move(move, gravity, kStepUp);
    // Stay on ramps that lead down. Jolt's own version gives up if the
    // character was nudged up, which joins between pieces can do.
    if (walking && !body.is_on_ground()) {
        body.stick_to_ground(kStickDown);
    }
    // Jolt does not change the velocity when something overhead stops a jump.
    const world::Vec3 position = body.get_position();
    if (!walking && velocity.y > 1.0F &&
        position.y - old_height < 0.25F * velocity.y * kTickSeconds) {
        velocity.y = 0.0F;
        controller.jumping = false;
    }
    body.set_velocity(velocity);
    update_safe_position(controller, body, position, fall_limit);
}

} // namespace sim
