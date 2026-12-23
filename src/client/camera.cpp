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
const settings::Boolean kStickInvert(kSection, "stick_invert", false,
                                     "true: pushing the right stick up looks down");
const settings::Number kWheelStep(kSection, "wheel_step", 0.15F, 0.01F, 0.9F,
                                  "how much nearer or farther a notch of the wheel takes the\n"
                                  "camera, as a share of how far out it is");
const settings::Number kSwing(kSection, "swing", 0.15F, 0.0F, 5.0F,
                              "half-life in seconds of the camera swinging back behind the\n"
                              "character, when asked to by look_behind");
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

const settings::Number kWallRoom(kSection, "wall_room", 0.3F, 0.0F, 2.0F,
                                 "metres the camera keeps clear of walls and the ground, which\n"
                                 "bring it in along its line out from the character");
const settings::Number kWallEase(kSection, "wall_ease", 0.1F, 0.0F, 2.0F,
                                 "half-life in seconds of the camera coming in ahead of a wall\n"
                                 "it is heading for; one that cuts in all the same brings it in\n"
                                 "at once");
const settings::Number kWallRelease(kSection, "wall_release", 0.4F, 0.0F, 5.0F,
                                    "half-life in seconds of the camera going back out as a wall\n"
                                    "lets it");
const settings::Number kWallRiseRoom(kSection, "wall_rise_room", 1.5F, 0.0F, 20.0F,
                                     "metres of room out from the character the camera rises to\n"
                                     "find, when a wall behind the character leaves it less");
const settings::Number kWallRiseMost(kSection, "wall_rise_most", 45.0F, 0.0F, 90.0F,
                                     "the most degrees the camera rises for it");
const settings::Number kWallRiseEase(kSection, "wall_rise_ease", 0.15F, 0.0F, 5.0F,
                                     "half-life in seconds of the camera rising");
const settings::Number
    kWallRiseRelease(kSection, "wall_rise_release", 0.6F, 0.0F, 5.0F,
                     "half-life in seconds of the camera going back down as the\n"
                     "wall lets it");
const settings::Number
    kWallAhead(kSection, "wall_ahead", 0.25F, 0.0F, 2.0F,
               "seconds ahead the camera looks for walls, the character carried\n"
               "on as it is going; 0 not at all");

const settings::Number
    kSteerAgain(kSection, "steer_again", 25.0F, 1.0F, 180.0F,
                "degrees the way the keys or the left stick push must swing\n"
                "before it is taken from the camera afresh; within that, it keeps\n"
                "its way across the ground as the camera turns by itself");

const settings::Section kMapSection("camera_map",
                                    "How the map's camera looks down on the character.");
const settings::Number kMapPitch(kMapSection, "start_pitch", 55.0F, 0.0F, 89.0F,
                                 "degrees above the character that the map's camera starts at");
const settings::Number kMapLowest(kMapSection, "lowest", 15.0F, 0.0F, 89.0F,
                                  "degrees above the character that it can go down to");
const settings::Number kMapHighest(kMapSection, "highest", 89.0F, 0.0F, 89.0F,
                                   "degrees above the character that it can go up to");
const settings::Number kMapDistance(kMapSection, "start_distance", 40.0F, 1.0F, 5000.0F,
                                    "metres out from the character that it starts at");
const settings::Number kMapNearest(kMapSection, "nearest", 10.0F, 1.0F, 5000.0F,
                                   "the nearest the wheel brings it, in metres");
const settings::Number kMapFarthest(kMapSection, "farthest", 400.0F, 1.0F, 5000.0F,
                                    "the farthest the wheel takes it, in metres");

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
const settings::Number
    kOutdoorWalkDistance(kFollowSection, "outdoor_walk_distance", 5.0F, 0.5F, 50.0F,
                         "metres out from the point it aims at, outdoors, standing and\n"
                         "walking");
const settings::Number
    kOutdoorWalkHeight(kFollowSection, "outdoor_walk_height", 0.45F, -2.0F, 3.0F,
                       "metres above the point followed that it aims at, outdoors,\n"
                       "standing and walking: higher puts the character lower in the\n"
                       "view, with more of the sky above it");
const settings::Number
    kOutdoorWalkPitch(kFollowSection, "outdoor_walk_pitch", -3.0F, -30.0F, 30.0F,
                      "degrees added to the camera's pitch outdoors, standing and\n"
                      "walking: below 0 lower, looking more along the ground");
const settings::Number
    kOutdoorWalkWider(kFollowSection, "outdoor_walk_wider", 3.0F, -30.0F, 30.0F,
                      "degrees wider, top to bottom, that the camera sees outdoors,\n"
                      "standing and walking");
const settings::Number
    kOutdoorRunDistance(kFollowSection, "outdoor_run_distance", 6.5F, 0.5F, 50.0F,
                        "metres out from the point it aims at, outdoors, running");
const settings::Number
    kOutdoorRunHeight(kFollowSection, "outdoor_run_height", 0.55F, -2.0F, 3.0F,
                      "metres above the point followed that it aims at, outdoors,\n"
                      "running");
const settings::Number kOutdoorRunPitch(kFollowSection, "outdoor_run_pitch", -5.0F, -30.0F, 30.0F,
                                        "degrees added to the camera's pitch outdoors, running");
const settings::Number
    kOutdoorRunWider(kFollowSection, "outdoor_run_wider", 6.0F, -30.0F, 30.0F,
                     "degrees wider, top to bottom, that the camera sees outdoors,\n"
                     "running");
const settings::Number
    kOutdoorWiden(kFollowSection, "outdoor_widen", 1.5F, 0.0F, 10.0F,
                  "half-life in seconds of going over to the outdoor framings on\n"
                  "stepping outside");
const settings::Number
    kOutdoorNarrow(kFollowSection, "outdoor_narrow", 0.3F, 0.0F, 10.0F,
                   "half-life in seconds of coming back from them on stepping\n"
                   "inside, quick so that the camera is in before the walls are");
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

const settings::Number kSettle(kFollowSection, "settle", 0.25F, 0.0F, 10.0F,
                               "half-life in seconds of the camera settling in behind the\n"
                               "character by itself while it moves or turns and the camera is\n"
                               "left alone; 0 never");
const settings::Number kSettleDelay(kFollowSection, "settle_delay", 0.5F, 0.0F, 60.0F,
                                    "seconds after the player last turned the camera before it\n"
                                    "settles in behind");
const settings::Number
    kSettleWithin(kFollowSection, "settle_within", 170.0F, 0.0F, 180.0F,
                  "degrees from the way the camera looks that the character must\n"
                  "be going for it to settle in behind: going straight at it, it\n"
                  "stays");
const settings::Number
    kSettleSpeed(kFollowSection, "settle_speed", 0.1F, 0.0F, 30.0F,
                 "metres a second the character must be going for the camera to\n"
                 "settle in behind it (turning where it stands settles it too)");
const settings::Number kSettleTurnAround(kFollowSection, "settle_turn_around", 0.6F, 0.0F, 10.0F,
                                         "seconds of going straight at the camera before it turns\n"
                                         "round behind all the same; 0 never");
const settings::Number
    kSettleMost(kFollowSection, "settle_most", 150.0F, 0.0F, 2000.0F,
                "the fastest the camera turns round behind by itself, in degrees\n"
                "a second; 0 no limit");
const settings::Number kSettlePitch(kFollowSection, "settle_pitch", 0.5F, 0.0F, 10.0F,
                                    "half-life in seconds of the camera's pitch settling back to\n"
                                    "camera.start_pitch while the character moves and the camera\n"
                                    "is left alone; 0 never");

const settings::Number kSlope(kFollowSection, "slope", 0.6F, 0.0F, 2.0F,
                              "degrees the camera tilts down for each degree the ground the\n"
                              "character stands on falls away ahead of it, and up for each it\n"
                              "rises");
const settings::Number kSlopeMost(kFollowSection, "slope_most", 25.0F, 0.0F, 60.0F,
                                  "the most degrees the camera tilts for the ground");
const settings::Number kSlopeEase(kFollowSection, "slope_ease", 0.3F, 0.0F, 5.0F,
                                  "half-life in seconds of the camera's tilt following the ground");

// Distance and height in metres, pitch and extra field of view in degrees.
struct Framing {
    float distance = 0.0F;
    float height = 0.0F;
    float pitch = 0.0F;
    float extra_fov = 0.0F;
};

Framing mix_framings(const Framing& from, const Framing& to, float amount) {
    return {
        .distance = ease::mix(from.distance, to.distance, amount),
        .height = ease::mix(from.height, to.height, amount),
        .pitch = ease::mix(from.pitch, to.pitch, amount),
        .extra_fov = ease::mix(from.extra_fov, to.extra_fov, amount),
    };
}

Framing get_framing(float running, float outdoors) {
    const Framing walk{.distance = kWalkDistance.get(), .height = kWalkHeight.get()};
    const Framing run{.distance = kRunDistance.get(), .height = kRunHeight.get()};
    const Framing outdoor_walk{
        .distance = kOutdoorWalkDistance.get(),
        .height = kOutdoorWalkHeight.get(),
        .pitch = kOutdoorWalkPitch.get(),
        .extra_fov = kOutdoorWalkWider.get(),
    };
    const Framing outdoor_run{
        .distance = kOutdoorRunDistance.get(),
        .height = kOutdoorRunHeight.get(),
        .pitch = kOutdoorRunPitch.get(),
        .extra_fov = kOutdoorRunWider.get(),
    };
    return mix_framings(mix_framings(walk, run, running),
                        mix_framings(outdoor_walk, outdoor_run, running), outdoors);
}

// Metres above the feet of the point the camera follows.
constexpr float kPivotHeight = 1.3F;
// Keeps the aim in front of the eye, so the view direction stays precise.
constexpr float kMinAimDistance = 0.5F;
constexpr float kZoomHalfLife = 0.08F;
constexpr float kStickIgnoreSeconds = 0.3F;
constexpr float kMinTurnRate = 10.0F * kDegree;
constexpr float kSettledAngle = 0.5F * kDegree;
// Metres above the foot of a 3 m doorway that the eye must pass between.
constexpr float kAlignHalfLife = 0.15F;
constexpr float kMinEyeHeight = 0.5F;
constexpr float kMaxEyeHeight = 2.5F;
constexpr float kSwingDoneAngle = 2.0e-4F;
constexpr float kMaxOriginDistance = 64.0F;

// To the range -pi to pi.
float wrap_angle(float radians) {
    return std::remainder(radians, 2.0F * std::numbers::pi_v<float>);
}

// 0 for the walking framing, 1 for the running one.
float get_running_blend(float speed) {
    const float from = kRunFrom.get();
    const float full = kRunFull.get();
    if (full <= from) {
        return speed >= full ? 1.0F : 0.0F;
    }
    return ease::ease_in_out((speed - from) / (full - from));
}

float get_ground_speed(const FollowCamera::Subject& subject) {
    return std::hypot(subject.velocity.x, subject.velocity.z);
}

float clamp_pitch(float pitch) {
    const float lowest = std::min(kLowest.get(), kHighest.get()) * kDegree;
    const float highest = std::max(kLowest.get(), kHighest.get()) * kDegree;
    return std::clamp(pitch, lowest, highest);
}

float clamp_zoom(float zoom) {
    const float walk = kWalkDistance.get();
    const float nearest = kNearest.get();
    return std::clamp(zoom, nearest / walk, std::max(nearest, kFarthest.get()) / walk);
}

float get_yaw_behind(world::Vec3 facing) {
    return std::atan2(-facing.x, -facing.z);
}

} // namespace

Rotation convert_drag(bindings::MouseMovement by) {
    const float radians = kMouseTurn.get() * kDegree;
    return {.yaw = -by.x * radians, .pitch = by.y * radians};
}

Rotation convert_push(float right, float up, float seconds) {
    const float length = std::hypot(right, up);
    if (length <= bindings::kStickDeadZone) {
        return {};
    }
    const float past = (length - bindings::kStickDeadZone) / (0.95F - bindings::kStickDeadZone);
    const float amount = std::pow(std::min(1.0F, past), kStickCurve.get());
    const float rate = kStickTurn.get() * kDegree * amount / length;
    const float invert = kStickInvert.get() ? -1.0F : 1.0F;
    return {.yaw = -right * rate * seconds, .pitch = -up * rate * 0.6F * invert * seconds};
}

void MapCamera::open(const world::Position& at, float yaw) {
    aim_ = at;
    yaw_ = yaw;
    if (!pitch_) {
        pitch_ = kMapPitch.get() * kDegree;
    }
    if (!distance_) {
        distance_ = kMapDistance.get();
    }
}

void MapCamera::follow(const world::Position& at) {
    aim_ = at;
}

MapCamera::Shot MapCamera::get_shot() const {
    const float pitch = std::clamp(pitch_.value_or(kMapPitch.get() * kDegree),
                                   kMapLowest.get() * kDegree, kMapHighest.get() * kDegree);
    const float distance =
        std::clamp(distance_.value_or(kMapDistance.get()), kMapNearest.get(), kMapFarthest.get());
    const world::Vec3 out(std::cos(pitch) * std::sin(yaw_), std::sin(pitch),
                          std::cos(pitch) * std::cos(yaw_));
    return {.eye = world::add_offset(aim_, out * distance), .aim = aim_};
}

void MapCamera::rotate_by_stick(float right, float up, float seconds) {
    rotate(convert_push(right, up, seconds));
}

void MapCamera::rotate_by_mouse(bindings::MouseMovement by) {
    rotate(convert_drag(by));
}

void MapCamera::zoom(float notches) {
    distance_ = std::clamp(distance_.value_or(kMapDistance.get()) *
                               std::pow(1.0F - kWheelStep.get(), notches),
                           kMapNearest.get(), kMapFarthest.get());
}

void MapCamera::rotate(Rotation by) {
    yaw_ += by.yaw;
    pitch_ = std::clamp(pitch_.value_or(kMapPitch.get() * kDegree) + by.pitch,
                        kMapLowest.get() * kDegree, kMapHighest.get() * kDegree);
}

void FollowCamera::snap_to(const Subject& subject) {
    forget_walls();
    origin_ = world::add_offset(subject.feet, {0.0F, kPivotHeight, 0.0F});
    last_pivot_ = {};
    east_.reset(0.0F);
    up_.reset(0.0F);
    south_.reset(0.0F);
    last_speed_ = get_ground_speed(subject);
    running_blend_.reset(get_running_blend(last_speed_));
    outdoor_blend_.reset(subject.outdoors ? 1.0F : 0.0F);
    eased_zoom_.reset(zoom_);
    last_zoom_ = zoom_;
    settle_started_ = false;
    last_heading_ = get_yaw_behind(subject.facing);
    slope_tilt_.reset(0.0F);
    slope_tilt_goal_ = 0.0F;
}

void FollowCamera::update(const Subject& subject, float seconds) {
    if (swing_requested_) {
        swing_requested_ = false;
        swinging_ = true;
        swing_yaw_.reset(yaw_);
        swing_pitch_.reset(pitch_);
        swing_yaw_goal_ = yaw_ + wrap_angle(get_yaw_behind(subject.facing) - yaw_);
        swing_pitch_goal_ = clamp_pitch(kStartPitch.get() * kDegree);
        zoom_ = 1.0F;
    }
    stick_ignored_seconds_ = std::max(0.0F, stick_ignored_seconds_ - seconds);
    update_swing(seconds);
    update_tilt(subject, seconds);
    if (!align_with_doorway(subject, seconds)) {
        update_settle(subject, seconds);
    }

    const world::Position pivot = world::add_offset(subject.feet, {0.0F, kPivotHeight, 0.0F});
    world::Vec3 now = world::get_offset(origin_, pivot);
    if (std::hypot(now.x, now.y, now.z) > kMaxOriginDistance) {
        const world::Vec3 shift = world::get_offset(pivot, origin_);
        origin_ = pivot;
        now = {};
        last_pivot_ = last_pivot_ + shift;
        east_.value += shift.x;
        up_.value += shift.y;
        south_.value += shift.z;
    }
    east_.step(last_pivot_.x, now.x, kFollow.get(), seconds);
    up_.step(last_pivot_.y, now.y, kFollowUp.get(), seconds);
    south_.step(last_pivot_.z, now.z, kFollow.get(), seconds);
    last_pivot_ = now;

    const float speed = get_ground_speed(subject);
    running_blend_.step(get_running_blend(last_speed_), get_running_blend(speed), kBlend.get(),
                        seconds);
    const float outdoors = subject.outdoors ? 1.0F : 0.0F;
    outdoor_blend_.step(
        outdoors, outdoors,
        outdoors > outdoor_blend_.value ? kOutdoorWiden.get() : kOutdoorNarrow.get(), seconds);
    last_speed_ = speed;
    eased_zoom_.step(last_zoom_, zoom_, kZoomHalfLife, seconds);
    last_zoom_ = zoom_;
}

FollowCamera::Shot FollowCamera::get_shot() const {
    Shot shot = get_unobstructed_shot();
    if (!wall_origin_) {
        return shot;
    }
    // Move the eye in without changing the view direction, aiming at the point
    // on that line closest to the original aim.
    const world::Vec3 way = world::get_offset(shot.eye, shot.aim);
    const float far = std::sqrt((way.x * way.x) + (way.y * way.y) + (way.z * way.z));
    shot.eye =
        world::add_offset(*wall_origin_, world::get_offset(*wall_origin_, shot.eye) * wall_scale_);
    if (far > 1.0e-3F) {
        const world::Vec3 along = way * (1.0F / far);
        const world::Vec3 to_aim = world::get_offset(shot.eye, shot.aim);
        const float ahead = (to_aim.x * along.x) + (to_aim.y * along.y) + (to_aim.z * along.z);
        shot.aim = world::add_offset(shot.eye, along * std::max(ahead, kMinAimDistance));
    }
    return shot;
}

world::Position FollowCamera::get_pivot(const Subject& subject) {
    return world::add_offset(subject.feet, {0.0F, kPivotHeight, 0.0F});
}

float FollowCamera::get_wall_clearance() {
    return kWallRoom.get();
}

float FollowCamera::get_wall_lookahead() {
    return kWallAhead.get();
}

void FollowCamera::keep_out_of_walls(const world::Position& from, float free, float ahead,
                                     float seconds) {
    const world::Vec3 out = world::get_offset(from, get_unobstructed_shot().eye);
    const float wanted = std::sqrt((out.x * out.x) + (out.y * out.y) + (out.z * out.z));
    const float reach =
        walls_.update(wanted, free, ahead, seconds, kWallEase.get(), kWallRelease.get());
    wall_origin_ = from;
    wall_scale_ = wanted > 1.0e-3F ? std::clamp(reach / wanted, 0.0F, 1.0F) : 1.0F;
}

float FollowCamera::get_raise_clearance() {
    return kWallRiseRoom.get();
}

float FollowCamera::get_max_raise() {
    return kWallRiseMost.get() * kDegree;
}

void FollowCamera::raise(float raised, float seconds) {
    if (seconds <= 0.0F) {
        raised_.reset(raised);
        return;
    }
    raised_.step(raised, raised,
                 raised > raised_.value ? kWallRiseEase.get() : kWallRiseRelease.get(), seconds);
}

void FollowCamera::forget_walls() {
    raised_.reset(0.0F);
    walls_.reset();
    wall_origin_.reset();
    wall_scale_ = 1.0F;
}

FollowCamera::Shot FollowCamera::get_unobstructed_shot() const {
    return get_raised_shot(raised_.value);
}

FollowCamera::Shot FollowCamera::get_raised_shot(float raised) const {
    const Framing frame = get_framing(std::clamp(running_blend_.value, 0.0F, 1.0F),
                                      std::clamp(outdoor_blend_.value, 0.0F, 1.0F));
    const world::Position aim =
        world::add_offset(origin_, {east_.value, up_.value + frame.height, south_.value});
    float pitch = std::clamp(pitch_ + slope_tilt_.value + (frame.pitch * kDegree) + raised,
                             -89.0F * kDegree, 89.0F * kDegree);
    const float distance = frame.distance * eased_zoom_.value;
    if (const float lined = std::clamp(alignment_.value, 0.0F, 1.0F); lined > 0.0F) {
        // Keep the eye low and high enough to fit through the doorway.
        const float above = world::get_offset(doorway_foot_, aim).y;
        const float lowest = std::asin(std::clamp((kMinEyeHeight - above) / distance, -1.0F, 1.0F));
        const float highest =
            std::asin(std::clamp((kMaxEyeHeight - above) / distance, -1.0F, 1.0F));
        pitch = ease::mix(pitch, std::clamp(pitch, lowest, highest), lined);
    }
    const world::Vec3 out(std::cos(pitch) * std::sin(yaw_), std::sin(pitch),
                          std::cos(pitch) * std::cos(yaw_));
    return {
        .eye = world::add_offset(aim, out * distance),
        .aim = aim,
        .extra_fov = frame.extra_fov * kDegree,
    };
}

void FollowCamera::rotate_by_mouse(bindings::MouseMovement by) {
    if (by.x != 0.0F || by.y != 0.0F) {
        rotate(convert_drag(by));
    }
}

void FollowCamera::zoom(float notches) {
    zoom_ = clamp_zoom(zoom_ * std::pow(1.0F - kWheelStep.get(), notches));
}

void FollowCamera::start_swing_behind() {
    swing_requested_ = true;
    stick_ignored_seconds_ = kStickIgnoreSeconds;
}

void FollowCamera::rotate_by_stick(float right, float up, float seconds) {
    if (stick_ignored_seconds_ > 0.0F) {
        return;
    }
    const Rotation by = convert_push(right, up, seconds);
    if (by.yaw != 0.0F || by.pitch != 0.0F) {
        rotate(by);
    }
}

void FollowCamera::snap_behind(world::Vec3 facing) {
    swinging_ = false;
    rotate_to(get_yaw_behind(facing));
    pitch_ = clamp_pitch(kStartPitch.get() * kDegree);
    zoom_ = 1.0F;
}

void FollowCamera::snap_to_yaw(float yaw) {
    swinging_ = false;
    rotate_to(yaw);
}

void FollowCamera::pin_to(float yaw, float pitch, float distance) {
    swinging_ = false;
    rotate_to(yaw);
    pitch_ = clamp_pitch(pitch);
    zoom_ = clamp_zoom(distance / kWalkDistance.get());
    pinned_ = true;
}

void FollowCamera::move_through(const world::Portal& portal) {
    forget_walls();
    const auto turned = [&](world::Vec3 v) {
        return world::rotate_quarters(v, portal.quarter_turns);
    };
    origin_ = world::get_exit_position(portal, origin_);
    doorway_foot_ = world::get_exit_position(portal, doorway_foot_);
    last_pivot_ = turned(last_pivot_);
    const world::Vec3 value = turned({east_.value, up_.value, south_.value});
    const world::Vec3 speed = turned({east_.speed, up_.speed, south_.speed});
    east_ = {.value = value.x, .speed = speed.x};
    up_ = {.value = value.y, .speed = speed.y};
    south_ = {.value = value.z, .speed = speed.z};
    // A quarter turn from east to south turns the yaw a quarter turn back.
    // Turning total_rotation_ too keeps the player's push direction.
    const float by =
        -0.5F * std::numbers::pi_v<float> * static_cast<float>(portal.quarter_turns % 4U);
    yaw_ = wrap_angle(yaw_ + by);
    total_rotation_ += by;
    last_heading_ = wrap_angle(last_heading_ + by);
    swing_yaw_.value += by;
    swing_yaw_goal_ += by;
    settle_started_ = false;
}

void FollowCamera::rotate(Rotation by) {
    swinging_ = false;
    pinned_ = false;
    rotate_to(yaw_ + by.yaw);
    pitch_ = clamp_pitch(pitch_ + by.pitch);
}

void FollowCamera::rotate_to(float yaw) {
    total_rotation_ += wrap_angle(yaw - yaw_);
    yaw_ = wrap_angle(yaw);
    rotated_ = true;
}

void FollowCamera::update_swing(float seconds) {
    if (!swinging_) {
        return;
    }
    swing_yaw_.step(swing_yaw_goal_, swing_yaw_goal_, kSwing.get(), seconds);
    swing_pitch_.step(swing_pitch_goal_, swing_pitch_goal_, kSwing.get(), seconds);
    rotate_to(swing_yaw_.value);
    pitch_ = clamp_pitch(swing_pitch_.value);
    if (std::abs(swing_yaw_.value - swing_yaw_goal_) < kSwingDoneAngle &&
        std::abs(swing_pitch_.value - swing_pitch_goal_) < kSwingDoneAngle) {
        swinging_ = false;
    }
}

void FollowCamera::update_tilt(const Subject& subject, float seconds) {
    float goal = slope_tilt_goal_;
    if (subject.ground_up && subject.ground_up->y > 1.0e-3F) {
        const world::Vec3 up = *subject.ground_up;
        // Metres of rise per metre ahead.
        const float rise = ((up.x * std::sin(yaw_)) + (up.z * std::cos(yaw_))) / up.y;
        const float most = kSlopeMost.get() * kDegree;
        goal = std::clamp(-kSlope.get() * std::atan(rise), -most, most);
    }
    slope_tilt_.step(slope_tilt_goal_, goal, kSlopeEase.get(), seconds);
    slope_tilt_goal_ = goal;
}

bool FollowCamera::align_with_doorway(const Subject& subject, float seconds) {
    const bool lining = subject.doorway.has_value() && !pinned_;
    const float lined = lining ? 1.0F : 0.0F;
    alignment_.step(lined, lined, kAlignHalfLife, seconds);
    if (!lining) {
        return false;
    }
    doorway_foot_ = subject.doorway->foot;
    const world::Vec3 way = subject.doorway->way;
    const float off = wrap_angle(std::atan2(-way.x, -way.z) - yaw_);
    yaw_ = wrap_angle(yaw_ + off - ease::ease_toward(off, 0.0F, kAlignHalfLife, seconds));
    rotated_ = false;
    settle_started_ = false;
    return true;
}

void FollowCamera::update_settle(const Subject& subject, float seconds) {
    const float going = get_yaw_behind(subject.facing);
    const bool turning = std::abs(wrap_angle(going - last_heading_)) > kMinTurnRate * seconds;
    last_heading_ = going;

    const bool held = rotated_ || swinging_ || pinned_;
    rotated_ = false;
    if (held || !settle_started_) {
        settle_yaw_.reset(yaw_);
        settle_yaw_goal_ = yaw_;
        settle_pitch_.reset(pitch_);
        settle_pitch_goal_ = pitch_;
        settle_started_ = true;
        if (held) {
            untouched_seconds_ = 0.0F;
            approaching_seconds_ = 0.0F;
            finishing_ = false;
            return;
        }
    }
    untouched_seconds_ += seconds;
    const bool fast = get_ground_speed(subject) > kSettleSpeed.get();
    bool moving = untouched_seconds_ >= kSettleDelay.get() && (fast || turning);

    const float off = wrap_angle(going - settle_yaw_.value);
    const float pitch_off = clamp_pitch(kStartPitch.get() * kDegree) - settle_pitch_.value;
    if (std::abs(off) < kSettledAngle &&
        (kSettlePitch.get() <= 0.0F || std::abs(pitch_off) < kSettledAngle)) {
        finishing_ = false;
    }
    moving = moving || finishing_;
    const float turn_around = kSettleTurnAround.get();
    const bool towards = std::abs(off) > kSettleWithin.get() * kDegree;
    approaching_seconds_ = moving && towards ? approaching_seconds_ + seconds : 0.0F;
    const bool waits = towards && turn_around > 0.0F;
    const bool settling = kSettle.get() > 0.0F && moving &&
                          (!towards || (waits && approaching_seconds_ >= turn_around));
    if (settling) {
        finishing_ = true;
    } else if (finishing_ && !waits) {
        finishing_ = false;
    }

    const float goal = settling ? settle_yaw_.value + off : settle_yaw_.value;
    const float was = settle_yaw_.value;
    settle_yaw_.step(settle_yaw_goal_, goal, std::max(kSettle.get(), 1.0e-3F), seconds);
    settle_yaw_goal_ = goal;
    // Limit the speed, which only matters after a sudden change of direction.
    if (const float most = kSettleMost.get() * kDegree; most > 0.0F) {
        settle_yaw_.value =
            was + std::clamp(settle_yaw_.value - was, -most * seconds, most * seconds);
        settle_yaw_.speed = std::clamp(settle_yaw_.speed, -most, most);
    }
    const float round = wrap_angle(settle_yaw_.value) - settle_yaw_.value;
    settle_yaw_.value += round;
    settle_yaw_goal_ += round;

    const float pitch_goal = kSettlePitch.get() > 0.0F && moving
                                 ? clamp_pitch(kStartPitch.get() * kDegree)
                                 : settle_pitch_.value;
    settle_pitch_.step(settle_pitch_goal_, pitch_goal, std::max(kSettlePitch.get(), 1.0e-3F),
                       seconds);
    settle_pitch_goal_ = pitch_goal;

    yaw_ = settle_yaw_.value;
    pitch_ = clamp_pitch(settle_pitch_.value);
}

world::Vec3 Steering::steer(float right, float forward, float yaw, float turned) {
    const float length = std::hypot(right, forward);
    if (length == 0.0F) {
        steering_ = false;
        return {};
    }
    // 0 is straight ahead and a right turn is negative.
    const float angle = std::atan2(-right, forward);
    if (!steering_ || std::abs(wrap_angle(angle - start_angle_)) > kSteerAgain.get() * kDegree) {
        steering_ = true;
        start_direction_ = yaw + angle;
        start_rotation_ = turned;
        start_angle_ = angle;
    }
    const float way =
        start_direction_ + (turned - start_rotation_) + wrap_angle(angle - start_angle_);
    return world::Vec3(-std::sin(way), 0.0F, -std::cos(way)) * length;
}

} // namespace client
