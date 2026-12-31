#include "client/camera.h"

#include "client/lying_objects.h"
#include "settings/settings.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr float kDegree = std::numbers::pi_v<float> / 180.0F;

const settings::Section kSection("camera",
                                 "How the player turns the camera and moves it in and out.");
const settings::Number kMouseTurn(kSection, "mouse_turn", 0.1F, 0.001F, 5.0F,
                                  "degrees the camera turns for each pixel of mouse movement");
const settings::Number kStickTurn(kSection, "stick_turn", 150.0F, 1.0F, 1000.0F,
                                  "how fast the right stick turns the camera at full push, in\n"
                                  "degrees a second (0.6 of that up and down)");
const settings::Number kStickCurve(kSection, "stick_curve", 1.8F, 1.0F, 4.0F,
                                   "how the right stick's speed grows as it is pushed: 1 is even,\n"
                                   "and higher values are slower near the middle, for fine aim");
const settings::Boolean kStickInvert(kSection, "stick_invert", false,
                                     "push the right stick up to look down");
const settings::Number kWheelStep(kSection, "wheel_step", 0.15F, 0.01F, 0.9F,
                                  "how far one notch of the wheel moves the camera, as a share of\n"
                                  "its distance");
const settings::Number kSwing(kSection, "swing", 0.15F, 0.0F, 5.0F,
                              "how fast reset_camera swings the camera behind the character:\n"
                              "half-life in seconds");
const settings::Number kStartPitch(kSection, "start_pitch", 10.0F, -89.0F, 89.0F,
                                   "the camera's starting angle above the character, in degrees;\n"
                                   "reset_camera returns to it");
const settings::Number kLowest(kSection, "lowest", -30.0F, -89.0F, 89.0F,
                               "the camera's lowest angle above the character, in degrees");
const settings::Number kHighest(kSection, "highest", 80.0F, -89.0F, 89.0F,
                                "the camera's highest angle above the character, in degrees");
const settings::Number kNearest(kSection, "nearest", 1.0F, 0.1F, 100.0F,
                                "the closest the wheel can bring the camera, in metres, with the\n"
                                "character standing still");
const settings::Number kFarthest(kSection, "farthest", 15.0F, 0.1F, 500.0F,
                                 "the furthest the wheel can move the camera, in metres, with the\n"
                                 "character standing still");

const settings::Number kWallRoom(kSection, "wall_room", 0.3F, 0.0F, 2.0F,
                                 "how far the camera stays from walls and the ground, in metres");
const settings::Number kWallEase(kSection, "wall_ease", 0.3F, 0.0F, 2.0F,
                                 "how fast the camera moves in before it reaches a wall:\n"
                                 "half-life in seconds; if a wall is suddenly in the way, the\n"
                                 "camera moves in at once");
const settings::Number
    kWallRelease(kSection, "wall_release", 0.4F, 0.0F, 5.0F,
                 "how fast the camera moves back out after a wall: half-life in\n"
                 "seconds");
const settings::Number kWallAhead(kSection, "wall_ahead", 0.5F, 0.0F, 2.0F,
                                  "how many seconds ahead the camera looks for walls in the\n"
                                  "character's path; 0 turns this off");
const settings::Section kMapSection("camera_map", "The camera of the map view.");
const settings::Number kMapPitch(kMapSection, "start_pitch", 55.0F, 0.0F, 89.0F,
                                 "the map camera's starting angle above the character, in degrees");
const settings::Number kMapLowest(kMapSection, "lowest", 15.0F, 0.0F, 89.0F,
                                  "the map camera's lowest angle, in degrees");
const settings::Number kMapHighest(kMapSection, "highest", 89.0F, 0.0F, 89.0F,
                                   "the map camera's highest angle, in degrees");
const settings::Number kMapDistance(kMapSection, "start_distance", 40.0F, 1.0F, 5000.0F,
                                    "the map camera's starting distance, in metres");
const settings::Number kMapNearest(kMapSection, "nearest", 10.0F, 1.0F, 5000.0F,
                                   "the closest the wheel can bring the map camera, in metres");
const settings::Number kMapFarthest(kMapSection, "farthest", 400.0F, 1.0F, 5000.0F,
                                    "the furthest the wheel can move the map camera, in metres");

const settings::Section
    kFollowSection("camera_follow",
                   "How the camera frames and follows the character. Walking and running\n"
                   "have their own framing, blended by speed.");
const settings::Number kWalkDistance(kFollowSection, "walk_distance", 3.0F, 0.5F, 50.0F,
                                     "the camera's distance when standing or walking, in metres");
const settings::Number kWalkHeight(kFollowSection, "walk_height", 0.25F, -2.0F, 3.0F,
                                   "how far the camera aims above the followed point, which is\n"
                                   "1.3 m up the character, when standing or walking, in metres");
const settings::Number kRunDistance(kFollowSection, "run_distance", 3.8F, 0.5F, 50.0F,
                                    "the camera's distance when running, in metres");
const settings::Number kRunHeight(kFollowSection, "run_height", 0.3F, -2.0F, 3.0F,
                                  "how far the camera aims above the followed point when running,\n"
                                  "in metres");
const settings::Number
    kOutdoorWalkDistance(kFollowSection, "outdoor_walk_distance", 5.0F, 0.5F, 50.0F,
                         "the camera's distance when standing or walking outdoors, in\n"
                         "metres");
const settings::Number
    kOutdoorWalkHeight(kFollowSection, "outdoor_walk_height", 0.45F, -2.0F, 3.0F,
                       "how far the camera aims above the followed point when standing\n"
                       "or walking outdoors, in metres; higher values put the character\n"
                       "lower in the picture, with more sky");
const settings::Number
    kOutdoorWalkPitch(kFollowSection, "outdoor_walk_pitch", -3.0F, -30.0F, 30.0F,
                      "degrees added to the camera's angle when standing or walking\n"
                      "outdoors; below 0 it looks more along the ground");
const settings::Number
    kOutdoorWalkWider(kFollowSection, "outdoor_walk_wider", 3.0F, -30.0F, 30.0F,
                      "degrees added to the vertical field of view when standing or\n"
                      "walking outdoors");
const settings::Number
    kOutdoorRunDistance(kFollowSection, "outdoor_run_distance", 6.5F, 0.5F, 50.0F,
                        "the camera's distance when running outdoors, in metres");
const settings::Number
    kOutdoorRunHeight(kFollowSection, "outdoor_run_height", 0.55F, -2.0F, 3.0F,
                      "how far the camera aims above the followed point when running\n"
                      "outdoors, in metres");
const settings::Number
    kOutdoorRunPitch(kFollowSection, "outdoor_run_pitch", -5.0F, -30.0F, 30.0F,
                     "degrees added to the camera's angle when running outdoors");
const settings::Number kOutdoorRunWider(kFollowSection, "outdoor_run_wider", 6.0F, -30.0F, 30.0F,
                                        "degrees added to the vertical field of view when running\n"
                                        "outdoors");
const settings::Number
    kOutdoorWiden(kFollowSection, "outdoor_widen", 1.5F, 0.0F, 10.0F,
                  "how fast the framing changes when the character goes outdoors:\n"
                  "half-life in seconds");
const settings::Number
    kOutdoorNarrow(kFollowSection, "outdoor_narrow", 0.3F, 0.0F, 10.0F,
                   "how fast the framing changes when the character goes indoors:\n"
                   "half-life in seconds; short, so that the camera is in before\n"
                   "the walls are");
const settings::Number kRunFrom(kFollowSection, "run_from", 3.3F, 0.0F, 30.0F,
                                "the framing for walking is used up to this speed, in metres a\n"
                                "second");
const settings::Number kRunFull(kFollowSection, "run_full", 6.0F, 0.0F, 30.0F,
                                "the framing for running is used from this speed, in metres a\n"
                                "second");
const settings::Number kBlend(kFollowSection, "blend", 0.4F, 0.0F, 5.0F,
                              "how fast the framing changes between walking and running:\n"
                              "half-life in seconds");
const settings::Number kFollow(kFollowSection, "follow", 0.15F, 0.0F, 5.0F,
                               "how fast the camera follows the character across the ground:\n"
                               "half-life in seconds");
const settings::Number kFollowUp(kFollowSection, "follow_up", 0.2F, 0.0F, 5.0F,
                                 "how fast the camera follows the character up and down:\n"
                                 "half-life in seconds");

const settings::Number kTow(kFollowSection, "tow", 1.0F, 0.0F, 5.0F,
                            "how much the character tows the camera round, like a trailer: 1 is\n"
                            "as if on a string as long as the camera's distance, 2 as if on one\n"
                            "half as long, which turns it twice as fast, and 0 turns this off");
const settings::Number kSettle(kFollowSection, "settle", 0.8F, 0.0F, 10.0F,
                               "how fast the camera turns behind a moving character by itself,\n"
                               "besides the towing: half-life in seconds; 0 turns this off");
const settings::Number
    kSettleDelay(kFollowSection, "settle_delay", 0.5F, 0.0F, 60.0F,
                 "how many seconds after the player turned the camera it may turn\n"
                 "by itself again");
const settings::Number
    kSettleWithin(kFollowSection, "settle_within", 170.0F, 0.0F, 180.0F,
                  "the camera turns by itself only while the character moves\n"
                  "within this many degrees of the way the camera looks; walking\n"
                  "straight at the camera does not turn it");
const settings::Number
    kSettleSpeed(kFollowSection, "settle_speed", 0.1F, 0.0F, 30.0F,
                 "the camera turns by itself only above this speed, in metres a\n"
                 "second, or when the character turns on the spot");
const settings::Number
    kSettleTurnAround(kFollowSection, "settle_turn_around", 0.6F, 0.0F, 10.0F,
                      "the camera turns round after the character has walked straight\n"
                      "at it for this many seconds; 0 turns this off");
const settings::Number kSettleMost(kFollowSection, "settle_most", 90.0F, 0.0F, 2000.0F,
                                   "the fastest the camera turns besides the towing, in degrees a\n"
                                   "second; 0 for no limit");
const settings::Number
    kSettlePitch(kFollowSection, "settle_pitch", 0.5F, 0.0F, 10.0F,
                 "how fast the camera's angle returns to camera.start_pitch while\n"
                 "the character moves: half-life in seconds; 0 turns this off");

const settings::Number kSlope(kFollowSection, "slope", 0.6F, 0.0F, 2.0F,
                              "how much the camera tilts with the slope ahead of the\n"
                              "character, in degrees for each degree of slope");
const settings::Number kSlopeMost(kFollowSection, "slope_most", 25.0F, 0.0F, 60.0F,
                                  "how far the camera can tilt for a slope, in degrees");
const settings::Number kSlopeEase(kFollowSection, "slope_ease", 0.3F, 0.0F, 5.0F,
                                  "how fast the camera's tilt follows the slope: half-life in\n"
                                  "seconds");

const settings::Number kPortalLevel(kFollowSection, "portal_level", 0.25F, 0.0F, 5.0F,
                                    "how fast the view gets level again after a tilted portal:\n"
                                    "half-life in seconds");

// Distance and height in metres, pitch and extra field of view in radians.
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
        .pitch = kOutdoorWalkPitch.get() * kDegree,
        .extra_fov = kOutdoorWalkWider.get() * kDegree,
    };
    const Framing outdoor_run{
        .distance = kOutdoorRunDistance.get(),
        .height = kOutdoorRunHeight.get(),
        .pitch = kOutdoorRunPitch.get() * kDegree,
        .extra_fov = kOutdoorRunWider.get() * kDegree,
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
constexpr float kAlignHalfLife = 0.15F;
constexpr float kPassHalfLife = 0.35F;
constexpr float kReturnHalfLife = 0.4F;
// The towing starts again this gently after the player turned the camera.
constexpr float kTowHalfLife = 0.3F;
// The eye goes through a doorway up to this far above or below its middle, in metres.
constexpr float kMaxEyeOffset = 1.0F;
// Ways through that go up or down more steeply than this are holes, and not doorways that
// one walks into. It is the sine of the angle.
constexpr float kSteep = 0.7F;
constexpr float kMaxPassPitch = 80.0F * kDegree;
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

bool is_steep(world::Vec3 way) {
    return std::abs(way.y) > kSteep;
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
    origin_ = get_pivot(subject);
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
    tilt_left_.reset(0.0F);
    forget_walls();
    strayed_east_.reset(0.0F);
    strayed_up_.reset(0.0F);
    strayed_south_.reset(0.0F);
}

void FollowCamera::update(const Subject& subject, const Elapsed& elapsed) {
    const float seconds = elapsed.game;
    if (swing_requested_) {
        swing_requested_ = false;
        swinging_ = true;
        swing_yaw_.reset(yaw_);
        swing_pitch_.reset(pitch_);
        swing_yaw_goal_ = yaw_ + wrap_angle(get_yaw_behind(subject.facing) - yaw_);
        swing_pitch_goal_ = clamp_pitch(kStartPitch.get() * kDegree);
        zoom_ = 1.0F;
    }
    stick_ignored_seconds_ = std::max(0.0F, stick_ignored_seconds_ - elapsed.real);
    update_swing(elapsed.real);
    update_tilt(subject, seconds);
    if (!align_with_doorway(subject, seconds)) {
        update_settle(subject, seconds);
    }
    world::Vec3 aim_before(east_.value, 0.0F, south_.value);

    tilt_left_.step(0.0F, 0.0F, kPortalLevel.get(), seconds);

    const world::Position pivot = get_pivot(subject);
    world::Vec3 now = world::get_offset(origin_, pivot);
    if (std::hypot(now.x, now.y, now.z) > kMaxOriginDistance) {
        const world::Vec3 shift = world::get_offset(pivot, origin_);
        origin_ = pivot;
        now = {};
        last_pivot_ = last_pivot_ + shift;
        east_.value += shift.x;
        up_.value += shift.y;
        south_.value += shift.z;
        aim_before = aim_before + world::Vec3(shift.x, 0.0F, shift.z);
    }
    east_.step(last_pivot_.x, now.x, kFollow.get(), seconds);
    up_.step(last_pivot_.y, now.y, kFollowUp.get(), seconds);
    south_.step(last_pivot_.z, now.z, kFollow.get(), seconds);
    last_pivot_ = now;
    rotate_by_tow(world::Vec3(east_.value, 0.0F, south_.value) - aim_before, seconds);

    const float speed = get_ground_speed(subject);
    running_blend_.step(get_running_blend(last_speed_), get_running_blend(speed), kBlend.get(),
                        seconds);
    const float outdoors = subject.outdoors ? 1.0F : 0.0F;
    outdoor_blend_.step(
        outdoors, outdoors,
        outdoors > outdoor_blend_.value ? kOutdoorWiden.get() : kOutdoorNarrow.get(), seconds);
    last_speed_ = speed;
    eased_zoom_.step(last_zoom_, zoom_, kZoomHalfLife, elapsed.real);
    last_zoom_ = zoom_;
    const bool aligning = subject.doorway.has_value() && !pinned_;
    if (aligning && (!was_aligning_ || !subject.doorway->is_crossed)) {
        pass_pitch_ = find_pass_pitch();
    }
    was_aligning_ = aligning;
}

// Moves the eye without changing the view's direction, and aims at the point on
// that line closest to the usual aim.
FollowCamera::Shot FollowCamera::get_shot() const {
    const Shot usual = get_usual_shot();
    Shot shot = usual;
    shot.eye = get_unobstructed_eye();
    if (wall_origin_) {
        shot.eye = world::add_offset(*wall_origin_,
                                     world::get_offset(*wall_origin_, shot.eye) * wall_scale_);
    }
    const world::Vec3 way = world::get_offset(usual.eye, usual.aim);
    const float far = std::hypot(way.x, way.y, way.z);
    if (far > 1.0e-3F) {
        const world::Vec3 along = way * (1.0F / far);
        const world::Vec3 to_aim = world::get_offset(shot.eye, usual.aim);
        const float ahead = (to_aim.x * along.x) + (to_aim.y * along.y) + (to_aim.z * along.z);
        shot.aim = world::add_offset(shot.eye, along * std::max(ahead, kMinAimDistance));
    }
    return shot;
}

world::Position FollowCamera::get_unobstructed_eye() const {
    return world::add_offset(get_usual_shot().eye,
                             {strayed_east_.value, strayed_up_.value, strayed_south_.value});
}

world::Position FollowCamera::get_pivot(const Subject& subject) {
    return world::add_offset(subject.feet, subject.up * kPivotHeight);
}

world::Orientation FollowCamera::get_tilt() const {
    const float left = std::clamp(tilt_left_.value, 0.0F, 1.0F);
    return left > 0.0F ? interpolate_orientation({}, tilt_, left) : world::Orientation();
}

float FollowCamera::get_wall_clearance() {
    return kWallRoom.get();
}

float FollowCamera::get_wall_lookahead() {
    return kWallAhead.get();
}

void FollowCamera::keep_out_of_walls(const world::Position& from, float free, float ahead,
                                     float seconds) {
    const world::Vec3 out = world::get_offset(from, get_unobstructed_eye());
    const float wanted = std::hypot(out.x, out.y, out.z);
    const float reach =
        walls_.update(wanted, free, ahead, seconds, kWallEase.get(), kWallRelease.get());
    wall_origin_ = from;
    wall_scale_ = wanted > 1.0e-3F ? std::clamp(reach / wanted, 0.0F, 1.0F) : 1.0F;
    finish_move(seconds);
}

void FollowCamera::forget_walls() {
    walls_.reset();
    wall_origin_.reset();
    wall_scale_ = 1.0F;
}

// This follows the eye in the world, because the character may walk back while
// the camera is on its way.
void FollowCamera::move_through_doorway(const world::Position& goal, float seconds) {
    if (seconds <= 0.0F) {
        return;
    }
    forget_walls();
    const world::Position usual = get_usual_shot().eye;
    const world::Vec3 left = world::get_offset(usual, goal);
    const world::Vec3 now = world::get_offset(usual, last_eye_);
    const auto pull = [&](ease::Spring& strayed, float from, float speed, float to) {
        ease::Spring eye{.value = from, .speed = speed};
        eye.step(to, to, kPassHalfLife, seconds);
        strayed = {.value = eye.value, .speed = (eye.value - strayed.value) / seconds};
    };
    pull(strayed_east_, now.x, eye_speed_.x, left.x);
    pull(strayed_up_, now.y, eye_speed_.y, left.y);
    pull(strayed_south_, now.z, eye_speed_.z, left.z);
    finish_move(seconds);
}

void FollowCamera::move_back_from_doorway(float seconds) {
    for (ease::Spring* strayed : {&strayed_east_, &strayed_up_, &strayed_south_}) {
        strayed->step(0.0F, 0.0F, kReturnHalfLife, seconds);
    }
}

void FollowCamera::finish_move(float seconds) {
    const world::Position eye = get_shot().eye;
    eye_speed_ =
        seconds > 0.0F ? world::get_offset(last_eye_, eye) * (1.0F / seconds) : world::Vec3();
    last_eye_ = eye;
}

world::Position FollowCamera::get_aim(float height) const {
    return world::add_offset(origin_, {east_.value, up_.value + height, south_.value});
}

float FollowCamera::get_pitch_with_slope(float extra) const {
    return std::clamp(pitch_ + slope_tilt_.value + extra, -89.0F * kDegree, 89.0F * kDegree);
}

// Keeps the eye low and high enough to fit through a doorway, or looks into a hole.
float FollowCamera::find_pass_pitch() const {
    if (is_steep(doorway_.way)) {
        return std::clamp(std::asin(std::clamp(-doorway_.way.y, -1.0F, 1.0F)), -kMaxPassPitch,
                          kMaxPassPitch);
    }
    const Framing frame = get_framing(std::clamp(running_blend_.value, 0.0F, 1.0F),
                                      std::clamp(outdoor_blend_.value, 0.0F, 1.0F));
    const float above = world::get_offset(doorway_.middle, get_aim(frame.height)).y;
    const auto find_pitch = [&](float height) {
        return std::asin(
            std::clamp((height - above) / (frame.distance * eased_zoom_.value), -1.0F, 1.0F));
    };
    return std::clamp(get_pitch_with_slope(frame.pitch), find_pitch(-kMaxEyeOffset),
                      find_pitch(kMaxEyeOffset));
}

FollowCamera::Shot FollowCamera::get_usual_shot() const {
    const Framing frame = get_framing(std::clamp(running_blend_.value, 0.0F, 1.0F),
                                      std::clamp(outdoor_blend_.value, 0.0F, 1.0F));
    const world::Position aim = get_aim(frame.height);
    const float distance = frame.distance * eased_zoom_.value;
    const float pitch = ease::mix(get_pitch_with_slope(frame.pitch), pass_pitch_,
                                  std::clamp(alignment_.value, 0.0F, 1.0F));
    const world::Vec3 out(std::cos(pitch) * std::sin(yaw_), std::sin(pitch),
                          std::cos(pitch) * std::cos(yaw_));
    const world::Orientation tilt = get_tilt();
    return {
        .eye = world::add_offset(aim, world::rotate(tilt, out * distance)),
        .aim = aim,
        .up = world::rotate(tilt, {0.0F, 1.0F, 0.0F}),
        .extra_fov = frame.extra_fov,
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

void FollowCamera::pin_to(float yaw, float pitch, float distance) {
    swinging_ = false;
    rotate_to(yaw);
    pitch_ = clamp_pitch(pitch);
    zoom_ = clamp_zoom(distance / kWalkDistance.get());
    pinned_ = true;
}

bool FollowCamera::is_hole(const world::Portal& portal) {
    return is_steep(world::get_forward(portal.orientation));
}

// Through a hole in the floor, it is the way out.
float FollowCamera::rotate_yaw(const world::Portal& portal, world::Vec3 way, float yaw) {
    constexpr float kLevelEnough = 0.3F;
    const auto measure_level = [](world::Vec3 v) { return std::hypot(v.x, v.z); };
    world::Vec3 look = world::rotate(portal.turn, {-std::sin(yaw), 0.0F, -std::cos(yaw)});
    if (is_steep(way) || measure_level(look) < kLevelEnough) {
        const world::Vec3 out = world::rotate(portal.turn, way);
        look = measure_level(out) >= kLevelEnough ? out : look;
    }
    return measure_level(look) > 1.0e-3F ? get_yaw_behind(look) : yaw;
}

void FollowCamera::move_through(const world::Portal& portal, world::Vec3 way) {
    // Its own yaw and pitch cannot roll, so `tilt_` gets whatever they leave.
    const auto find_view = [](const Shot& shot) {
        return world::make_orientation_along(world::get_offset(shot.eye, shot.aim));
    };
    const world::Orientation tilt = get_tilt();
    const Shot shot = get_usual_shot();
    const world::Vec3 look = world::rotate_back(tilt, world::get_offset(shot.eye, shot.aim));
    const world::Orientation view = portal.turn * tilt * world::make_orientation_along(look);
    const world::Position eye = world::get_exit_position(portal, get_unobstructed_eye());

    const auto turned = [&](world::Vec3 v) { return world::rotate(portal.turn, v); };
    origin_ = world::get_exit_position(portal, origin_);
    last_pivot_ = turned(last_pivot_);
    const auto turn = [&](ease::Spring& east, ease::Spring& up, ease::Spring& south) {
        const world::Vec3 value = turned({east.value, up.value, south.value});
        const world::Vec3 speed = turned({east.speed, up.speed, south.speed});
        east = {.value = value.x, .speed = speed.x};
        up = {.value = value.y, .speed = speed.y};
        south = {.value = value.z, .speed = speed.z};
    };
    turn(east_, up_, south_);
    turn(strayed_east_, strayed_up_, strayed_south_);
    last_eye_ = world::get_exit_position(portal, last_eye_);
    eye_speed_ = turned(eye_speed_);
    // Turning total_rotation_ too keeps the player's push direction.
    const float by = wrap_angle(rotate_yaw(portal, way, yaw_) - yaw_);
    yaw_ = wrap_angle(yaw_ + by);
    total_rotation_ += by;
    last_heading_ = wrap_angle(last_heading_ + by);
    swing_yaw_.value += by;
    swing_yaw_goal_ += by;
    settle_started_ = false;
    doorway_ = {
        .middle = world::get_exit_position(portal, doorway_.middle),
        .way = turned(way),
    };
    if (is_steep(way) || is_steep(doorway_.way)) {
        alignment_.reset(0.0F);
    }

    tilt_left_.reset(0.0F);
    tilt_ = view * world::invert(find_view(get_usual_shot()));
    tilt_left_.reset(1.0F);
    const world::Vec3 strayed = world::get_offset(get_usual_shot().eye, eye);
    strayed_east_.value = strayed.x;
    strayed_up_.value = strayed.y;
    strayed_south_.value = strayed.z;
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
    doorway_ = *subject.doorway;
    if (!is_steep(doorway_.way)) {
        const float off = wrap_angle(get_yaw_behind(doorway_.way) - yaw_);
        yaw_ = wrap_angle(yaw_ + off - ease::ease_toward(off, 0.0F, kAlignHalfLife, seconds));
    }
    rotated_ = false;
    settle_started_ = false;
    return true;
}

// Turns the camera as if the aim, which moved by `moved`, pulled it on a string.
void FollowCamera::rotate_by_tow(world::Vec3 moved, float seconds) {
    const bool free = settle_started_ && untouched_seconds_ >= kSettleDelay.get();
    towed_.step(free ? 1.0F : 0.0F, free ? 1.0F : 0.0F, kTowHalfLife, seconds);
    if (!free) {
        towed_.reset(0.0F);
        return;
    }
    const float distance = get_framing(running_blend_.value, outdoor_blend_.value).distance;
    const world::Vec3 string(std::sin(yaw_) * distance, 0.0F, std::cos(yaw_) * distance);
    const world::Vec3 pulled = string - moved;
    const float by = wrap_angle(std::atan2(pulled.x, pulled.z) - yaw_) * kTow.get() * towed_.value;
    yaw_ = wrap_angle(yaw_ + by);
    settle_yaw_.value += by;
    settle_yaw_goal_ += by;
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

} // namespace client
