#pragma once

#include "bindings/bindings.h"
#include "client/elapsed.h"
#include "ease/ease.h"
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
    // The middle of the opening. `is_crossed` is set once the character has gone through.
    struct Doorway {
        world::Position middle;
        world::Vec3 way;
        bool is_crossed = false;
    };

    // `up` goes from the character's feet to its head. `ground_up` is the normal of the
    // ground, or unset in the air. `doorway` is the one the character is about to enter.
    struct Subject {
        world::Position feet;
        world::Vec3 up{0.0F, 1.0F, 0.0F};
        world::Vec3 velocity;
        world::Vec3 facing;
        std::optional<world::Vec3> ground_up;
        bool outdoors = false;
        std::optional<Doorway> doorway;
    };

    struct Shot {
        world::Position eye;
        world::Position aim;
        world::Vec3 up{0.0F, 1.0F, 0.0F};
        float extra_fov = 0.0F;
    };

    // One goes up or down through it.
    [[nodiscard]] static bool is_hole(const world::Portal& portal);

    // Jumps to the resting position instead of easing there.
    void snap_to(const Subject& subject);

    void update(const Subject& subject, const Elapsed& elapsed);

    // The final shot, after walls have pulled the camera in.
    [[nodiscard]] Shot get_shot() const;
    // Without walls and doorways.
    [[nodiscard]] Shot get_usual_shot() const;
    // Without walls.
    [[nodiscard]] world::Position get_unobstructed_eye() const;

    // Wall checks start here, at the point on the character that it follows.
    [[nodiscard]] static world::Position get_pivot(const Subject& subject);
    // In metres and in seconds.
    [[nodiscard]] static float get_wall_clearance();
    [[nodiscard]] static float get_wall_lookahead();

    // Changes only the distance. `free` and `ahead` are the clear distances
    // from `from` to the unobstructed eye, now and after the lookahead.
    void keep_out_of_walls(const world::Position& from, float free, float ahead, float seconds);
    void forget_walls();

    // Pulls the eye away from its usual place, through a doorway, and back.
    void move_through_doorway(const world::Position& goal, float seconds);
    void move_back_from_doorway(float seconds);

    [[nodiscard]] const world::Position& get_last_eye() const {
        return last_eye_;
    }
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

    // Keeps the picture as it was, and then eases back to level.
    void move_through(const world::Portal& portal, world::Vec3 way);
    // Returns the yaw that it would have after that.
    [[nodiscard]] static float rotate_yaw(const world::Portal& portal, world::Vec3 way, float yaw);

    // Holds this view until the player rotates the camera.
    void pin_to(float yaw, float pitch, float distance);

private:
    void rotate(Rotation by);
    void rotate_to(float yaw);
    void finish_move(float seconds);
    void update_swing(float seconds);
    void update_tilt(const Subject& subject, float seconds);
    bool align_with_doorway(const Subject& subject, float seconds);
    void update_settle(const Subject& subject, float seconds);
    void rotate_by_tow(world::Vec3 moved, float seconds);
    [[nodiscard]] world::Orientation get_tilt() const;
    [[nodiscard]] world::Position get_aim(float height) const;
    [[nodiscard]] float get_pitch_with_slope(float extra) const;
    [[nodiscard]] float find_pass_pitch() const;

    // The springs are relative to this nearby point, to keep the floats small.
    world::Position origin_;
    ease::ReachLimiter walls_;
    std::optional<world::Position> wall_origin_;
    float wall_scale_ = 1.0F;
    // The eye's offset from its usual place, while and after it goes through a
    // doorway.
    ease::Spring strayed_east_;
    ease::Spring strayed_up_;
    ease::Spring strayed_south_;
    // Of the last frame, in metres a second.
    world::Position last_eye_;
    world::Vec3 eye_speed_;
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
    Doorway doorway_;
    // Fixed once the character is through.
    float pass_pitch_ = 0.0F;
    bool was_aligning_ = false;
    // The turn that a portal gave the view besides its yaw, and the share that is left.
    world::Orientation tilt_;
    ease::Spring tilt_left_;

    // Clicking the stick in also nudges it, which would cancel the swing.
    float stick_ignored_seconds_ = 0.0F;
};

} // namespace client
