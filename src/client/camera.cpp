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

// How the camera frames the character: how far out it is, in metres, how
// high above the point followed it aims, in metres, and in degrees what is
// added to its pitch and how much wider it sees.
struct Framing {
    float distance = 0.0F;
    float height = 0.0F;
    float pitch = 0.0F;
    float wider = 0.0F;
};

Framing mixed(const Framing& from, const Framing& to, float amount) {
    return {
        .distance = ease::mix(from.distance, to.distance, amount),
        .height = ease::mix(from.height, to.height, amount),
        .pitch = ease::mix(from.pitch, to.pitch, amount),
        .wider = ease::mix(from.wider, to.wider, amount),
    };
}

// The framing that far over to running, from 0 to 1, and to outdoors.
Framing framing(float running, float outdoors) {
    const Framing walk{.distance = kWalkDistance.get(), .height = kWalkHeight.get()};
    const Framing run{.distance = kRunDistance.get(), .height = kRunHeight.get()};
    const Framing outdoor_walk{
        .distance = kOutdoorWalkDistance.get(),
        .height = kOutdoorWalkHeight.get(),
        .pitch = kOutdoorWalkPitch.get(),
        .wider = kOutdoorWalkWider.get(),
    };
    const Framing outdoor_run{
        .distance = kOutdoorRunDistance.get(),
        .height = kOutdoorRunHeight.get(),
        .pitch = kOutdoorRunPitch.get(),
        .wider = kOutdoorRunWider.get(),
    };
    return mixed(mixed(walk, run, running), mixed(outdoor_walk, outdoor_run, running), outdoors);
}

// The point on the character that the camera follows is this far above its
// feet, in metres: as bzr's is 1.5 m up a character of about 1.8 m.
constexpr float kPivot = 1.3F;
// Brought in by a wall, the camera looks at a point at least this far in
// front of it, in metres: so that which way it looks is kept, as a look
// recorded to within a few millimetres.
constexpr float kHeldAhead = 0.5F;
// Half-life, in seconds, of the camera going nearer or farther on the wheel.
constexpr float kZoomHalfLife = 0.08F;
// Seconds the right stick is left alone after it is clicked in.
constexpr float kClickRest = 0.3F;
// A press of the right mouse button shorter than this, in seconds, that
// moves the mouse fewer pixels than this, is a click, not a drag.
constexpr double kClickLongest = 0.3;
constexpr float kClickFarthest = 4.0F;
// Radians a second the character must turn by for it to be turning where it
// stands, and how near, in radians, a settle must come to behind it, and to
// its pitch, to be finished.
constexpr float kTurning = 10.0F * kDegree;
constexpr float kSettled = 0.5F * kDegree;
// Half-life, in seconds, of lining up through a doorway, and how high above
// its foot, in metres, the camera's eye is kept while it does: within the
// hole, which is 3 m high, with room for how near the camera sees from.
constexpr float kLineUp = 0.15F;
constexpr float kEyeLowest = 0.5F;
constexpr float kEyeHighest = 2.5F;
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

MapCamera::Shot MapCamera::shot() const {
    const float pitch = std::clamp(pitch_.value_or(kMapPitch.get() * kDegree),
                                   kMapLowest.get() * kDegree, kMapHighest.get() * kDegree);
    const float distance =
        std::clamp(distance_.value_or(kMapDistance.get()), kMapNearest.get(), kMapFarthest.get());
    const world::Vec3 out(std::cos(pitch) * std::sin(yaw_), std::sin(pitch),
                          std::cos(pitch) * std::cos(yaw_));
    return {.eye = world::moved(aim_, out * distance), .aim = aim_};
}

void MapCamera::push(float right, float up, float seconds) {
    turn(pushed(right, up, seconds));
}

void MapCamera::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_RMASK) != 0) {
        turn(dragged(event.motion));
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        distance_ = std::clamp(distance_.value_or(kMapDistance.get()) *
                                   std::pow(1.0F - kWheelStep.get(), event.wheel.y),
                               kMapNearest.get(), kMapFarthest.get());
    }
}

void MapCamera::turn(Turn by) {
    yaw_ += by.round;
    pitch_ = std::clamp(pitch_.value_or(kMapPitch.get() * kDegree) + by.up,
                        kMapLowest.get() * kDegree, kMapHighest.get() * kDegree);
}

void FollowCamera::cut(const Subject& subject) {
    let_go();
    origin_ = world::moved(subject.feet, {0.0F, kPivot, 0.0F});
    was_ = {};
    east_.reset(0.0F);
    up_.reset(0.0F);
    south_.reset(0.0F);
    was_speed_ = speed_of(subject);
    running_.reset(running_at(was_speed_));
    outdoors_.reset(subject.outdoors ? 1.0F : 0.0F);
    zoomed_.reset(zoom_);
    zoom_was_ = zoom_;
    settle_known_ = false;
    going_was_ = behind_of(subject.facing);
    tilt_.reset(0.0F);
    tilt_goal_ = 0.0F;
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
    tilt(subject, seconds);
    if (!line_up(subject, seconds)) {
        settle(subject, seconds);
    }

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
    // Out to the outdoor framings slowly, so that stepping outside opens the
    // view up, and back quickly.
    const float outdoors = subject.outdoors ? 1.0F : 0.0F;
    outdoors_.step(outdoors, outdoors,
                   outdoors > outdoors_.value ? kOutdoorWiden.get() : kOutdoorNarrow.get(),
                   seconds);
    was_speed_ = speed;
    zoomed_.step(zoom_was_, zoom_, kZoomHalfLife, seconds);
    zoom_was_ = zoom_;
}

FollowCamera::Shot FollowCamera::shot() const {
    Shot shot = wanted();
    if (!held_from_) {
        return shot;
    }
    // Brought in along the line from the character, still looking the way
    // it would: never turned by a wall, nor looking at a point that is
    // behind it or in the wall. What it looks at is the point along that way
    // nearest where it would aim.
    const world::Vec3 way = world::from_to(shot.eye, shot.aim);
    const float far = std::sqrt((way.x * way.x) + (way.y * way.y) + (way.z * way.z));
    shot.eye = world::moved(*held_from_, world::from_to(*held_from_, shot.eye) * held_share_);
    if (far > 1.0e-3F) {
        const world::Vec3 along = way * (1.0F / far);
        const world::Vec3 to_aim = world::from_to(shot.eye, shot.aim);
        const float ahead = (to_aim.x * along.x) + (to_aim.y * along.y) + (to_aim.z * along.z);
        shot.aim = world::moved(shot.eye, along * std::max(ahead, kHeldAhead));
    }
    return shot;
}

world::Position FollowCamera::pivot_of(const Subject& subject) {
    return world::moved(subject.feet, {0.0F, kPivot, 0.0F});
}

float FollowCamera::wall_room() {
    return kWallRoom.get();
}

float FollowCamera::wall_ahead() {
    return kWallAhead.get();
}

void FollowCamera::hold(const world::Position& from, float free, float ahead, float seconds) {
    const world::Vec3 out = world::from_to(from, wanted().eye);
    const float wanted = std::sqrt((out.x * out.x) + (out.y * out.y) + (out.z * out.z));
    const float reach =
        walls_.step(wanted, free, ahead, seconds, kWallEase.get(), kWallRelease.get());
    held_from_ = from;
    held_share_ = wanted > 1.0e-3F ? std::clamp(reach / wanted, 0.0F, 1.0F) : 1.0F;
}

float FollowCamera::rise_room() {
    return kWallRiseRoom.get();
}

float FollowCamera::rise_most() {
    return kWallRiseMost.get() * kDegree;
}

void FollowCamera::rise(float raised, float seconds) {
    if (seconds <= 0.0F) {
        raised_.reset(raised);
        return;
    }
    raised_.step(raised, raised,
                 raised > raised_.value ? kWallRiseEase.get() : kWallRiseRelease.get(), seconds);
}

void FollowCamera::let_go() {
    raised_.reset(0.0F);
    walls_.reset();
    held_from_.reset();
    held_share_ = 1.0F;
}

FollowCamera::Shot FollowCamera::wanted() const {
    return wanted_raised(raised_.value);
}

FollowCamera::Shot FollowCamera::wanted_raised(float raised) const {
    const Framing frame =
        framing(std::clamp(running_.value, 0.0F, 1.0F), std::clamp(outdoors_.value, 0.0F, 1.0F));
    const world::Position aim =
        world::moved(origin_, {east_.value, up_.value + frame.height, south_.value});
    float pitch = std::clamp(pitch_ + tilt_.value + (frame.pitch * kDegree) + raised,
                             -89.0F * kDegree, 89.0F * kDegree);
    const float distance = frame.distance * zoomed_.value;
    if (const float lined = std::clamp(lined_.value, 0.0F, 1.0F); lined > 0.0F) {
        // Low enough and high enough for the eye to go through the hole.
        const float above = world::from_to(line_foot_, aim).y;
        const float lowest = std::asin(std::clamp((kEyeLowest - above) / distance, -1.0F, 1.0F));
        const float highest = std::asin(std::clamp((kEyeHighest - above) / distance, -1.0F, 1.0F));
        pitch = ease::mix(pitch, std::clamp(pitch, lowest, highest), lined);
    }
    const world::Vec3 out(std::cos(pitch) * std::sin(yaw_), std::sin(pitch),
                          std::cos(pitch) * std::cos(yaw_));
    return {
        .eye = world::moved(aim, out * distance),
        .aim = aim,
        .wider = frame.wider * kDegree,
    };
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
    turn_to(behind_of(facing));
    pitch_ = clamp_pitch(kStartPitch.get() * kDegree);
    zoom_ = 1.0F;
}

void FollowCamera::round_to(float yaw) {
    swinging_ = false;
    turn_to(yaw);
}

void FollowCamera::look(float yaw, float pitch, float distance) {
    swinging_ = false;
    turn_to(yaw);
    pitch_ = clamp_pitch(pitch);
    zoom_ = clamp_zoom(distance / kWalkDistance.get());
    pinned_ = true;
}

void FollowCamera::carry(const world::Portal& portal) {
    let_go();
    const auto turned = [&](world::Vec3 v) { return world::quarter_turned(v, portal.turn); };
    origin_ = world::through(portal, origin_);
    line_foot_ = world::through(portal, line_foot_);
    was_ = turned(was_);
    const world::Vec3 value = turned({east_.value, up_.value, south_.value});
    const world::Vec3 speed = turned({east_.speed, up_.speed, south_.speed});
    east_ = {.value = value.x, .speed = speed.x};
    up_ = {.value = value.y, .speed = speed.y};
    south_ = {.value = value.z, .speed = speed.z};
    // A quarter turn from east towards south takes a camera's yaw a quarter
    // turn back. The player's own turning goes round with it, so that the
    // way the keys push keeps its way across the ground.
    const float by = -0.5F * std::numbers::pi_v<float> * static_cast<float>(portal.turn % 4U);
    yaw_ = wrap(yaw_ + by);
    turned_ += by;
    going_was_ = wrap(going_was_ + by);
    swing_yaw_.value += by;
    to_yaw_ += by;
    settle_known_ = false;
}

void FollowCamera::turn(Turn by) {
    swinging_ = false;
    pinned_ = false;
    turn_to(yaw_ + by.round);
    pitch_ = clamp_pitch(pitch_ + by.up);
}

void FollowCamera::turn_to(float yaw) {
    turned_ += wrap(yaw - yaw_);
    yaw_ = wrap(yaw);
    held_ = true;
}

void FollowCamera::swing(float seconds) {
    if (!swinging_) {
        return;
    }
    swing_yaw_.step(to_yaw_, to_yaw_, kSwing.get(), seconds);
    swing_pitch_.step(to_pitch_, to_pitch_, kSwing.get(), seconds);
    turn_to(swing_yaw_.value);
    pitch_ = clamp_pitch(swing_pitch_.value);
    if (std::abs(swing_yaw_.value - to_yaw_) < kSwingDone &&
        std::abs(swing_pitch_.value - to_pitch_) < kSwingDone) {
        swinging_ = false;
    }
}

void FollowCamera::tilt(const Subject& subject, float seconds) {
    float goal = tilt_goal_;
    if (subject.ground_up && subject.ground_up->y > 1.0e-3F) {
        const world::Vec3 up = *subject.ground_up;
        // How far the ground rises for each metre ahead.
        const float rise = ((up.x * std::sin(yaw_)) + (up.z * std::cos(yaw_))) / up.y;
        const float most = kSlopeMost.get() * kDegree;
        goal = std::clamp(-kSlope.get() * std::atan(rise), -most, most);
    }
    tilt_.step(tilt_goal_, goal, kSlopeEase.get(), seconds);
    tilt_goal_ = goal;
}

bool FollowCamera::line_up(const Subject& subject, float seconds) {
    // A camera put where it is asked to be stays there.
    const bool lining = subject.doorway.has_value() && !pinned_;
    const float lined = lining ? 1.0F : 0.0F;
    lined_.step(lined, lined, kLineUp, seconds);
    if (!lining) {
        return false;
    }
    line_foot_ = subject.doorway->foot;
    // Straight behind the way through, so that the camera comes through as
    // far to one side as the character did.
    const world::Vec3 way = subject.doorway->way;
    const float off = wrap(std::atan2(-way.x, -way.z) - yaw_);
    yaw_ = wrap(yaw_ + off - ease::settle(off, 0.0F, kLineUp, seconds));
    held_ = false;
    settle_known_ = false;
    return true;
}

void FollowCamera::settle(const Subject& subject, float seconds) {
    // Which way the character goes, as the yaw of a camera behind it, and
    // whether it is turning.
    const float going = behind_of(subject.facing);
    const bool turning = std::abs(wrap(going - going_was_)) > kTurning * seconds;
    going_was_ = going;

    const bool held = held_ || swinging_ || pinned_;
    held_ = false;
    if (held || !settle_known_) {
        settle_yaw_.reset(yaw_);
        settle_yaw_goal_ = yaw_;
        settle_pitch_.reset(pitch_);
        settle_pitch_goal_ = pitch_;
        settle_known_ = true;
        if (held) {
            alone_ = 0.0F;
            towards_ = 0.0F;
            finishing_ = false;
            return;
        }
    }
    alone_ += seconds;
    const bool fast = speed_of(subject) > kSettleSpeed.get();
    bool moving = alone_ >= kSettleDelay.get() && (fast || turning);

    const float off = wrap(going - settle_yaw_.value);
    // A settle once begun is finished, all the way round behind the
    // character and back to its pitch, even if the character stops; one
    // that never began, because the character stopped first, leaves the
    // camera where the player put it.
    const float pitch_off = clamp_pitch(kStartPitch.get() * kDegree) - settle_pitch_.value;
    if (std::abs(off) < kSettled &&
        (kSettlePitch.get() <= 0.0F || std::abs(pitch_off) < kSettled)) {
        finishing_ = false;
    }
    moving = moving || finishing_;
    const float turn_around = kSettleTurnAround.get();
    const bool towards = std::abs(off) > kSettleWithin.get() * kDegree;
    towards_ = moving && towards ? towards_ + seconds : 0.0F;
    // Going straight at the camera, it waits to turn round, if it ever will.
    const bool waits = towards && turn_around > 0.0F;
    const bool settling =
        kSettle.get() > 0.0F && moving && (!towards || (waits && towards_ >= turn_around));
    if (settling) {
        finishing_ = true;
    } else if (finishing_ && !waits) {
        // Nothing will turn it round.
        finishing_ = false;
    }

    const float goal = settling ? settle_yaw_.value + off : settle_yaw_.value;
    const float was = settle_yaw_.value;
    settle_yaw_.step(settle_yaw_goal_, goal, std::max(kSettle.get(), 1.0e-3F), seconds);
    settle_yaw_goal_ = goal;
    // No faster than the most: only a sudden change of way is slowed, the
    // spring easing it out as it comes near.
    if (const float most = kSettleMost.get() * kDegree; most > 0.0F) {
        settle_yaw_.value =
            was + std::clamp(settle_yaw_.value - was, -most * seconds, most * seconds);
        settle_yaw_.speed = std::clamp(settle_yaw_.speed, -most, most);
    }
    // Kept as the same turn from -pi to pi, since it is only read wrapped.
    const float round = wrap(settle_yaw_.value) - settle_yaw_.value;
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

world::Vec3 Steering::heading(float right, float forward, float yaw, float turned) {
    const float length = std::hypot(right, forward);
    if (length == 0.0F) {
        kept_ = false;
        return {};
    }
    // The push's own angle: nothing straight ahead, a quarter turn to the
    // right as much below.
    const float angle = std::atan2(-right, forward);
    if (!kept_ || std::abs(wrap(angle - angle_)) > kSteerAgain.get() * kDegree) {
        kept_ = true;
        ground_ = yaw + angle;
        turned_ = turned;
        angle_ = angle;
    }
    const float way = ground_ + (turned - turned_) + wrap(angle - angle_);
    return world::Vec3(-std::sin(way), 0.0F, -std::cos(way)) * length;
}

} // namespace client
