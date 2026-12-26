#pragma once

#include "bindings/bindings.h"
#include "client/camera_ball.h"
#include "ease/ease.h"
#include "render/scene.h"
#include "world/level.h"
#include "world/position.h"

#include <optional>

namespace client {

// Player rotation of a camera, in radians.
struct Rotation {
    float yaw = 0.0F;
    float pitch = 0.0F;
};
Rotation convert_drag(bindings::MouseMovement by);
Rotation convert_push(float right, float up, float seconds);

// The map's camera: looks down at the character from high up
// (docs/map-view.md). Pitch and distance persist while the map is closed.
class MapCamera {
public:
    struct Shot {
        world::Position eye;
        world::Position aim;
    };

    // Looks at `at`, with the yaw the player was looking along.
    void open(const world::Position& at, float yaw);
    void follow(const world::Position& at);

    [[nodiscard]] Shot get_shot() const;

    void rotate_by_stick(float right, float up, float seconds);
    void rotate_by_mouse(bindings::MouseMovement by);
    // Positive notches move closer.
    void zoom(float notches);

private:
    void rotate(Rotation by);

    world::Position aim_;
    float yaw_ = 0.0F;
    // Unset until the map is first opened, then start from the settings.
    std::optional<float> pitch_;
    std::optional<float> distance_;
};

// Follows the character, settling back behind it when the player leaves the
// camera alone. See docs/camera.md.
class FollowCamera {
public:
    // The middle of the doorway's foot, and the horizontal direction through
    // it.
    struct Doorway {
        world::Position foot;
        world::Vec3 way;
    };

    // `ground_up` is the normal of the ground, or unset in the air. `doorway`
    // is the one the character is about to enter.
    struct Subject {
        world::Position feet;
        world::Vec3 velocity;
        world::Vec3 facing;
        std::optional<world::Vec3> ground_up;
        bool outdoors = false;
        std::optional<Doorway> doorway;
    };

    struct Shot {
        world::Position eye;
        world::Position aim;
        float extra_fov = 0.0F;
    };

    // Jumps to the resting position instead of easing there.
    void snap_to(const Subject& subject);

    void update(const Subject& subject, float seconds);

    // The final shot, from where the camera's ball is.
    [[nodiscard]] Shot get_shot() const;
    // Ignores walls. The second overrides the current raise, in radians.
    [[nodiscard]] Shot get_unobstructed_shot() const;
    [[nodiscard]] Shot get_raised_shot(float raised) const;

    // Wall checks start here, at the point on the character that it follows.
    [[nodiscard]] static world::Position get_pivot(const Subject& subject);
    // In metres and in seconds.
    [[nodiscard]] static float get_wall_clearance();
    [[nodiscard]] static float get_wall_lookahead();

    // The ball's move this frame, if there were no walls. `goal` is where it
    // may go: the unobstructed eye, or in front of a wall.
    [[nodiscard]] world::Vec3 calculate_move(const world::Position& goal, float seconds) const;
    // The same on the way through a doorway.
    [[nodiscard]] world::Vec3 calculate_pass(const world::Position& goal, float seconds) const;
    // `at` is where walls let it go.
    void finish_move(const world::Position& at, float seconds);
    void put_ball_at(const world::Position& at);
    [[nodiscard]] const world::Position& get_ball_position() const {
        return ball_.get_position();
    }

    // Eases the pitch up by `raised` radians to see over a wall behind the
    // character. Jumps there if `seconds` is 0.
    void raise(float raised, float seconds);
    [[nodiscard]] static float get_raise_clearance();
    [[nodiscard]] static float get_max_raise();
    // Puts the ball where the camera would be without walls.
    void forget_walls();

    [[nodiscard]] float get_yaw() const {
        return yaw_;
    }
    [[nodiscard]] float get_pitch() const {
        return pitch_;
    }
    // Unwrapped, and excludes the camera settling by itself.
    [[nodiscard]] float get_total_rotation() const {
        return total_rotation_;
    }

    void rotate_by_mouse(bindings::MouseMovement by);
    void zoom(float notches);
    void start_swing_behind();

    void rotate_by_stick(float right, float up, float seconds);

    // Also resets pitch and zoom.
    void snap_behind(world::Vec3 facing);

    void snap_to_yaw(float yaw);

    void move_through(const world::Portal& portal);

    // Holds this view until the player rotates the camera.
    void pin_to(float yaw, float pitch, float distance);

private:
    void rotate(Rotation by);
    void rotate_to(float yaw);
    [[nodiscard]] CameraBall::Anchor get_anchor() const;
    void rotate_to_character(float seconds);
    void update_swing(float seconds);
    void update_tilt(const Subject& subject, float seconds);
    bool align_with_doorway(const Subject& subject, float seconds);
    void update_settle(const Subject& subject, float seconds);
    void rotate_by_tow(world::Vec3 moved, float seconds);

    // The springs are relative to this nearby point, to keep the floats small.
    world::Position origin_;
    CameraBall ball_;
    ease::Spring raised_;
    // Turns the view, in radians, when walls keep the ball aside.
    ease::Spring aside_;
    ease::Spring above_;
    world::Vec3 last_pivot_;
    float last_speed_ = 0.0F;
    // The smoothed pivot.
    ease::Spring east_;
    ease::Spring up_;
    ease::Spring south_;
    ease::Spring running_blend_;
    ease::Spring outdoor_blend_;

    float yaw_ = 0.0F;
    float pitch_ = 0.0F;
    // Multiplies the framing's distance.
    float zoom_ = 1.0F;
    ease::Spring eased_zoom_;
    float last_zoom_ = 1.0F;

    bool swing_requested_ = false;
    bool swinging_ = false;
    ease::Spring swing_yaw_;
    ease::Spring swing_pitch_;
    float swing_yaw_goal_ = 0.0F;
    float swing_pitch_goal_ = 0.0F;
    float total_rotation_ = 0.0F;
    bool rotated_ = false;
    bool pinned_ = false;

    // Settling back behind the character. Once started it finishes, even if
    // the character stops.
    bool settle_started_ = false;
    float untouched_seconds_ = 0.0F;
    float approaching_seconds_ = 0.0F;
    bool finishing_ = false;
    float last_heading_ = 0.0F;
    ease::Spring settle_yaw_;
    // From 0 to 1.
    ease::Spring towed_;
    float settle_yaw_goal_ = 0.0F;
    ease::Spring settle_pitch_;
    float settle_pitch_goal_ = 0.0F;
    ease::Spring slope_tilt_;
    float slope_tilt_goal_ = 0.0F;
    ease::Spring alignment_;
    world::Position doorway_foot_;

    // Clicking the stick in also nudges it, which would cancel the swing.
    float stick_ignored_seconds_ = 0.0F;
};

} // namespace client
