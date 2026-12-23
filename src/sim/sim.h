#pragma once

#include "land/land.h"
#include "sim/object.h"
#include "sim/objects.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The simulation: all shared game state, and the one function that changes it.
// Nothing under src/sim may include platform, rendering or SDL headers; the
// build does not even put them on its include path.
//
// So far that is characters who run and jump on the ground, each asked for
// what its player asks. The simulation is in partitions, one for each column
// of sectors, one above another, that has a character in it: characters are
// seldom one above another, and often side by side. A partition is a piece
// of the world that steps on its own: its state and this tick's inputs give
// its next state, the same bits on every machine, and while it steps it
// neither reads what changes in another nor writes there. It does its
// arithmetic in floats measured from its own origin, the lowest corner of
// its column at the height of the sea, never from the middle of the world,
// so what happens in it does not depend on where across the world it is. A
// character that ends a tick over another column is handed to that
// column's partition, which steps it on the next: it loses no time at the
// line.
//
// What changes is the characters and the objects (sim/object.h): whatever
// else is in the world, each with a rule of its kind that has a turn every
// tick, and each partition with a rule of its own. Those are the world's,
// the same for every character: a door that is gone is gone for all of
// them. The ground and what has been placed follow from the world and from
// where the characters are. What a character or an object does to another is
// asked for in its turn and done as the tick ends, and a body comes up
// against another as it stood when the tick began, so that it makes no
// difference which partition anything is in.
namespace sim {

constexpr std::uint32_t kTicksPerSecond = 60;
constexpr float kTickSeconds = 1.0F / static_cast<float>(kTicksPerSecond);

// What a player asks for on one tick: how far their stick is pushed, and
// the things they ask to do in it, a bit for each. Whole numbers, so that
// an input is the same on every machine and small to record or send. What
// comes of it is for the rules the character is under (see the modes).
//
// And an object to use, if any (Kind::used), with another that they hold,
// if any: which ones, and not the button that was pressed, so that what is
// used is what the player saw they would use. And one that they hold to put
// down before them, if any.
struct Input {
    std::int8_t move_x = 0; // east; 127 is full speed, -127 full speed west
    std::int8_t move_z = 0; // south
    std::uint8_t buttons = 0;
    ObjectId use = 0;
    ObjectId with = 0;
    ObjectId drop = 0;

    bool operator==(const Input&) const = default;
};
// To jump: flying, to go up. And to go down, which only flying does.
constexpr std::uint8_t kJump = 1;
constexpr std::uint8_t kDown = 2;

// The modes a character may be in, a bit for each: they change the rules
// it is stepped by, and nothing else about it. Whoever runs the simulation
// puts a character in a mode and takes it out, between ticks.
//
// Flying, it goes where its stick is pushed and up and down as asked, at
// one speed, through anything; nothing pulls it down, and no character
// comes up against it.
constexpr std::uint8_t kFlying = 1;

// What to ask of a character on one tick when what was asked on two, one
// after the other, has to be taken at once: it goes where the later one
// said, with every button that either held, so that a press is not lost.
// It uses one thing in a tick, and puts one down: the later, if there are
// two.
[[nodiscard]] constexpr Input merged(Input earlier, Input later) {
    later.buttons |= earlier.buttons;
    if (later.use == 0) {
        later.use = earlier.use;
        later.with = earlier.with;
    }
    if (later.drop == 0) {
        later.drop = earlier.drop;
    }
    return later;
}

// What is asked in the ticks after one, for as long as nothing more has been
// heard: the same, but for what is done once each time it is asked.
[[nodiscard]] constexpr Input going_on(Input input) {
    input.use = 0;
    input.with = 0;
    input.drop = 0;
    return input;
}

// Which character: a player's character is an object, and has an object's id,
// given it by whoever puts it in the simulation.
using CharacterId = ObjectId;

// What each character is asked for on one tick. One that is asked for
// nothing does as it would with nothing held.
using Inputs = std::map<CharacterId, Input>;

// The rules a tick is taken by. They are for the game to decide, and may be
// other rules on the next tick.
struct Rules {
    // Whether characters are solid to each other. Each comes up against
    // the others where they stood as the tick began, whichever partition
    // they are in, and is not moved by them: one can stop another, or be
    // stood on, and cannot shove it.
    bool characters_collide = false;

    bool operator==(const Rules&) const = default;
};

// How the character moves. These are first guesses, chosen to be forgiving,
// and are meant to be changed by playing.
constexpr float kCharacterRadius = 0.35F;
constexpr float kCharacterHalfHeight = 0.45F; // of the capsule's straight part: 1.6 m in all
constexpr float kRunSpeed = 6.0F;             // m/s
constexpr float kFlySpeed = 20.0F;            // m/s, flying, each way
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
// A fall ends this far below the lowest piece.
constexpr float kFallDepth = 12.0F;
// Ground that is made as it is wanted is kept for this many chunks each way
// from the one the character is in: 16 m each.
constexpr std::int32_t kGroundChunks = 2;

// What a character's controller remembers from tick to tick, beside what
// the physics engine holds. Positions are measured from its partition's
// origin.
struct Controller {
    std::uint8_t modes = 0;               // the modes it is in
    std::uint8_t buttons = 0;             // held on the tick before
    std::uint8_t late_jump = 0;           // ticks left in which a jump is still allowed
    std::uint8_t early_jump = 0;          // ticks left in which a press still counts
    bool jumping = false;                 // rising from a jump whose button is still held
    std::uint16_t grounded = 0;           // ticks on the ground in a row
    std::uint32_t falls = 0;              // times put back after falling out of the world
    std::uint32_t portals = 0;            // times it has gone through a portal
    world::Vec3 facing{1.0F, 0.0F, 0.0F}; // a horizontal direction of length 1
    world::Vec3 safe;                     // where the feet go after a fall

    bool operator==(const Controller&) const = default;
};

// The ground that stands on one chunk's square of the grid: pieces, all the
// way down, or a surface of triangles with nothing under it, or both. A
// surface is what the land of a map is stood on by: see world::land_faces.
struct ChunkGround {
    std::vector<world::Piece> pieces;
    land::LandFaces faces;
};

// Ground that is made as it is wanted. `chunk` is the lowest cell of a
// chunk's square, with nothing for its height. The same chunk always gives
// the same ground.
using Ground = std::function<ChunkGround(world::Cell chunk)>;

// What has been placed in the world beside the ground, as far as a partition
// needs it: pieces, in groups, and portals. A group has an id that no other
// group of anything placed has, and is the same pieces whenever it is
// given.
struct Placed {
    struct Group {
        std::uint64_t id = 0;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
    std::vector<world::Portal> portals;
};

// Whatever has been placed that is over a square of the grid, seen from
// above: every group with a piece over it, and every portal whose air is.
// `low` and `high` are the cells at its corners, `high` not in it, with
// nothing for their heights. What a square gives can change as things are
// placed, but only between ticks.
using Nearby = std::function<Placed(world::Cell low, world::Cell high)>;

// Everything that changes in a simulation: its objects, and its characters,
// among them the bodies of the objects that walk. The ground is not here:
// it follows from the world's pieces and from where the characters are.
struct Snapshot {
    std::uint64_t tick = 0;
    // The objects that are not players' characters, and all that goes with
    // them.
    ObjectsKept objects;
    struct Character {
        CharacterId id = 0;
        // The column its partition is of, which it is measured from: a
        // sector with nothing for its height.
        world::Sector column;
        Controller controller;
        std::string body; // the physics engine's state of it

        bool operator==(const Character&) const = default;
    };
    // Lowest id first.
    std::vector<Character> characters;
};

// A column of sectors, whole: all of a simulation that is over it. The
// objects there are over it (ColumnObjects), and the characters, among them
// the bodies of the objects that walk, lowest id first.
//
// It is what one that holds only part of a simulation holds it in: the
// columns that are awake fall into groups that have nothing to do with
// each other within a tick (sim/objects.h), so a simulation that has every
// column of a group, as whole as the other has them, takes the group's
// ticks as the other does. A column is put in whole (Simulation::put),
// and is then exactly what was given; and it is dropped.
struct Whole {
    ColumnObjects objects;
    std::vector<Snapshot::Character> characters;
};

// A character, for drawing and for tests.
struct CharacterView {
    world::Position feet; // the bottom of the capsule
    world::Vec3 velocity;
    world::Vec3 facing;
    bool on_ground = false;
    // The way up of the ground it stands on: straight up in the air, and on
    // ground too steep to stand on.
    world::Vec3 ground_up{0.0F, 1.0F, 0.0F};
    // The modes it is in.
    std::uint8_t modes = 0;
};

class Simulation {
public:
    // A simulation with ground made from `pieces`, and no character yet.
    //
    // With `ground`, there is also ground wherever a character goes: the
    // ground of the chunks within two of the one each character is in, and
    // no other. What ground there is depends on where the characters are
    // and on nothing that happened before.
    //
    // With `portals`, a character goes through any of them whose doorway
    // its middle goes through in a tick: as the tick ends it is put where
    // that one leads, and goes on as it was going, turned as the portal
    // turns.
    //
    // With `kinds`, there are objects beside the characters (sim/object.h),
    // each driven by the rule of its kind, and each partition has the
    // rule called "partition". An object that carries a box (kBox) is solid
    // and still.
    //
    // With `nearby`, what has been placed is there as well as the pieces
    // and portals given here, over the same chunks as the ground made
    // as wanted, and gathered whenever that is: so it is only what is near
    // a character, however much has been placed. Whoever places something,
    // or changes the ground that is made as wanted, says so with placed(),
    // and keeps a record of when, for a simulation that is played again to
    // be given the same.
    explicit Simulation(const std::vector<world::Piece>& pieces, Ground ground = {},
                        std::vector<world::Portal> portals = {}, Nearby nearby = {},
                        Kinds kinds = {});
    ~Simulation();
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;
    Simulation(Simulation&&) noexcept;
    Simulation& operator=(Simulation&&) noexcept;

    // Has the objects that are not players' characters be these: as a world
    // that was kept is taken up again. And has what is over the columns
    // at rest be kept by `keeper`, which must outlive this, and not in the
    // simulation's own memory (sim::Keeper). By whoever makes the
    // simulation, before anything else.
    void carry(const ObjectsKept& objects);
    void kept_by(Keeper& keeper);

    // Puts in what is kept of a column that is about to wake, for a
    // simulation that follows another and is given it. Between ticks.
    void wake(Rested rested);
    // For a simulation that follows another: it hands out no ids of its
    // own, and is given each range a column of its is handed (grant), by
    // the one it follows, which is told of each as a tick begins
    // (granting). Before anything else; and a range between ticks.
    void given_ids();
    void grant(world::Sector column, IdRange range);
    void granting(std::function<void(world::Sector, IdRange)> granted);
    // Every column there is anything over, lowest first; and those that
    // will be awake in the next tick, as things stand.
    [[nodiscard]] std::vector<world::Sector> occupied() const;
    [[nodiscard]] std::vector<world::Sector> waking() const;
    // One column, whole; having a column be exactly what is given, with
    // whatever was over it gone, and any of its characters that was
    // somewhere else there no longer; and having nothing be over one.
    // Between ticks.
    [[nodiscard]] Whole whole(world::Sector column) const;
    void put(Whole whole);
    void drop(world::Sector column);
    // What the rules said to the world in the tick just taken, in the
    // order of their turns (Turn::world): for whoever runs the simulation
    // to do something about before the next.
    [[nodiscard]] const std::vector<Message>& said() const;
    // In the tick just taken, what went from over one column to over
    // another that those between could not see: something said, or a
    // character through a portal. From which, and to which.
    [[nodiscard]] std::vector<std::pair<world::Sector, world::Sector>> crossed() const;

    // The world says something to the partition over a place, which its
    // rule hears in its next turn. Between ticks.
    void tell(const world::Position& at, std::string what, Values with = {});

    // The world gives an object to lie at a place, whoever had it. Between
    // ticks.
    void lay(ObjectId object, const world::Position& at);

    // Puts a character in, standing at `spawn`, holding what is given: for
    // one that comes into the world, or back into it with what it held
    // when it was taken out. Between ticks.
    void add(CharacterId id, const world::Position& spawn, std::vector<Object> holding = {});
    // Takes a character out, and gives everything it holds, all the way
    // down, which goes out with it. Whoever keeps that, to put in with it
    // again, has it be away; whoever does not has destroyed it, and all it
    // held. Between ticks.
    [[nodiscard]] std::vector<Object> remove(CharacterId id);
    // Has a character be in these modes and no others. Between ticks.
    void mode(CharacterId id, std::uint8_t modes);

    // Something has been placed, or the ground that is made as wanted has
    // changed: all that is gathered round the characters is gathered again,
    // so that what there is to stand on follows from what is placed now and
    // where the characters are, and from nothing that was there before.
    // Between ticks.
    void placed();

    // Advances by one tick.
    void step(const Inputs& inputs, const Rules& rules = {});

    [[nodiscard]] std::uint64_t tick() const;
    // The players' characters that are in, lowest id first; and whether a
    // character is in, or an object that walks has its body, which is seen
    // as a character is (character()).
    [[nodiscard]] std::vector<CharacterId> characters() const;
    [[nodiscard]] bool has(CharacterId id) const;
    [[nodiscard]] CharacterView character(CharacterId id) const;
    // Times a character has been put back after falling out of the world.
    [[nodiscard]] std::uint32_t falls(CharacterId id) const;
    // Times a character has gone through a portal.
    [[nodiscard]] std::uint32_t portals(CharacterId id) const;
    // Every object that is not a player's character, awake or at rest,
    // lying or held, lowest id first: one that is held is given no place.
    // What an object or a character itself holds, lowest id first; and
    // everything it holds, all the way down, as it would go out with it.
    // And what an object carries by a name, if it does.
    [[nodiscard]] std::vector<Seen> objects() const;
    [[nodiscard]] std::vector<Seen> held(ObjectId by) const;
    [[nodiscard]] std::vector<Object> holding(ObjectId by) const;
    // Every column that has anything over it, as it would go to rest: for
    // keeping those that are awake.
    [[nodiscard]] std::vector<Rested> columns() const;
    [[nodiscard]] const Value* carried(ObjectId id, std::string_view name) const;
    // What a player's character would use if it used what is before it
    // (Objects::to_use), for its player to be shown and to ask for.
    [[nodiscard]] std::optional<ObjectId> to_use(CharacterId id) const;

    // How far straight down the ground is from a point near a character,
    // in the ground gathered round it, if it is within `reach`. Zero if the
    // point is inside something.
    [[nodiscard]] std::optional<float> ground_below(CharacterId id, const world::Position& from,
                                                    float reach) const;

    // How far a ball of `radius` can go from a point near a character
    // along `out`, in the ground gathered round it, before it touches
    // anything that never moves: as far as `out` is long if nothing is in
    // the way, and nothing if it touches something where it starts.
    [[nodiscard]] float clear_along(CharacterId id, const world::Position& from, world::Vec3 out,
                                    float radius) const;

    [[nodiscard]] Snapshot save() const;

    // Makes this simulation equal to the snapshot, whatever is in it now.
    // The simulation must have been made from the same pieces. False if the
    // physics engine refuses the snapshot.
    [[nodiscard]] bool restore(const Snapshot& snapshot);

    // A hash of everything a snapshot holds but where in the world it is
    // measured from. Two machines that agree on this agree on the
    // simulation, and so do two runs of the same thing in different parts
    // of the world.
    [[nodiscard]] std::uint64_t hash() const;
    // The same of one column, with nothing of where in the world it is;
    // and of some columns, lowest first, with the tick: of every column
    // there is anything over, it is the hash above.
    [[nodiscard]] std::uint64_t hash(world::Sector column) const;
    [[nodiscard]] std::uint64_t hash(const std::vector<world::Sector>& columns) const;

private:
    class State;
    std::unique_ptr<State> state_;
};

} // namespace sim
