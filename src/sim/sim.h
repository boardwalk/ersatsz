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
// Every machine must compute the same result, bit for bit. docs/simulation.md
// explains partitions, objects and turns.
namespace sim {

constexpr std::uint32_t kTicksPerSecond = 60;
constexpr float kTickSeconds = 1.0F / static_cast<float>(kTicksPerSecond);

// A player's request for one tick, in whole numbers so that every machine
// reads it the same. `use`, `use_with` and `drop` are objects.
struct Input {
    std::int8_t move_x = 0; // east; 127 is full speed, -127 full speed west
    std::int8_t move_z = 0; // south
    std::uint8_t buttons = 0;
    ObjectId use = 0;
    ObjectId use_with = 0;
    ObjectId drop = 0;

    bool operator==(const Input&) const = default;
};
// Bits of `buttons`. When flying, kJump goes up and kDown goes down.
constexpr std::uint8_t kJump = 1;
constexpr std::uint8_t kDown = 2;

// Bits of `modes`. Flying characters go through everything.
constexpr std::uint8_t kFlying = 1;

// Combines two ticks' inputs into one without losing a press.
[[nodiscard]] constexpr Input merge_inputs(Input earlier, Input later) {
    later.buttons |= earlier.buttons;
    if (later.use == 0) {
        later.use = earlier.use;
        later.use_with = earlier.use_with;
    }
    if (later.drop == 0) {
        later.drop = earlier.drop;
    }
    return later;
}

// Guesses the next input: the same, without its one-time actions.
[[nodiscard]] constexpr Input predict_input(Input input) {
    input.use = 0;
    input.use_with = 0;
    input.drop = 0;
    return input;
}

// A player's character, which is an object. Chosen by the host.
using CharacterId = ObjectId;

using Inputs = std::map<CharacterId, Input>;

struct Rules {
    // Characters can stop or stand on each other, but not push.
    bool characters_collide = false;

    bool operator==(const Rules&) const = default;
};

// Chosen to be forgiving, and meant to be tuned.
constexpr float kCharacterRadius = 0.35F;
constexpr float kCharacterHalfHeight = 0.45F; // of the capsule's straight part: 1.6 m in all
constexpr float kRunSpeed = 6.0F;             // m/s
constexpr float kFlySpeed = 20.0F;            // m/s, flying, each way
constexpr float kGroundPickUp = 50.0F;        // m/s2 while speeding up
constexpr float kGroundBrake = 60.0F;         // m/s2 while stopping
constexpr float kAirPickUp = 25.0F;
constexpr float kAirBrake = 6.0F;
constexpr float kJumpSpeed = 12.0F;      // m/s upwards at take-off
constexpr float kRiseGravity = 28.0F;    // m/s2 while rising: a full jump reaches about 2.5 m
constexpr float kFallGravity = 40.0F;    // m/s2 while falling
constexpr float kFallSpeedLimit = 30.0F; // m/s
// Releasing jump while rising slows the rise to this, so a tap is a hop.
constexpr float kShortHopSpeed = 4.0F;
// A jump still works this long after running off an edge.
constexpr std::uint8_t kLateJumpTicks = 6;
// A press this long before landing jumps on landing.
constexpr std::uint8_t kEarlyJumpTicks = 8;
// Standing this long on solid ground makes it a safe position.
constexpr std::uint16_t kSafeTicks = 20;
// Ledges up to this high are walked up without a jump: a cell and a bit.
constexpr float kStepUp = 0.55F; // metres
// Ground that drops by up to this in a tick is followed down, as on a ramp.
constexpr float kStickDown = 0.3F; // metres
// Falls end this far below the lowest piece, in metres.
constexpr float kFallDepth = 12.0F;
// Ground is made this many 16 m chunks each way around a character.
constexpr std::int32_t kGroundChunks = 2;

// Positions are measured from the partition's origin.
struct Controller {
    std::uint8_t modes = 0;               // the modes it is in
    std::uint8_t buttons = 0;             // held on the tick before
    std::uint8_t late_jump = 0;           // ticks left in which a jump is still allowed
    std::uint8_t early_jump = 0;          // ticks left in which a press still counts
    bool jumping = false;                 // rising from a jump whose button is still held
    std::uint16_t ticks_on_ground = 0;    // ticks on the ground in a row
    std::uint32_t falls = 0;              // times put back after falling out of the world
    std::uint32_t portals_used = 0;       // times it has gone through a portal
    world::Vec3 facing{1.0F, 0.0F, 0.0F}; // a horizontal direction of length 1
    world::Vec3 safe_position;            // where the feet go after a fall

    bool operator==(const Controller&) const = default;
};

struct ChunkGround {
    std::vector<world::Piece> pieces;
    land::LandFaces faces;
};

// Makes the ground of a chunk, given its lowest cell. Must always return the
// same ground for the same chunk.
using GroundSource = std::function<ChunkGround(world::Cell chunk)>;

// Group ids are unique, and a group's pieces never change.
struct PlacedPieces {
    struct Group {
        std::uint64_t id = 0;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
    std::vector<world::Portal> portals;
};

// Finds the pieces placed over a square. `high` is not in the square, and
// heights are ignored. Results may only change between ticks.
using PlacedSource = std::function<PlacedPieces(world::Cell low, world::Cell high)>;

// `characters` has the bodies of characters and walking objects, lowest first.
struct Snapshot {
    std::uint64_t tick = 0;
    ObjectsState objects;
    struct Character {
        CharacterId id = 0;
        world::Sector column;
        Controller controller;
        std::string body; // the physics engine's state of it

        bool operator==(const Character&) const = default;
    };
    std::vector<Character> characters;
};

// Everything in one column, for simulations that hold only some of them.
struct ColumnSnapshot {
    ColumnObjects objects;
    std::vector<Snapshot::Character> characters;
};

struct CharacterView {
    world::Position feet; // the bottom of the capsule
    world::Vec3 velocity;
    world::Vec3 facing;
    bool on_ground = false;
    world::Vec3 ground_up{0.0F, 1.0F, 0.0F};
    std::uint8_t modes = 0;
};

class Simulation {
public:
    // `ground_source` and `placed_source` add ground near characters as they
    // move, on top of `pieces` and `portals`.
    explicit Simulation(const std::vector<world::Piece>& pieces, GroundSource ground_source = {},
                        std::vector<world::Portal> portals = {}, PlacedSource placed_source = {},
                        Kinds kinds = {});
    ~Simulation();
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;
    Simulation(Simulation&&) noexcept;
    Simulation& operator=(Simulation&&) noexcept;

    // Call these two before anything else, for a saved world.
    void restore_objects(const ObjectsState& state);
    void set_storage(ColumnStorage& storage);

    void load_column(ColumnContents contents);
    // For followers, which must not allocate ids themselves. The host's
    // callback reports each range, to pass to grant_ids.
    void use_granted_ids();
    void grant_ids(world::Sector column, IdRange range);
    void set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant);
    [[nodiscard]] std::vector<world::Sector> get_occupied_columns() const;
    [[nodiscard]] std::vector<world::Sector> find_waking_columns() const;
    [[nodiscard]] ColumnSnapshot save_column(world::Sector column) const;
    // Replaces whatever is in the column, and moves its characters there.
    void restore_column(ColumnSnapshot saved);
    void drop_column(world::Sector column);
    // Sent by scripts in the last tick, for the host to handle.
    [[nodiscard]] const std::vector<Message>& get_world_messages() const;
    // Pairs of columns that messages or portals crossed between in the last
    // tick.
    [[nodiscard]] std::vector<std::pair<world::Sector, world::Sector>> get_crossings() const;

    void send_to_partition(const world::Position& position, std::string name, Values values = {});

    // Takes the object from whoever holds it.
    void put_object(ObjectId object, const world::Position& position);

    // A character that was removed goes to its object's position.
    void add_character(CharacterId id, const world::Position& position);
    void add_character(CharacterObjects added);
    // The caller must keep what this returns, or it is destroyed.
    [[nodiscard]] CharacterObjects remove_character(CharacterId id);
    void set_modes(CharacterId id, std::uint8_t modes);

    // Call when placed pieces or the ground have changed.
    void reload_ground();

    void step(const Inputs& inputs, const Rules& rules = {});

    [[nodiscard]] std::uint64_t get_tick() const;
    [[nodiscard]] std::vector<CharacterId> get_characters() const;
    // Also true for walking objects.
    [[nodiscard]] bool has_character(CharacterId id) const;
    [[nodiscard]] CharacterView get_character(CharacterId id) const;
    [[nodiscard]] std::uint32_t count_falls(CharacterId id) const;
    [[nodiscard]] std::uint32_t count_portals_used(CharacterId id) const;
    [[nodiscard]] std::vector<ObjectInfo> get_objects() const;
    [[nodiscard]] std::vector<ObjectInfo> get_held_objects(ObjectId holder) const;
    [[nodiscard]] std::vector<Object> copy_held_objects(ObjectId holder) const;
    [[nodiscard]] CharacterObjects copy_character(CharacterId id) const;
    [[nodiscard]] std::vector<ColumnContents> get_column_contents() const;
    [[nodiscard]] const Value* get_value(ObjectId id, std::string_view name) const;
    [[nodiscard]] std::optional<ObjectId> find_usable_object(CharacterId id) const;

    [[nodiscard]] std::optional<float>
    // Returns the distance down to the ground, or zero from inside something.
    measure_ground_below(CharacterId id, const world::Position& from, float reach) const;

    // Returns how far a ball can move along `offset` before it hits something
    // that never moves.
    [[nodiscard]] float measure_clear_distance(CharacterId id, const world::Position& from,
                                               world::Vec3 offset, float radius) const;

    [[nodiscard]] Snapshot save() const;

    // Returns false if the physics engine rejects the snapshot.
    [[nodiscard]] bool restore(const Snapshot& snapshot);

    // Does not depend on where in the world it is. Hashing the occupied
    // columns gives the same result as hashing everything.
    [[nodiscard]] std::uint64_t hash() const;
    [[nodiscard]] std::uint64_t hash(world::Sector column) const;
    [[nodiscard]] std::uint64_t hash(const std::vector<world::Sector>& columns) const;

private:
    class State;
    std::unique_ptr<State> state_;
};

} // namespace sim
