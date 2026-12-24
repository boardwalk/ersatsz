#pragma once

#include "sim/object.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sim {

// `owner` is zero if it lies in the world. A held object has no position of
// its own.
struct Object {
    ObjectId id = 0;
    std::string kind;
    ObjectId owner = 0;
    world::Position position;
    Values values;
    world::Vec3 velocity;
};

// A player's character out of the simulation, with everything it holds, lowest
// id first.
struct CharacterObjects {
    Object character;
    std::vector<Object> held_objects;
};

// A column's own state, without its objects.
struct ColumnState {
    world::Sector column;
    Values values;
    std::vector<IdRange> ids;
};

// Messages that have not been read yet.
struct ObjectMessage {
    ObjectId to = 0;
    Message message;
};
struct ColumnMessage {
    world::Sector column;
    Message message;
};

// Everything needed to save and restore objects, lowest id first.
struct ObjectsState {
    std::vector<Object> objects;
    std::vector<ColumnState> columns;
    std::vector<ObjectMessage> object_messages;
    std::vector<ColumnMessage> column_messages;
    ObjectId next_id = IdAllocator::kFirstId;
    std::vector<IdRange> free_ids;
};

// The contents of a sleeping column, including held objects but never a
// player's character, lowest id first.
struct ColumnContents {
    world::Sector column;
    Values values;
    std::vector<Object> objects;
};

// Everything in an awake column, for a client that holds only part of the
// simulation.
struct ColumnObjects {
    world::Sector column;
    Values values;
    std::vector<IdRange> ids;
    std::vector<Object> objects;
    std::vector<ObjectMessage> object_messages;
    std::vector<Message> column_messages;
};

// Stores the columns that are asleep, which are not in the simulation.
class ColumnStorage {
public:
    ColumnStorage() = default;
    virtual ~ColumnStorage() = default;
    ColumnStorage(const ColumnStorage&) = delete;
    ColumnStorage& operator=(const ColumnStorage&) = delete;
    ColumnStorage(ColumnStorage&&) = delete;
    ColumnStorage& operator=(ColumnStorage&&) = delete;

    // Called when a column wakes.
    [[nodiscard]] virtual ColumnContents load(world::Sector column) = 0;
    // Called when a column goes to sleep, with `replace` set, or when objects
    // have moved into one that is already asleep.
    virtual void save(ColumnContents contents, bool replace) = 0;
};

// Stores nothing. For followers, which get their columns from the host.
[[nodiscard]] ColumnStorage& get_empty_storage();

// Returns the state with every column asleep.
[[nodiscard]] ObjectsState unload_columns(ObjectsState state);

struct SolidBox {
    ObjectId id = 0;
    world::Position corner;
    world::Vec3 size;

    bool operator==(const SolidBox& other) const {
        return id == other.id && corner.sector == other.corner.sector &&
               corner.offset == other.corner.offset && size == other.size;
    }
};

// `with` may be zero.
struct Use {
    ObjectId character = 0;
    ObjectId object = 0;
    ObjectId with = 0;
};

struct Drop {
    ObjectId character = 0;
    ObjectId object = 0;
    world::Position position;
};

// In metres, from kUseFrom above the feet to the nearest point of the object.
inline constexpr float kUseReach = 1.75F;
inline constexpr float kUseFrom = 0.8F;

inline constexpr std::string_view kCharacterKind = "character";
inline constexpr std::string_view kPartitionKind = "partition";

// Only the host adds and removes a player's character, and chooses its id.
[[nodiscard]] constexpr bool is_character(ObjectId id) {
    return id != 0 && id < IdAllocator::kFirstId;
}

[[nodiscard]] Object make_character(ObjectId id, const world::Position& position);

// All objects. docs/simulation.md explains columns and turns.
class Objects {
public:
    explicit Objects(Kinds kinds);
    ~Objects();
    Objects(const Objects&) = delete;
    Objects& operator=(const Objects&) = delete;
    Objects(Objects&&) = delete;
    Objects& operator=(Objects&&) = delete;

    // Call before anything else. Without it, columns are stored in memory.
    void set_storage(ColumnStorage& storage);
    // For followers, which must not allocate ids themselves. The host's
    // callback reports each range, to pass to grant_ids.
    void use_granted_ids();
    void grant_ids(world::Sector column, IdRange range);
    void set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant);

    // The columns that will be awake in the next tick.
    [[nodiscard]] std::set<world::Sector> find_waking_columns() const;

    [[nodiscard]] std::vector<world::Sector> get_occupied_columns() const;
    [[nodiscard]] ColumnObjects save_column(world::Sector column) const;
    // Replaces whatever is in the column.
    void restore_column(ColumnObjects saved);
    void drop_column(world::Sector column);
    [[nodiscard]] std::uint64_t hash_column(std::uint64_t hash, world::Sector column) const;

    // Sent by the last tick's turns, in order.
    [[nodiscard]] const std::vector<Message>& get_world_messages() const {
        return world_messages_;
    }

    [[nodiscard]] const std::vector<std::pair<world::Sector, world::Sector>>&
    // Pairs of columns that messages went between in the last tick.
    get_crossings() const {
        return crossings_;
    }

    // Adds the contents of a column that is about to wake. Ignores objects
    // that are not in that column or already exist.
    void load_column(ColumnContents contents);
    [[nodiscard]] std::vector<ColumnContents> get_column_contents() const;

    // Wakes the partition for a tick if it is asleep.
    void send_to_partition(const world::Position& position, std::string name, Values values);
    void put_object(ObjectId id, const world::Position& position);
    // Includes objects inside objects.
    [[nodiscard]] std::vector<Object> copy_held_objects(ObjectId holder) const;
    // Ignores held objects that are not the character's, or that already
    // exist.
    void add_character(CharacterObjects added);
    [[nodiscard]] CharacterObjects take_character(ObjectId id);
    [[nodiscard]] CharacterObjects copy_character(ObjectId id) const;

    // Loads and unloads columns, and delivers messages.
    void begin_tick();
    // Used objects go first, then dropped ones, then each partition and its
    // objects, lowest first.
    void take_turns(const std::vector<Use>& uses, const std::vector<Drop>& drops);
    // Applies the changes of each turn in order.
    void end_tick();

    // In this column and the ones next to it.
    [[nodiscard]] std::vector<SolidBox> find_solid_boxes(world::Sector column) const;

    [[nodiscard]] std::vector<std::pair<ObjectId, world::Position>> find_walkers() const;
    [[nodiscard]] world::Vec3 get_walk_velocity(ObjectId id) const;
    void update_motion(ObjectId id, const world::Position& position, world::Vec3 velocity);

    // Held objects have no position here.
    [[nodiscard]] std::vector<ObjectInfo> get_objects() const;
    [[nodiscard]] std::vector<ObjectInfo> get_held_objects(ObjectId holder) const;
    [[nodiscard]] const Value* get_value(ObjectId id, std::string_view name) const;
    // Finds the nearest usable object within a character's reach, and not
    // behind it unless at its feet.
    [[nodiscard]] std::optional<ObjectId> find_usable_object(ObjectId character,
                                                             world::Vec3 facing) const;

    [[nodiscard]] ObjectsState save() const;
    void restore(const ObjectsState& state);

private:
    class ObjectTurn;
    struct Column {
        Values values;
        IdPool ids;
        std::vector<Object> objects;
    };
    struct SetValue {
        ObjectId id = 0;
        std::string name;
        Value value;
    };
    struct Give {
        ObjectId id = 0;
        Destination destination;
    };
    struct Destroy {
        ObjectId id = 0;
    };
    struct WorldMessage {
        Message message;
    };
    using Requests =
        std::vector<std::variant<SetValue, Give, Destroy, Object, ObjectMessage, WorldMessage>>;
    // The changes that one turn asked for, in order.
    struct TurnRequests {
        world::Sector column;
        Requests requests;
    };

    [[nodiscard]] const Object* find_object(ObjectId id) const;
    [[nodiscard]] Object* find_object(ObjectId id);
    // Returns null unless it is a player's character.
    [[nodiscard]] const Object* find_character(ObjectId id) const;
    [[nodiscard]] const world::Position* find_position(const Object& object) const;
    [[nodiscard]] bool is_present(ObjectId id) const;
    [[nodiscard]] ObjectId find_top_holder(ObjectId id) const;
    [[nodiscard]] bool is_over(ObjectId id, world::Sector column) const;
    [[nodiscard]] std::optional<world::Sector> find_column(ObjectId id) const;
    [[nodiscard]] bool is_within_reach(world::Sector column, ObjectId id) const;
    // Returns true at any depth.
    [[nodiscard]] bool has_inside(ObjectId holder, ObjectId id) const;
    // Also true for the column itself.
    [[nodiscard]] bool is_awake_beside(world::Sector column, world::Sector other) const;
    [[nodiscard]] bool can_apply(const TurnRequests& turn) const;
    void apply(TurnRequests turn);
    void run_use(const Use& use);
    void insert(Object object);
    // Leaves whatever it holds in place.
    [[nodiscard]] Object take(ObjectId id);
    std::vector<Object> take_held_objects(ObjectId holder);
    // Ignores objects that `holder` does not hold, or that already exist.
    void add_held_objects(ObjectId holder, std::vector<Object> objects);
    void destroy(ObjectId id);
    // Removes objects that hold each other in a circle, which damaged saves
    // could contain.
    void remove_cycles();
    [[nodiscard]] ColumnContents copy_contents(world::Sector column) const;
    void unload_column(world::Sector column);

    Kinds kinds_;
    // Used until set_storage is called.
    std::unique_ptr<ColumnStorage> own_storage_;
    ColumnStorage* storage_;
    std::map<world::Sector, Column> columns_;
    std::map<ObjectId, world::Sector> column_of_object_;
    // By holder.
    std::map<ObjectId, std::vector<Object>> held_;
    std::map<ObjectId, ObjectId> holders_;
    IdAllocator allocator_;
    bool uses_granted_ids_ = false;
    std::function<void(world::Sector, IdRange)> on_grant_;
    std::vector<ObjectMessage> object_messages_;
    std::vector<ColumnMessage> column_messages_;
    // The rest is for the current tick.
    std::set<world::Sector> awake_;
    std::map<ObjectId, std::vector<Message>> object_inboxes_;
    std::map<world::Sector, std::vector<Message>> partition_inboxes_;
    std::vector<TurnRequests> turns_;
    std::set<ObjectId> changed_;
    std::vector<ObjectMessage> sent_messages_;
    std::map<ObjectId, world::Vec3> walk_velocities_;
    std::vector<std::pair<world::Sector, world::Sector>> crossings_;
    std::vector<Message> world_messages_;
};

} // namespace sim
