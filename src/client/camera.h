#pragma once

#include "ease/ease.h"
#include "render/scene.h"
#include "world/position.h"

#include <SDL3/SDL.h>

namespace client {

// A gamepad's stick this close to its middle counts as not pushed.
constexpr float kStickDeadZone = 0.2F;

// How a camera is turned, the same for every camera: radians a pixel of the
// mouse dragged with its right button, and radians a second of a stick pushed
// `right` and `up` (each from -1 to 1, nothing inside the dead zone) for
// `seconds`. Each is how far to turn round and how far up.
struct Turn {
    float round = 0.0F;
    float up = 0.0F;
};
Turn dragged(const SDL_MouseMotionEvent& motion);
Turn pushed(float right, float up, float seconds);

// A camera that circles a point, looking at it: for flying, and for looking
// at the tumbling shapes.
struct OrbitCamera {
    render::Vec3 target{0.0F, 1.0F, 0.0F};
    float yaw = 0.6F;   // radians around the vertical axis
    float pitch = 0.7F; // radians above the horizon
    float distance = 34.0F;
    // The furthest out the wheel takes it.
    float farthest = 120.0F;

    [[nodiscard]] render::Camera camera() const;

    // Turns by this much, staying above the horizon and short of straight down.
    void turn(float yaw_by, float pitch_by);

    // Turns as a stick pushed this far right and up turns it over so many
    // seconds.
    void push(float right, float up, float seconds);

    // Dragging with the right mouse button turns the camera; the wheel moves
    // it in and out.
    void handle(const SDL_Event& event);
};

// The camera that follows the character about, from close behind it and a
// little above. The player turns it: which way it looks round and up and
// down is theirs, by the mouse and the right stick, and so is how near it is,
// by the wheel. What it does by itself is how it frames the character: how
// far out it is and how high it aims, one way walking and another running,
// blended by how fast the character goes; and it follows the character by
// springs (ease::Spring), so that it starts and stops smoothly. Its settings
// are the camera and camera_follow sections.
//
// It comes from the world rig of bzr's camera; camera.md at the top of the
// repository says what was taken from it.
class FollowCamera {
public:
    // What the camera follows: where the character's feet are, how fast it
    // is going, and which way it faces across the ground.
    struct Subject {
        world::Position feet;
        world::Vec3 velocity;
        world::Vec3 facing;
    };

    // Where the camera is, and the point it looks at.
    struct Shot {
        world::Position eye;
        world::Position aim;
    };

    // Puts it where it would settle round the subject with nothing moving:
    // for the first frame, and any the camera should jump to rather than
    // move to.
    void cut(const Subject& subject);

    // Moves it on by `seconds`, the subject having gone from where it was to
    // where it is in a straight line over them.
    void step(const Subject& subject, float seconds);

    [[nodiscard]] Shot shot() const;

    // Which way round it is, in radians, as an OrbitCamera's yaw: the camera
    // is that way round from what it looks at.
    [[nodiscard]] float yaw() const {
        return yaw_;
    }
    // How far above what it looks at it is, in radians.
    [[nodiscard]] float pitch() const {
        return pitch_;
    }

    // The player turning it, by the mouse dragged with its right button, and
    // moving it nearer and farther by the wheel. A click of the right button,
    // or the right stick clicked in, swings it back behind the character.
    void handle(const SDL_Event& event);

    // The player turning it by a stick pushed this far right and up, from -1
    // to 1, for `seconds`.
    void push(float right, float up, float seconds);

    // Puts it at once behind a character facing `facing`, at the pitch and
    // distance it starts at.
    void behind(world::Vec3 facing);

    // Turns it at once to `yaw`.
    void round_to(float yaw);

    // Puts it at once `yaw` radians round and `pitch` above what it looks
    // at, and `distance` metres from it with the character standing still.
    void look(float yaw, float pitch, float distance);

private:
    void turn(Turn by);
    void swing(float seconds);

    // Where the springs are measured from, near the character, so that the
    // numbers stay small however far it goes.
    world::Position origin_;
    // Where the point on the character that is followed was at the last
    // step, from the origin, and how fast the character was going.
    world::Vec3 was_;
    float was_speed_ = 0.0F;
    // That point as followed, from the origin.
    ease::Spring east_;
    ease::Spring up_;
    ease::Spring south_;
    // How far over to the running framing, from 0 to 1.
    ease::Spring running_;

    // Which way the player has turned it.
    float yaw_ = 0.0F;
    float pitch_ = 0.0F;
    // How much nearer or farther than its framings the player wants it, and
    // that eased, with what it was at the last step.
    float zoom_ = 1.0F;
    ease::Spring zoomed_;
    float zoom_was_ = 1.0F;

    // Swinging back behind the character: asked for, under way, and where
    // to.
    bool swing_asked_ = false;
    bool swinging_ = false;
    ease::Spring swing_yaw_;
    ease::Spring swing_pitch_;
    float to_yaw_ = 0.0F;
    float to_pitch_ = 0.0F;
    // When the right mouse button was last pressed, in nanoseconds as SDL
    // tells the time, and how many pixels the mouse has moved since: whether
    // letting it go is a click.
    Uint64 clicked_at_ = 0;
    float click_moved_ = 0.0F;
    // Seconds left in which the right stick does not turn it: clicking a
    // stick in nudges it, which would end the swing the click asked for.
    float stick_rests_ = 0.0F;
};

} // namespace client
