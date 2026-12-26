#pragma once

#include "world/level.h"
#include "world/position.h"

namespace client {

// The camera's body: a ball with weight. The character carries it along, and
// it gathers speed towards where it should be.
class CameraBall {
public:
    // The point on the character that the camera follows, and the place where
    // the camera would be without walls.
    struct Anchor {
        world::Position pivot;
        world::Position wanted;
    };

    // Puts it there at once, without speed.
    void put_at(const world::Position& at, const Anchor& anchor);

    // Returns how the ball would move without walls. `goal` is the wanted
    // place, or one in front of a wall. The last two are half-lives.
    [[nodiscard]] world::Vec3 calculate_move(const Anchor& anchor, const world::Position& goal,
                                             float coming_in, float going_out, float seconds) const;

    // The same towards a place in the world, without being carried.
    [[nodiscard]] world::Vec3 calculate_pass(const world::Position& goal, float half_life,
                                             float seconds) const;

    // `at` is where walls let the ball go. It loses the speed that they took.
    void finish_move(const world::Position& at, const Anchor& anchor, float seconds);

    void move_through(const world::Portal& portal);

    [[nodiscard]] const world::Position& get_position() const {
        return at_;
    }

private:
    // Returns the ball's offset from the pivot after the anchor has moved.
    [[nodiscard]] world::Vec3 follow_anchor(const Anchor& anchor) const;

    world::Position at_;
    // Of the last frame.
    Anchor anchor_;
    // Besides being carried, in metres a second.
    world::Vec3 speed_;
    // In the world.
    world::Vec3 full_speed_;
};

} // namespace client
