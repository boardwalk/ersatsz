#pragma once

#include "land/land.h"
#include "record/value.h"
#include "sim/collisions.h"
#include "sim/object.h"
#include "sim/objects.h"
#include "sim/world_clock.h"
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

// Bits of a character's modes. Flying characters go through everything.
constexpr std::uint8_t kFlying = 1;

using Inputs = std::map<CharacterId, Input>;

struct Rules {
    // Characters can stop or stand on each other, but not push.
    bool characters_collide = false;

    bool operator==(const Rules&) const = default;
};

// The size of a body. assets/kinds/shared/movement.luau moves it.
constexpr float kCharacterRadius = 0.35F;
constexpr float kCharacterHalfHeight = 0.45F; // of the capsule's straight part: 1.6 m in all
// Falls end this far below the lowest piece, in metres.
constexpr float kFallDepth = 12.0F;
// Ground is made this many 16 m chunks each way around a character.
constexpr std::int32_t kGroundChunks = 2;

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
};

// Finds the pieces placed over a square. `high` is not in the square, and
// heights are ignored. Results may only change between ticks.
using PlacedSource = std::function<PlacedPieces(world::Cell low, world::Cell high)>;

// `characters` has the bodies of characters and walking objects, lowest first.
struct Snapshot {
    timing::Tick tick;
    ObjectsState objects;
    struct Character {
        ObjectId id;
        world::Sector column;
        std::vector<std::string> held_controls; // in the tick before
        record::Bytes body;                     // the physics engine's state of it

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
    // move, on top of `pieces`.
    explicit Simulation(const std::vector<world::Piece>& pieces, GroundSource ground_source = {},
                        PlacedSource placed_source = {}, Kinds kinds = {});
    ~Simulation();
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;
    Simulation(Simulation&&) noexcept;
    Simulation& operator=(Simulation&&) noexcept;

    // Call these two before anything else, for a saved world.
    void restore_objects(const ObjectsState& state);
    void set_storage(ColumnStorage& storage);

    void load_column(ColumnContents contents);
    [[nodiscard]] ObjectId take_object_id(); // only for the host
    // For followers, whose host sends them the ranges that it allocates.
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
    // Pairs of columns that messages or portals crossed between last tick.
    [[nodiscard]] std::vector<std::pair<world::Sector, world::Sector>> get_crossings() const;

    void send_to_partition(const world::Position& position, std::string name, Values values = {});
    // Returns false, and does nothing, if the character's kind refuses it.
    bool send_request(CharacterId id, std::string name, Values values = {});

    // A character that was removed goes to its object's position.
    void add_character(CharacterId id, const world::Position& position);
    void add_character(CharacterObjects added);
    // The caller must keep what this returns, or it is destroyed.
    [[nodiscard]] CharacterObjects remove_character(CharacterId id);
    void set_modes(CharacterId id, std::uint8_t modes);

    // Call when placed pieces or the ground have changed over these areas.
    void reload_ground(const std::vector<world::Area>& areas);

    void step(const Inputs& inputs, const Rules& rules = {});

    // Call between ticks.
    void set_clock(const WorldClock& clock);
    [[nodiscard]] const WorldClock& get_clock() const;
    [[nodiscard]] timing::TickRate get_tick_rate() const;
    [[nodiscard]] timing::Tick get_tick() const;
    [[nodiscard]] double get_world_time() const; // in seconds
    [[nodiscard]] std::vector<CharacterId> get_characters() const;
    // These take any object with a body: a character or a walking object.
    [[nodiscard]] bool has_character(ObjectId id) const;
    [[nodiscard]] CharacterView get_character(ObjectId id) const;
    // Less work than get_character. Between ticks, it is over its partition's column.
    [[nodiscard]] world::Position get_character_feet(ObjectId id) const;
    [[nodiscard]] world::Sector get_character_column(ObjectId id) const;
    [[nodiscard]] const std::vector<world::Portal>& get_portals_near(ObjectId id) const;
    [[nodiscard]] std::uint32_t count_falls(ObjectId id) const;
    [[nodiscard]] std::uint32_t count_travels(ObjectId id) const;
    [[nodiscard]] std::vector<ObjectInfo> get_objects() const;
    [[nodiscard]] std::vector<ObjectInfo> get_held_objects(ObjectId holder) const;
    [[nodiscard]] std::vector<Object> copy_held_objects(ObjectId holder) const;
    // Lowest id first.
    [[nodiscard]] std::vector<world::Portal> get_portals() const;
    [[nodiscard]] CharacterObjects copy_character(CharacterId id) const;
    [[nodiscard]] std::vector<ColumnContents> get_column_contents() const;
    [[nodiscard]] const Value* get_value(ObjectId id, std::string_view name) const;
    [[nodiscard]] const Values* get_values(ObjectId id) const;
    // Returns the object that the character's script would use now.
    [[nodiscard]] std::optional<ObjectId> find_usable_object(ObjectId id) const;

    // Returns the distance down to the ground, or zero from inside something.
    [[nodiscard]] std::optional<float>
    measure_ground_below(ObjectId id, const world::Position& from, float reach) const;

    [[nodiscard]] float measure_clear_distance(ObjectId id, const world::Position& from,
                                               world::Vec3 offset, float radius) const;

    // Returns what the physics engine holds now, to draw it.
    [[nodiscard]] Collisions get_collisions() const;

    // Call between ticks. Every machine must change them at the same tick.
    void use_kinds(SharedKinds kinds);
    [[nodiscard]] const SharedKinds& get_kinds() const;

    [[nodiscard]] Snapshot save() const;

    // Returns false if the physics engine rejects the snapshot.
    [[nodiscard]] bool restore(const Snapshot& snapshot);

    // The same wherever in the world it is, and for all or the occupied columns.
    [[nodiscard]] std::uint64_t hash() const;
    [[nodiscard]] std::uint64_t hash(const std::vector<world::Sector>& columns) const;

private:
    class State;
    std::unique_ptr<State> state_;
};

} // namespace sim
