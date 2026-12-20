#include "sim/character.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sim {

namespace {

// Speed along the ground, east and south.
struct Speed {
    float x = 0.0F;
    float z = 0.0F;
};

// `from`, changed by at most `most` towards `to`.
Speed approach(Speed from, Speed to, float most) {
    const float x = to.x - from.x;
    const float z = to.z - from.z;
    const float distance = std::sqrt((x * x) + (z * z));
    if (distance <= most) {
        return to;
    }
    return {.x = from.x + (x * (most / distance)), .z = from.z + (z * (most / distance))};
}

// The speed along the ground to have this tick: nearer to the speed asked
// for, quickly on the ground and less quickly in the air.
Speed run(Controller& controller, const Body& body, const Input& input, bool grounded) {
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
    const world::Vec3 velocity = body.velocity();
    return approach({.x = velocity.x, .z = velocity.z},
                    {.x = ask_x * kRunSpeed, .z = ask_z * kRunSpeed}, change * kTickSeconds);
}

// Whether a jump starts this tick. A press counts for a few ticks before
// landing, and the ground for a few ticks after leaving it.
bool jump_starts(Controller& c, const Input& input, bool grounded) {
    if (grounded) {
        c.grounded = static_cast<std::uint16_t>(std::min(c.grounded + 1, 60000));
        c.late_jump = kLateJumpTicks;
    } else {
        c.grounded = 0;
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
    c.grounded = 0;
    c.jumping = true;
    return true;
}

// The speed to walk at: along the slope of the ground, so that a ramp is
// run at the same speed as the flat. Ground that can be stood on is never
// near upright, so its way up always points well up.
world::Vec3 along_ground(const Body& body, Speed along) {
    const world::Vec3 normal = body.ground_up();
    const float slope = -((normal.x * along.x) + (normal.z * along.z)) / normal.y;
    return {along.x, slope, along.z};
}

// The speed to go up or down at when not walking. Only a jump goes up:
// running off the top of a ramp does not launch the character.
float rise_in_air(Controller& c, const Body& body, bool jump, bool stepped_off) {
    float rise = body.velocity().y;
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

// After a fall out of the world, goes back to where it was last safe to
// stand. Otherwise remembers this spot if it is one: stood on for a while,
// with ground under the middle of the feet.
void recover_or_remember(Controller& c, Body& body, world::Vec3 at, float fall_ends) {
    if (at.y < fall_ends) {
        body.put(c.safe);
        body.go({});
        c.falls += 1;
        c.grounded = 0;
        c.late_jump = 0;
        c.early_jump = 0;
        c.jumping = false;
    } else if (c.grounded >= kSafeTicks &&
               body.ground_below(at + world::Vec3(0.0F, 0.25F, 0.0F), 0.75F)) {
        c.safe = at;
    }
}

// A tick of flying: where the stick is pushed and up or down as asked,
// at one speed, through anything. It faces the way it goes.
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
    body.put(body.at() + (speed * kTickSeconds));
    body.go(speed);
    controller.buttons = input.buttons;
    controller.jumping = false;
    controller.grounded = 0;
    controller.late_jump = 0;
    controller.early_jump = 0;
}

} // namespace

Input walking(world::Vec3 velocity) {
    const auto asked = [](float speed) {
        return static_cast<std::int8_t>(
            std::clamp(std::round(speed / kRunSpeed * 127.0F), -127.0F, 127.0F));
    };
    return {.move_x = asked(velocity.x), .move_z = asked(velocity.z), .buttons = 0};
}

namespace {

// Whether a character has come to a key: `in` is where it is from it.
bool at_key(world::Vec3 in) {
    return std::abs(in.x) < kKeyReach && std::abs(in.z) < kKeyReach && in.y > -1.0F && in.y < 1.5F;
}

// Whether a character has come up to a door: `in` is where it is from the
// door's lowest corner.
bool at_door(const Turn& turn, ThingId door, world::Vec3 in) {
    const Value* box = turn.carried(door, kBox);
    const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr;
    return size != nullptr && in.x > -kDoorReach && in.x < size->x + kDoorReach &&
           in.z > -kDoorReach && in.z < size->z + kDoorReach && in.y > -1.0F && in.y < size->y;
}

} // namespace

void use_locks(Turn& turn) {
    // How far off a thing may be and still be looked at: doors are wide.
    constexpr float kLooksAt = 16.0F;
    for (const ThingId other : turn.near(kLooksAt)) {
        const std::optional<Seen> seen = turn.seen(other);
        if (!seen) {
            continue;
        }
        // Where the character is from it.
        const world::Vec3 in = turn.toward(other) * -1.0F;
        if (seen->kind == "key" && at_key(in)) {
            turn.give(other, turn.self());
        } else if (seen->kind == "door" && at_door(turn, other, in)) {
            turn.send(other, "open", {});
        }
    }
}

void step_character(Controller& controller, Body& body, const Input& input, float fall_ends) {
    if ((controller.modes & kFlying) != 0) {
        fly(controller, body, input);
        return;
    }
    const bool grounded = body.on_ground();
    // Off the ground since the last tick, and not by jumping.
    const bool stepped_off = !grounded && controller.grounded > 0;
    const Speed along = run(controller, body, input, grounded);
    const bool jump = jump_starts(controller, input, grounded);
    const bool walking = grounded && !jump;

    // The speed to keep, and the speed to move at this tick. Walking, the
    // character is also pressed straight into the ground, which holds it
    // there without sliding it down a slope.
    world::Vec3 keep;
    world::Vec3 move;
    if (walking) {
        keep = along_ground(body, along);
        move = keep - (body.ground_up() * (kFallGravity * kTickSeconds));
        controller.jumping = false;
    } else {
        keep = world::Vec3(along.x, rise_in_air(controller, body, jump, stepped_off), along.z);
        move = keep;
    }

    const float before = body.at().y;
    const float gravity = keep.y > 0.0F ? kRiseGravity : kFallGravity;
    body.move(move, gravity, kStepUp);
    // Running on to a ramp that leads down, the ground falls away under
    // the character. Put it back on ground that is only a little lower,
    // so that it runs down the ramp instead of dropping on to it. The
    // physics engine's own version of this gives up if the character was
    // nudged up at all on the way, which a join between two pieces can do.
    if (walking && !body.on_ground()) {
        body.stick_down(kStickDown);
    }
    // The physics engine moves the character but leaves the speed as it
    // was set. If something overhead stopped a jump, stop rising.
    const world::Vec3 at = body.at();
    if (!walking && keep.y > 1.0F && at.y - before < 0.25F * keep.y * kTickSeconds) {
        keep.y = 0.0F;
        controller.jumping = false;
    }
    body.go(keep);
    recover_or_remember(controller, body, at, fall_ends);
}

} // namespace sim
