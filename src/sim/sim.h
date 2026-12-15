#pragma once

#include "world/dungeon.h"
#include "world/land.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The simulation: all shared game state, and the one function that changes it.
// Nothing under src/sim may include platform, rendering or SDL headers; the
// build does not even put them on its include path.
//
// So far that is one partition holding the ground and one character who runs
// and jumps on it. A partition is a piece of the world that steps on its own:
// its state and this tick's inputs give its next state, the same bits on
// every machine. It does its arithmetic in floats measured from its own
// origin, never from the middle of the world, so what happens in it does not
// depend on where in the world it is.
namespace sim {

constexpr float kTickSeconds = 1.0F / 60.0F;

// What a player asks for on one tick. Whole numbers, so that an input is the
// same on every machine and small to record or send.
struct Input {
    std::int8_t move_x = 0; // east; 127 is full speed, -127 full speed west
    std::int8_t move_z = 0; // south
    std::uint8_t buttons = 0;
};
constexpr std::uint8_t kJump = 1;

// How the character moves. These are first guesses, chosen to be forgiving,
// and are meant to be changed by playing.
constexpr float kCharacterRadius = 0.35F;
constexpr float kCharacterHalfHeight = 0.45F; // of the capsule's straight part: 1.6 m in all
constexpr float kRunSpeed = 6.0F;             // m/s
constexpr float kGroundPickUp = 50.0F;        // m/s2 gained towards the speed asked for
constexpr float kGroundBrake = 60.0F;         // m/s2 lost when nothing is asked for
constexpr float kAirPickUp = 25.0F;
constexpr float kAirBrake = 6.0F;
constexpr float kJumpSpeed = 12.0F;      // m/s upwards at take-off
constexpr float kRiseGravity = 28.0F;    // m/s2 while rising: a full jump reaches about 2.5 m
constexpr float kFallGravity = 40.0F;    // m/s2 while falling
constexpr float kFallSpeedLimit = 30.0F; // m/s
// Letting go of jump while rising faster than this slows the rise to it, so a
// tap is a hop and a hold is a full jump.
constexpr float kShortHopSpeed = 4.0F;
// A jump still works this many ticks after running off an edge...
constexpr std::uint8_t kLateJumpTicks = 6;
// ...and a press this many ticks before landing jumps on landing.
constexpr std::uint8_t kEarlyJumpTicks = 8;
// After this many ticks standing with ground under the middle of the feet,
// that spot is where a fall out of the world puts the character back.
constexpr std::uint16_t kSafeTicks = 20;
// A ledge up to this high is walked up without a jump: one cell of the grid,
// with a little to spare. Anything higher is a wall until it is jumped.
constexpr float kStepUp = 0.55F; // metres
// Ground that falls away by up to this much in a tick is followed down, as on
// a ramp. More than that is an edge, and the character leaves the ground.
constexpr float kStickDown = 0.3F; // metres
// A key is picked up from this far off, along the floor, and a door is
// opened by its key from this far off.
constexpr float kKeyReach = 0.8F;  // metres
constexpr float kDoorReach = 0.7F; // metres
// A fall ends this far below the lowest piece.
constexpr float kFallDepth = 12.0F;
// Ground that is made as it is wanted is kept for this many chunks each way
// from the one the character is in: 16 m each.
constexpr std::int32_t kGroundChunks = 2;

// What the character controller remembers from tick to tick, beside what the
// physics engine holds. Positions are measured from the partition's origin,
// which is the lowest corner of the sector the character was in as the tick
// began.
struct Controller {
    std::uint8_t buttons = 0;             // held on the tick before
    std::uint8_t late_jump = 0;           // ticks left in which a jump is still allowed
    std::uint8_t early_jump = 0;          // ticks left in which a press still counts
    bool jumping = false;                 // rising from a jump whose button is still held
    std::uint16_t grounded = 0;           // ticks on the ground in a row
    std::uint32_t falls = 0;              // times put back after falling out of the world
    std::uint32_t portals = 0;            // times it has gone through a portal
    std::uint32_t keys = 0;               // the keys it holds: a bit for each lock
    std::uint32_t doors = 0;              // the doors that have been opened, likewise
    world::Vec3 facing{1.0F, 0.0F, 0.0F}; // a horizontal direction of length 1
    world::Vec3 safe;                     // where the feet go after a fall
};

// The ground that stands on one chunk's square of the grid: pieces, all the
// way down, or a surface of triangles with nothing under it, or both. A
// surface is what the land of a map is stood on by: see world::land_faces.
struct ChunkGround {
    std::vector<world::Piece> pieces;
    world::LandFaces faces;
};

// Ground that is made as it is wanted. `chunk` is the lowest cell of a
// chunk's square, with nothing for its height. The same chunk always gives
// the same ground.
using Ground = std::function<ChunkGround(world::Cell chunk)>;

// Everything that changes in a partition. The ground is not here: it follows
// from the world's pieces, and from which chunk the ground that is made as
// wanted is gathered round.
struct Snapshot {
    std::uint64_t tick = 0;
    Controller controller;
    std::string physics;               // the physics engine's state, then the character's
    world::Sector origin;              // the sector everything above is measured from
    std::optional<world::Cell> ground; // the chunk the made ground is round, if any is made
};

// The character, for drawing and for tests.
struct CharacterView {
    world::Position feet; // the bottom of the capsule
    world::Vec3 velocity;
    world::Vec3 facing;
    bool on_ground = false;
};

class Partition {
public:
    // A partition with ground made from `pieces` and a character standing at
    // `spawn`. For now a partition takes every piece it is given.
    //
    // Its arithmetic is measured from the lowest corner of one sector, its
    // origin, which is always the sector the character is in as a tick
    // begins: when the character has gone into another, everything is
    // measured again from there before the tick is taken. So nothing in a
    // partition is ever far from its origin, wherever in the world it has
    // got to, and where it is measured from depends on where the character
    // is and on nothing that happened before. Measuring again from another
    // sector is also what it will take to hand something from one partition
    // to the next, when there is more than one.
    //
    // With `ground`, there is also ground wherever the character goes: at
    // every tick, the ground of the chunks within two of the one the
    // character is in, and no other. What ground there is depends on where
    // the character is and on nothing that happened before.
    //
    // With `portals`, the character goes through any of them that it stands
    // on: as a tick begins with its feet on the ground in the air over one,
    // it is put where that one leads, standing still, and the tick goes on
    // from there.
    //
    // With `locks`, of which there may be thirty-two, there is a door for
    // each that is solid until it is opened. As a tick begins, the
    // character picks up any key it has come to, and any door it has come
    // up to whose key it holds is opened, and is gone from then on.
    Partition(const std::vector<world::Piece>& pieces, const world::Position& spawn,
              Ground ground = {}, std::vector<world::Portal> portals = {},
              std::vector<world::Lock> locks = {});
    ~Partition();
    Partition(const Partition&) = delete;
    Partition& operator=(const Partition&) = delete;

    // Advances by one tick.
    void step(const Input& input);

    [[nodiscard]] std::uint64_t tick() const;
    [[nodiscard]] CharacterView character() const;
    // Times the character has been put back after falling out of the world.
    [[nodiscard]] std::uint32_t falls() const;
    // Times the character has gone through a portal.
    [[nodiscard]] std::uint32_t portals() const;
    // The keys the character holds, and the doors that have been opened: a
    // bit for each lock, the first lock's the lowest.
    [[nodiscard]] std::uint32_t keys() const;
    [[nodiscard]] std::uint32_t doors() const;

    // How far straight down the ground is from a point, if it is within
    // `reach`. Zero if the point is inside something.
    [[nodiscard]] std::optional<float> ground_below(const world::Position& from, float reach) const;

    [[nodiscard]] Snapshot save() const;

    // Makes this partition equal to the snapshot, whatever it holds now. The
    // partition must have been made from the same pieces. False if the
    // physics engine refuses the snapshot.
    [[nodiscard]] bool restore(const Snapshot& snapshot);

    // A hash of everything a snapshot holds but where in the world it is
    // measured from. Two machines that agree on this agree on the partition,
    // and so do two runs of the same thing in different parts of the world.
    [[nodiscard]] std::uint64_t hash() const;

private:
    class State;
    std::unique_ptr<State> state_;
};

} // namespace sim
