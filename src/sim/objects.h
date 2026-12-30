#pragma once

#include "sim/kinds.h"
#include "sim/object.h"
#include "sim/world_clock.h"
#include "world/level.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sim {

class StateHasher;
struct Surroundings;

// `owner` is zero if it lies in the world. A held object has no position.
struct Object {
    ObjectId id;
    std::string kind;
    ObjectId owner;
    world::Position position;
    Values values;
    world::Vec3 velocity;
    world::Orientation orientation;
    world::Vec3 angular_velocity; // in radians a second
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
    ObjectId to;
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

// Everything in an awake column, for a client that holds only some of them.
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

[[nodiscard]] std::unique_ptr<ColumnStorage> make_memory_storage();
// Stores nothing. For followers, which get their columns from the host.
[[nodiscard]] ColumnStorage& get_empty_storage();

inline constexpr std::string_view kCharacterKind = "character";
inline constexpr std::string_view kPartitionKind = "partition";

// Only the host adds and removes a player's character, and chooses its id.
[[nodiscard]] constexpr bool is_character(ObjectId id) {
    return id && id < IdAllocator::kFirstId;
}

[[nodiscard]] Object make_character(ObjectId id, const world::Position& position);

// All objects. docs/simulation.md explains columns and turns.
class Objects {
public:
    explicit Objects(Kinds kinds);

    [[nodiscard]] const WorldClock& get_clock() const {
        return clock_;
    }
    void set_clock(const WorldClock& clock) {
        clock_ = clock;
    }
    // Call between ticks. The next turns are those of the new kinds.
    void use_kinds(SharedKinds kinds) {
        kinds_ = std::move(kinds);
    }
    [[nodiscard]] const SharedKinds& get_kinds() const {
        return kinds_;
    }
    ~Objects();
    Objects(const Objects&) = delete;
    Objects& operator=(const Objects&) = delete;
    Objects(Objects&&) = delete;
    Objects& operator=(Objects&&) = delete;

    // Call before anything else. Without it, columns are stored in memory.
    void set_storage(ColumnStorage& storage);
    // The bodies that turns may move, which must outlive this object.
    void set_bodies(Bodies& bodies);
    // For followers, which must not allocate ids themselves. The host's
    // callback reports each range, to pass to grant_ids.
    void use_granted_ids();
    void grant_ids(world::Sector column, IdRange range);
    void set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant);
    // For a new object that the host adds with load_column. Followers never call it.
    [[nodiscard]] ObjectId take_id();

    [[nodiscard]] std::vector<world::Sector> find_waking_columns() const;

    [[nodiscard]] std::vector<world::Sector> get_occupied_columns() const;
    [[nodiscard]] ColumnObjects save_column(world::Sector column) const;
    // Replaces whatever is in the column.
    void restore_column(ColumnObjects saved);
    void drop_column(world::Sector column);
    void add_column_to_hash(StateHasher& hasher, world::Sector column) const;

    [[nodiscard]] const std::vector<std::pair<world::Sector, world::Sector>>&
    // Pairs of columns that messages went between in the last tick.
    get_crossings() const {
        return crossings_;
    }

    // Adds to the contents of a column, which goes to the storage if it does not wake.
    // Ignores objects that are not in that column or already exist.
    void load_column(ColumnContents contents);
    [[nodiscard]] std::vector<ColumnContents> get_column_contents() const;

    // Wakes the partition for a tick if it is asleep.
    void send_to_partition(const world::Position& position, std::string name, Values values);
    // Returns false, and does nothing, if the kind does not accept it.
    bool send_request(ObjectId id, std::string name, Values values);
    // Changes a value between ticks. Setting nothing removes it.
    void set_object_value(ObjectId id, std::string_view name, Value value);
    // Includes objects inside objects.
    [[nodiscard]] std::vector<Object> copy_held_objects(ObjectId holder) const;
    // Ignores held objects that are not the character's, or that already
    // exist.
    void add_character(CharacterObjects added);
    [[nodiscard]] CharacterObjects take_character(ObjectId id);
    [[nodiscard]] CharacterObjects copy_character(ObjectId id) const;

    // Loads and unloads columns, and delivers messages.
    void begin_tick();
    // Each partition goes first, and then its objects, lowest first.
    // `controls` is by character.
    void take_turns(timing::Tick tick, std::map<ObjectId, Controls> controls);
    // Applies the changes of each turn in order.
    void end_tick();

    // In this column and the ones next to it.
    [[nodiscard]] Surroundings find_surroundings(world::Sector column) const;
    // Lowest id first.
    [[nodiscard]] std::vector<world::Portal> get_portals() const;

    // The awake lying objects with bodies that can move, lowest id first. A player's
    // character always has one.
    struct ObjectBody {
        const Object* object = nullptr;
        BodyDescription description;
    };
    [[nodiscard]] std::vector<ObjectBody> find_moving_bodies() const;
    // Returns nothing for an object without one.
    [[nodiscard]] std::optional<BodyDescription> find_moving_body(ObjectId id) const;

    // The turns of this tick asked for these, in this order.
    struct Push {
        ObjectId id;
        world::Vec3 impulse;
        std::optional<world::Position> at;
    };
    [[nodiscard]] std::vector<Push> take_pushes() {
        return std::exchange(pushes_, {});
    }

    // The awake lying objects with this value set to true, lowest id first.
    [[nodiscard]] std::vector<std::pair<ObjectId, world::Position>>
    find_marked(std::string_view name) const;
    void update_motion(ObjectId id, const world::Position& position, world::Orientation orientation,
                       world::Vec3 velocity, world::Vec3 angular_velocity);
    // Counts a journey in kTravels.
    void count_travel(ObjectId id);

    [[nodiscard]] std::vector<ObjectInfo> collect_infos() const;
    [[nodiscard]] std::optional<ObjectInfo> find_info(ObjectId id) const;
    // Throws if there is no such object.
    [[nodiscard]] ObjectInfo get_info(ObjectId id) const;
    [[nodiscard]] std::vector<ObjectInfo> get_held_objects(ObjectId holder) const;
    [[nodiscard]] const Value* get_value(ObjectId id, std::string_view name) const;
    [[nodiscard]] const Values* get_values(ObjectId id) const;
    [[nodiscard]] Value read_value(ObjectId id, std::string_view name) const;

    [[nodiscard]] ObjectsState save() const;
    // The rest, when every column is asleep: ids, and messages to partitions.
    [[nodiscard]] ObjectsState save_asleep() const;
    // Those that lie over a column, lowest id first.
    [[nodiscard]] std::vector<ObjectInfo> collect_infos_over(world::Sector column) const;
    void restore(const ObjectsState& state);

private:
    // With this many objects or more outside the fullest column, columns take their
    // turns on several threads.
    static constexpr std::size_t kThreadedObjects = 64;

    class ObjectTurn;
    struct Column {
        Values values;
        IdPool ids;
        std::vector<Object> objects;
    };
    // The same as ColumnObjects, but not copied.
    struct ColumnView {
        world::Sector column;
        const Values* values;
        std::vector<IdRange> ids;
        std::vector<const Object*> objects;
        std::vector<const ObjectMessage*> object_messages;
        std::vector<const Message*> column_messages;
    };
    struct SetValue {
        ObjectId id;
        std::string name;
        Value value;
    };
    struct SetOrientation {
        ObjectId id;
        world::Orientation orientation;
    };
    struct Give {
        ObjectId id;
        Destination destination;
    };
    struct Destroy {
        ObjectId id;
    };
    using Request =
        std::variant<SetValue, SetOrientation, Give, Destroy, Object, ObjectMessage, Push>;
    using Requests = std::vector<Request>;
    // The changes that one turn asked for, in order.
    struct TurnRequests {
        world::Sector column;
        // The turn of an object that another one uses.
        bool is_used = false;
        Requests requests;
    };
    // Both have a case for each type of request.
    struct RequestChecker;
    struct RequestApplier;

    [[nodiscard]] const Object* find_object(ObjectId id) const;
    [[nodiscard]] Object* find_object(ObjectId id);
    // Returns null for an unknown kind.
    [[nodiscard]] const Kind* find_kind(const Object& object) const;
    [[nodiscard]] std::optional<BodyDescription> find_description(const Object& object) const;
    [[nodiscard]] const Object* find_character(ObjectId id) const;
    [[nodiscard]] const world::Position* find_position(const Object& object) const;
    [[nodiscard]] bool is_present(ObjectId id) const;
    [[nodiscard]] ObjectId find_top_holder(ObjectId id) const;
    [[nodiscard]] bool is_over(ObjectId id, world::Sector column) const;
    [[nodiscard]] std::optional<world::Sector> find_column(ObjectId id) const;
    [[nodiscard]] bool is_within_reach(world::Sector column, ObjectId id) const;
    // Returns false if `holder` is `id`, or inside it, or destroyed, once the earlier
    // requests of the same turn are done.
    [[nodiscard]] bool can_put_inside(std::span<const Request> earlier, ObjectId id,
                                      ObjectId holder) const;
    [[nodiscard]] bool is_awake(world::Sector column) const;
    // Also true for the column itself.
    [[nodiscard]] bool is_awake_beside(world::Sector column, world::Sector other) const;
    [[nodiscard]] bool can_apply(const TurnRequests& turn) const;
    void give(const Give& given);
    void apply(TurnRequests turn);
    void insert(Object object);
    // Leaves whatever it holds in place.
    [[nodiscard]] Object take(ObjectId id);
    std::vector<Object> take_held_objects(ObjectId holder);
    // Ignores objects that `holder` does not hold, or that already exist.
    void add_held_objects(ObjectId holder, std::vector<Object> objects);
    void destroy(ObjectId id);
    void remove_decayed();
    // Removes objects that hold each other in a circle, as in a damaged save.
    void remove_cycles();
    // Adds everything that `holder` holds, at any depth, in no useful order.
    void find_held_objects(ObjectId holder, std::vector<const Object*>& found) const;
    [[nodiscard]] ColumnView find_column_state(world::Sector column) const;
    [[nodiscard]] ColumnContents copy_contents(world::Sector column) const;
    void unload_column(world::Sector column);

    SharedKinds kinds_;
    // Used until set_storage is called.
    std::unique_ptr<ColumnStorage> own_storage_;
    ColumnStorage* storage_;
    std::map<world::Sector, Column> columns_;
    std::map<ObjectId, world::Sector> column_of_object_;
    std::map<ObjectId, std::vector<Object>> held_;
    std::map<ObjectId, ObjectId> holders_;
    IdAllocator allocator_;
    bool uses_granted_ids_ = false;
    std::function<void(world::Sector, IdRange)> on_grant_;
    std::vector<ObjectMessage> object_messages_;
    std::vector<ColumnMessage> column_messages_;
    // The rest is for the current tick.
    WorldClock clock_;
    timing::Tick tick_;
    std::vector<world::Sector> awake_; // sorted
    std::map<ObjectId, std::vector<Message>> object_inboxes_;
    std::map<ObjectId, std::vector<Message>> request_inboxes_;
    std::map<world::Sector, std::vector<Message>> partition_inboxes_;
    std::vector<TurnRequests> turns_;
    std::set<ObjectId> changed_;
    std::vector<ObjectMessage> sent_messages_;
    std::vector<Push> pushes_;
    std::map<ObjectId, Controls> controls_;
    Bodies* bodies_ = nullptr;
    std::vector<std::pair<world::Sector, world::Sector>> crossings_;
};

} // namespace sim
