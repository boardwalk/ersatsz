#include "client/camera.h"

#include "settings/settings.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr float kDegree = std::numbers::pi_v<float> / 180.0F;

const settings::Section
    kSection("camera", "How the player turns the camera, and how near and far it can go.");
const settings::Number kMouseTurn(kSection, "mouse_turn", 0.1F, 0.001F, 5.0F,
                                  "degrees the camera turns for each pixel the mouse is dragged");
const settings::Number
    kStickTurn(kSection, "stick_turn", 150.0F, 1.0F, 1000.0F,
               "degrees a second the right stick turns the camera round, pushed\n"
               "all the way (up and down at 0.6 of that)");
const settings::Number
    kStickCurve(kSection, "stick_curve", 1.8F, 1.0F, 4.0F,
                "how the right stick's speed grows with how far it is pushed: 1\n"
                "in proportion, higher slower near the middle for fine aim and as\n"
                "fast all the way");
const settings::Truth kStickInvert(kSection, "stick_invert", false,
                                   "true: pushing the right stick up looks down");
const settings::Number kWheelStep(kSection, "wheel_step", 0.15F, 0.01F, 0.9F,
                                  "how much nearer or farther a notch of the wheel takes the\n"
                                  "camera, as a share of how far out it is");
const settings::Number kSwing(kSection, "swing", 0.15F, 0.0F, 5.0F,
                              "half-life in seconds of the camera swinging back behind the\n"
                              "character, on a click of the right mouse button or the right\n"
                              "stick clicked in");
const settings::Number kStartPitch(kSection, "start_pitch", 10.0F, -89.0F, 89.0F,
                                   "degrees above what it looks at that the camera starts at, and\n"
                                   "swings back to");
const settings::Number kLowest(kSection, "lowest", -30.0F, -89.0F, 89.0F,
                               "degrees above what it looks at that the camera can go down to");
const settings::Number kHighest(kSection, "highest", 80.0F, -89.0F, 89.0F,
                                "degrees above what it looks at that the camera can go up to");
const settings::Number kNearest(kSection, "nearest", 1.0F, 0.1F, 100.0F,
                                "the nearest the wheel brings the camera, in metres out with the\n"
                                "character standing still");
const settings::Number kFarthest(kSection, "farthest", 15.0F, 0.1F, 500.0F,
                                 "the farthest the wheel takes the camera, in metres out with the\n"
                                 "character standing still");

const settings::Section
    kFollowSection("camera_follow",
                   "How the camera frames the character and follows it about: one way\n"
                   "walking and another running, blended by how fast it goes.");
const settings::Number kWalkDistance(kFollowSection, "walk_distance", 4.0F, 0.5F, 50.0F,
                                     "metres out from the point it aims at, standing and walking");
const settings::Number kWalkHeight(kFollowSection, "walk_height", 0.25F, -2.0F, 3.0F,
                                   "metres above the point followed, 1.3 m up the character, that\n"
                                   "it aims at, standing and walking");
const settings::Number kRunDistance(kFollowSection, "run_distance", 5.0F, 0.5F, 50.0F,
                                    "metres out from the point it aims at, running");
const settings::Number kRunHeight(kFollowSection, "run_height", 0.3F, -2.0F, 3.0F,
                                  "metres above the point followed that it aims at, running");
const settings::Number kRunFrom(kFollowSection, "run_from", 3.3F, 0.0F, 30.0F,
                                "metres a second up to which it is framed for walking");
const settings::Number kRunFull(kFollowSection, "run_full", 6.0F, 0.0F, 30.0F,
                                "metres a second from which it is framed for running");
const settings::Number kBlend(kFollowSection, "blend", 0.4F, 0.0F, 5.0F,
                              "half-life in seconds of going from the one framing to the other");
const settings::Number kFollow(kFollowSection, "follow", 0.15F, 0.0F, 5.0F,
                               "half-life in seconds of following the character across the\n"
                               "ground");
const settings::Number kFollowUp(kFollowSection, "follow_up", 0.2F, 0.0F, 5.0F,
                                 "half-life in seconds of following the character up and down");

// The point on the character that the camera follows is this far above its
// feet, in metres: as bzr's is 1.5 m up a character of about 1.8 m.
constexpr float kPivot = 1.3F;
// Half-life, in seconds, of the camera going nearer or farther on the wheel.
constexpr float kZoomHalfLife = 0.08F;
// Seconds the right stick is left alone after it is clicked in.
constexpr float kClickRest = 0.3F;
// A press of the right mouse button shorter than this, in seconds, that
// moves the mouse fewer pixels than this, is a click, not a drag.
constexpr double kClickLongest = 0.3;
constexpr float kClickFarthest = 4.0F;
// How near, in radians, the swing comes to where it is going before it is
// done.
constexpr float kSwingDone = 2.0e-4F;
// How far, in metres, the character goes from where the springs are
// measured from before they are measured again from where it is.
constexpr float kMeasuredAgain = 64.0F;

// An angle as the same turn from -pi to pi.
float wrap(float radians) {
    return std::remainder(radians, 2.0F * std::numbers::pi_v<float>);
}

// How far over to the running framing a character going `speed` across
// the ground is, from 0 to 1: smoothly from run_from to run_full.
float running_at(float speed) {
    const float from = kRunFrom.get();
    const float full = kRunFull.get();
    if (full <= from) {
        return speed >= full ? 1.0F : 0.0F;
    }
    return ease::slow_ends((speed - from) / (full - from));
}

float speed_of(const FollowCamera::Subject& subject) {
    return std::hypot(subject.velocity.x, subject.velocity.z);
}

float clamp_pitch(float pitch) {
    const float lowest = std::min(kLowest.get(), kHighest.get()) * kDegree;
    const float highest = std::max(kLowest.get(), kHighest.get()) * kDegree;
    return std::clamp(pitch, lowest, highest);
}

// How much nearer or farther than its framings the camera can be: as near
// and as far as the walking framing is let be.
float clamp_zoom(float zoom) {
    const float walk = kWalkDistance.get();
    const float nearest = kNearest.get();
    return std::clamp(zoom, nearest / walk, std::max(nearest, kFarthest.get()) / walk);
}

// The yaw behind a character facing `facing`.
float behind_of(world::Vec3 facing) {
    return std::atan2(-facing.x, -facing.z);
}

} // namespace

Turn dragged(const SDL_MouseMotionEvent& motion) {
    const float radians = kMouseTurn.get() * kDegree;
    return {.round = -motion.xrel * radians, .up = motion.yrel * radians};
}

Turn pushed(float right, float up, float seconds) {
    const float length = std::hypot(right, up);
    if (length <= kStickDeadZone) {
        return {};
    }
    const float amount = std::pow(
        std::min(1.0F, (length - kStickDeadZone) / (0.95F - kStickDeadZone)), kStickCurve.get());
    const float rate = kStickTurn.get() * kDegree * amount / length;
    const float invert = kStickInvert.get() ? -1.0F : 1.0F;
    return {.round = -right * rate * seconds, .up = -up * rate * 0.6F * invert * seconds};
}

render::Camera OrbitCamera::camera() const {
    const render::Vec3 offset(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                              std::cos(pitch) * std::cos(yaw));
    return {.position = target + (offset * distance), .target = target};
}

void OrbitCamera::turn(float yaw_by, float pitch_by) {
    yaw += yaw_by;
    pitch = std::clamp(pitch + pitch_by, 0.05F, 1.5F);
}

void OrbitCamera::push(float right, float up, float seconds) {
    const Turn by = pushed(right, up, seconds);
    turn(by.round, by.up);
}

void OrbitCamera::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_RMASK) != 0) {
        const Turn by = dragged(event.motion);
        turn(by.round, by.up);
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        distance =
            std::clamp(distance * std::pow(1.0F - kWheelStep.get(), event.wheel.y), 3.0F, farthest);
    }
}

void FollowCamera::cut(const Subject& subject) {
    origin_ = world::moved(subject.feet, {0.0F, kPivot, 0.0F});
    was_ = {};
    east_.reset(0.0F);
    up_.reset(0.0F);
    south_.reset(0.0F);
    was_speed_ = speed_of(subject);
    running_.reset(running_at(was_speed_));
    zoomed_.reset(zoom_);
    zoom_was_ = zoom_;
}

void FollowCamera::step(const Subject& subject, float seconds) {
    if (swing_asked_) {
        swing_asked_ = false;
        swinging_ = true;
        swing_yaw_.reset(yaw_);
        swing_pitch_.reset(pitch_);
        to_yaw_ = yaw_ + wrap(behind_of(subject.facing) - yaw_);
        to_pitch_ = clamp_pitch(kStartPitch.get() * kDegree);
        zoom_ = 1.0F;
    }
    stick_rests_ = std::max(0.0F, stick_rests_ - seconds);
    swing(seconds);

    const world::Position pivot = world::moved(subject.feet, {0.0F, kPivot, 0.0F});
    world::Vec3 now = world::from_to(origin_, pivot);
    if (std::hypot(now.x, now.y, now.z) > kMeasuredAgain) {
        const world::Vec3 shift = world::from_to(pivot, origin_);
        origin_ = pivot;
        now = {};
        was_ = was_ + shift;
        east_.value += shift.x;
        up_.value += shift.y;
        south_.value += shift.z;
    }
    east_.step(was_.x, now.x, kFollow.get(), seconds);
    up_.step(was_.y, now.y, kFollowUp.get(), seconds);
    south_.step(was_.z, now.z, kFollow.get(), seconds);
    was_ = now;

    const float speed = speed_of(subject);
    running_.step(running_at(was_speed_), running_at(speed), kBlend.get(), seconds);
    was_speed_ = speed;
    zoomed_.step(zoom_was_, zoom_, kZoomHalfLife, seconds);
    zoom_was_ = zoom_;
}

FollowCamera::Shot FollowCamera::shot() const {
    const float running = std::clamp(running_.value, 0.0F, 1.0F);
    const float distance =
        ease::mix(kWalkDistance.get(), kRunDistance.get(), running) * zoomed_.value;
    const float height = ease::mix(kWalkHeight.get(), kRunHeight.get(), running);
    const world::Position aim =
        world::moved(origin_, {east_.value, up_.value + height, south_.value});
    const world::Vec3 out(std::cos(pitch_) * std::sin(yaw_), std::sin(pitch_),
                          std::cos(pitch_) * std::cos(yaw_));
    return {.eye = world::moved(aim, out * distance), .aim = aim};
}

void FollowCamera::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_RMASK) != 0) {
        turn(dragged(event.motion));
        click_moved_ += std::abs(event.motion.xrel) + std::abs(event.motion.yrel);
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        zoom_ = clamp_zoom(zoom_ * std::pow(1.0F - kWheelStep.get(), event.wheel.y));
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
               event.button.button == SDL_BUTTON_RIGHT) {
        clicked_at_ = event.button.timestamp;
        click_moved_ = 0.0F;
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) {
        const double held = static_cast<double>(event.button.timestamp - clicked_at_) * 1.0e-9;
        if (held < kClickLongest && click_moved_ < kClickFarthest) {
            swing_asked_ = true;
        }
    } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
               event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
        swing_asked_ = true;
        stick_rests_ = kClickRest;
    }
}

void FollowCamera::push(float right, float up, float seconds) {
    if (stick_rests_ > 0.0F) {
        return;
    }
    const Turn by = pushed(right, up, seconds);
    if (by.round != 0.0F || by.up != 0.0F) {
        turn(by);
    }
}

void FollowCamera::behind(world::Vec3 facing) {
    swinging_ = false;
    yaw_ = behind_of(facing);
    pitch_ = clamp_pitch(kStartPitch.get() * kDegree);
    zoom_ = 1.0F;
}

void FollowCamera::round_to(float yaw) {
    swinging_ = false;
    yaw_ = wrap(yaw);
}

void FollowCamera::look(float yaw, float pitch, float distance) {
    swinging_ = false;
    yaw_ = wrap(yaw);
    pitch_ = clamp_pitch(pitch);
    zoom_ = clamp_zoom(distance / kWalkDistance.get());
}

void FollowCamera::turn(Turn by) {
    swinging_ = false;
    yaw_ = wrap(yaw_ + by.round);
    pitch_ = clamp_pitch(pitch_ + by.up);
}

void FollowCamera::swing(float seconds) {
    if (!swinging_) {
        return;
    }
    swing_yaw_.step(to_yaw_, to_yaw_, kSwing.get(), seconds);
    swing_pitch_.step(to_pitch_, to_pitch_, kSwing.get(), seconds);
    yaw_ = wrap(swing_yaw_.value);
    pitch_ = clamp_pitch(swing_pitch_.value);
    if (std::abs(swing_yaw_.value - to_yaw_) < kSwingDone &&
        std::abs(swing_pitch_.value - to_pitch_) < kSwingDone) {
        swinging_ = false;
    }
}

} // namespace client
