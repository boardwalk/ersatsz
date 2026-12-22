#pragma once

#include "ease/ease.h"
#include "render/scene.h"
#include "world/level.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <optional>

namespace client {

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

// The map's camera: it circles the character from far off and high up,
// looking down at it, a diorama's view (docs/map-view.md). The player turns
// it round and up and down, by the mouse and the right stick, and takes it
// in and out by the wheel, as the camera that follows the character. How
// steep it is and how far out are kept from one time the map is looked at to
// the next. Its settings are the camera_map section.
class MapCamera {
public:
    // Where it is and what it looks at.
    struct Shot {
        world::Position eye;
        world::Position aim;
    };

    // Puts it looking down at `at`, facing round the way `yaw` does, as a
    // FollowCamera's yaw: the way the player was looking.
    void open(const world::Position& at, float yaw);
    // Keeps it looking at `at`.
    void follow(const world::Position& at);

    [[nodiscard]] Shot shot() const;

    // Turns it as a stick pushed this far right and up turns a camera over
    // so many seconds.
    void push(float right, float up, float seconds);
    // Dragging with the right mouse button turns it.
    void handle(const SDL_Event& event);
    // Takes it in by so many notches of a wheel, or out by as many below
    // nought.
    void zoom(float notches);

private:
    void turn(Turn by);

    world::Position aim_;
    float yaw_ = 0.0F;
    // Radians above what it looks at, and metres out from it; until it is
    // first looked through, what it starts at.
    std::optional<float> pitch_;
    std::optional<float> distance_;
};

// The camera that follows the character about, from close behind it and a
// little above. The player turns it: which way it looks round and up and
// down is theirs, by the mouse and the right stick, and so is how near it is,
// by the wheel. What it does by itself is how it frames the character: how
// far out it is and how high it aims, one way walking and another running,
// blended by how fast the character goes, and another pair outdoors, further
// out, lower and wider, eased in slowly on stepping outside and back quickly
// on stepping in; and it follows the character by
// springs (ease::Spring), so that it starts and stops smoothly. Its settings
// are the camera and camera_follow sections.
//
// Left alone for a moment while the character moves, or turns where it
// stands, it settles in behind it by itself, and its pitch settles back to
// where it starts. Not while the character runs straight at it, which would
// swing it all the way round, unless it keeps on that way for a while: a dash
// back leaves it be, and running out of a room turns the view round with it.
// A settle once begun is finished, even if the character stops; stopping
// before one begins leaves the camera where the player put it. Turned by the
// player, it is theirs at once.
//
// Heading into a portal's doorway, the character takes it with it: it eases
// round to straight behind the way through, and keeps low enough and high
// enough to go through the hole. The character goes through
// first, and the camera follows it carried back through the portal, as
// though through a window, until it goes through itself and is carried over
// (carry).
//
// Whoever has turned it, it tilts with the ground the character stands on,
// along the way it looks: down where the ground falls away ahead, up where
// it rises. In the air the last ground holds, so that a jump does not tilt
// the view.
//
// It comes from the world rig of bzr's camera; docs/camera.md says what was
// taken from it.
class FollowCamera {
public:
    // A portal's doorway the character is heading into: the middle of its
    // foot, and the way through it across the ground.
    struct Doorway {
        world::Position foot;
        world::Vec3 way;
    };

    // What the camera follows: where the character's feet are, how fast it
    // is going, which way it faces across the ground, the way up of the
    // ground it stands on, if it is on the ground; whether the camera is
    // outdoors, looking at no room; and the doorway, if any, it is to line
    // up through.
    struct Subject {
        world::Position feet;
        world::Vec3 velocity;
        world::Vec3 facing;
        std::optional<world::Vec3> ground_up;
        bool outdoors = false;
        std::optional<Doorway> doorway;
    };

    // Where the camera is, the point it looks at, and how much wider than
    // usual it sees, in radians from top to bottom.
    struct Shot {
        world::Position eye;
        world::Position aim;
        float wider = 0.0F;
    };

    // Puts it where it would settle round the subject with nothing moving:
    // for the first frame, and any the camera should jump to rather than
    // move to.
    void cut(const Subject& subject);

    // Moves it on by `seconds`, the subject having gone from where it was to
    // where it is in a straight line over them.
    void step(const Subject& subject, float seconds);

    // Where it is: where it would be, brought in along its line out from the
    // character as far as walls hold it (hold), looking the same way.
    [[nodiscard]] Shot shot() const;
    // Where it would be with nothing in the way; and that, raised by
    // `raised` radians in place of what it is raised by now (rise).
    [[nodiscard]] Shot wanted() const;
    [[nodiscard]] Shot wanted_raised(float raised) const;

    // Where its line out to where it would be starts, for walls to be looked
    // for along: the point on the character that it follows, as drawn.
    [[nodiscard]] static world::Position pivot_of(const Subject& subject);
    // How far it keeps clear of walls, and how many seconds ahead it looks
    // for them: its settings.
    [[nodiscard]] static float wall_room();
    [[nodiscard]] static float wall_ahead();

    // Keeps it out of walls, `seconds` on: along the line from `from` to
    // where it would be, the walls let it go `free` now, and `ahead` a
    // moment from now. A wall it is heading for brings it in gently; one
    // that cuts in, at once; and it goes back out gently as they let go.
    void hold(const world::Position& from, float free, float ahead, float seconds);

    // Raises it by `raised` radians over its pitch, for a wall behind the
    // character, eased up and back down, `seconds` on, or at once with
    // none: how much room out from the character it rises to find, and the
    // most it rises, are its settings.
    void rise(float raised, float seconds);
    [[nodiscard]] static float rise_room();
    [[nodiscard]] static float rise_most();
    // Lets it be where it would be, and forgets the walls.
    void let_go();

    // Which way round it is, in radians, as an OrbitCamera's yaw: the camera
    // is that way round from what it looks at.
    [[nodiscard]] float yaw() const {
        return yaw_;
    }
    // How far above what it looks at it is, in radians.
    [[nodiscard]] float pitch() const {
        return pitch_;
    }
    // How far round the player has turned it in all, in radians and not
    // wrapped: not counting its settling in behind by itself.
    [[nodiscard]] float turned() const {
        return turned_;
    }

    // The player turning it, by the mouse dragged with its right button. A
    // click of the right button swings it back behind the character.
    void handle(const SDL_Event& event);
    // The player moving it nearer by so many notches of a wheel, or farther
    // by as many below nought.
    void zoom(float notches);
    // Swings it back behind the character. It may be a stick clicked in that
    // asked: a push of it does nothing for a moment.
    void swing_behind();

    // The player turning it by a stick pushed this far right and up, from -1
    // to 1, for `seconds`.
    void push(float right, float up, float seconds);

    // Puts it at once behind a character facing `facing`, at the pitch and
    // distance it starts at.
    void behind(world::Vec3 facing);

    // Turns it at once to `yaw`.
    void round_to(float yaw);

    // Carries it through a portal, as it goes through the doorway: where it
    // is, how it is moving and which way it looks, all turned as the portal
    // turns what goes through it.
    void carry(const world::Portal& portal);

    // Puts it at once `yaw` radians round and `pitch` above what it looks
    // at, and `distance` metres from it with the character standing still;
    // and keeps it so, not settling, until the player turns it.
    void look(float yaw, float pitch, float distance);

private:
    void turn(Turn by);
    void turn_to(float yaw);
    void swing(float seconds);
    // Tilts it for the ground along the way it looks, whoever has turned it.
    void tilt(const Subject& subject, float seconds);
    // Lines it up through a doorway the character is heading into; whether
    // it is.
    bool line_up(const Subject& subject, float seconds);
    void settle(const Subject& subject, float seconds);

    // Where the springs are measured from, near the character, so that the
    // numbers stay small however far it goes.
    world::Position origin_;
    // How far short of where it would be walls hold it: from where, and as
    // a share of how far out it would be.
    ease::Shortfall walls_;
    // How far it is raised for a wall behind the character, in radians.
    ease::Spring raised_;
    std::optional<world::Position> held_from_;
    float held_share_ = 1.0F;
    // Where the point on the character that is followed was at the last
    // step, from the origin, and how fast the character was going.
    world::Vec3 was_;
    float was_speed_ = 0.0F;
    // That point as followed, from the origin.
    ease::Spring east_;
    ease::Spring up_;
    ease::Spring south_;
    // How far over to the running framing, from 0 to 1, and to the outdoor
    // framings.
    ease::Spring running_;
    ease::Spring outdoors_;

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
    // How far round the player has turned it in all, and whether they have
    // turned it since the last step.
    float turned_ = 0.0F;
    bool held_ = false;
    // Placed by look, and kept there.
    bool pinned_ = false;

    // Settling in behind: whether it has begun since the player last had
    // the camera; how long it has been left alone; how long the character
    // has been running towards it; whether it is finishing a settle that has
    // begun; which way the character went at the last step; and
    // springs on the yaw and the pitch, with where each was going.
    bool settle_known_ = false;
    float alone_ = 0.0F;
    float towards_ = 0.0F;
    bool finishing_ = false;
    float going_was_ = 0.0F;
    ease::Spring settle_yaw_;
    float settle_yaw_goal_ = 0.0F;
    ease::Spring settle_pitch_;
    float settle_pitch_goal_ = 0.0F;
    // The tilt for the ground, in radians looking down, on top of the pitch,
    // and where it was going.
    ease::Spring tilt_;
    float tilt_goal_ = 0.0F;
    // Lining up through a doorway: how far, from 0 to 1, and the middle of
    // the doorway's foot.
    ease::Spring lined_;
    world::Position line_foot_;

    // Seconds left in which the right stick does not turn it: clicking a
    // stick in nudges it, which would end the swing the click asked for.
    float stick_rests_ = 0.0F;
};

// Which way across the ground the player pushes, with the keys or the left
// stick, kept on the ground while the camera turns by itself. Taken from the
// camera when the push begins or swings far, and between those turning only
// as far as the player turns the camera: otherwise a push held to one side,
// with the camera settling in behind, would run the character in a spiral.
class Steering {
public:
    // The way, as a direction across the ground as long as the push is, that
    // a push of `right` and `forward` (each from -1 to 1) asks for, with the
    // camera at `yaw` and the player having turned it `turned` in all.
    world::Vec3 heading(float right, float forward, float yaw, float turned);

private:
    // Whether a push is being kept, and the yaw of the way it was taken as,
    // with how far the player had turned the camera then and the push's own
    // angle then.
    bool kept_ = false;
    float ground_ = 0.0F;
    float turned_ = 0.0F;
    float angle_ = 0.0F;
};

} // namespace client
