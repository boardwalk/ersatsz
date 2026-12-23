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

// An object as it is kept: its id, its kind's name, whose it is, where it
// lies, and what it carries. `owner` is nought of one that lies, which is
// its partition's; one that is held has no place of its own.
struct Object {
    ObjectId id = 0;
    std::string kind;
    ObjectId owner = 0;
    world::Position place;
    Values carrying;
    // How fast it is going, if it has a body that moves.
    world::Vec3 velocity;
};

// What is kept of a column of sectors beside the objects over it: what its
// partition's own rule carries, and the ids it has left to give.
struct ColumnKept {
    world::Sector column;
    Values carrying;
    std::vector<IdRange> ids;
};

// Something said that has not been heard yet: to an object, or to the
// partition over a column.
struct Due {
    ObjectId to = 0;
    Message message;
};
struct Told {
    world::Sector column;
    Message message;
};

// All there is of objects that is kept, to save a simulation and to have
// another stand the same: every object, lowest id first; each column's own;
// what has been said and not heard; and the ids not yet given to anyone.
struct ObjectsKept {
    std::vector<Object> objects;
    std::vector<ColumnKept> columns;
    std::vector<Due> due;
    std::vector<Told> told;
    ObjectId next_id = IdAllocator::kFirst;
    std::vector<IdRange> free_ids;
};

// A column of sectors as it goes to rest and wakes: what its partition's
// own rule carries, and the objects that lie over it, each with all it
// holds, lowest id first.
struct Rested {
    world::Sector column;
    Values carrying;
    std::vector<Object> objects;
};

// All there is of objects over one column of sectors, whole, for one that
// holds only part of a simulation and is given the column: what its
// partition's own rule carries and the ids it has left to give; the objects
// that lie over it, and all that they and the characters over it hold,
// lowest id first; and what has been said to any of those, and to its
// partition, and not heard yet, in the order it was said.
struct ColumnObjects {
    world::Sector column;
    Values carrying;
    std::vector<IdRange> ids;
    std::vector<Object> objects;
    std::vector<Due> due;
    std::vector<Message> told;
};

// Who keeps the columns that are at rest. What is over a column that no
// character is near is not in the simulation: it is handed to its keeper
// as the column goes to rest, and asked of it as the column wakes, at the
// beginning of a tick. So a simulation holds what is near its characters,
// however much there is in the world.
//
// What a keeper gives is not part of what the simulation was: one that
// follows another simulation keeps nothing (nobody()), and is given what
// wakes by whoever it follows (Objects::wake), before the tick.
class Keeper {
public:
    Keeper() = default;
    virtual ~Keeper() = default;
    Keeper(const Keeper&) = delete;
    Keeper& operator=(const Keeper&) = delete;
    Keeper(Keeper&&) = delete;
    Keeper& operator=(Keeper&&) = delete;

    // A column wakes: what is kept of it, which is the simulation's until
    // it rests again.
    [[nodiscard]] virtual Rested wake(world::Sector column) = 0;
    // A column that was awake goes to rest with all that is over it, in
    // place of whatever was kept of it (`whole`); or objects have come to
    // be over a column that is at rest, to be kept with what is kept of
    // it.
    virtual void rest(Rested rested, bool whole) = 0;
};

// A keeper that keeps nothing and has nothing to give.
[[nodiscard]] Keeper& nobody();

// What is kept of objects with every column at rest: no objects, since each
// column's are its keeper's, nothing said to an object, and each column's
// unused ids given back.
[[nodiscard]] ObjectsKept at_rest(ObjectsKept kept);

// An object that is solid and still: a box, from its lowest corner.
struct Still {
    ObjectId id = 0;
    world::Position low;
    world::Vec3 size;

    bool operator==(const Still& other) const {
        return id == other.id && low.sector == other.low.sector && low.offset == other.low.offset &&
               size == other.size;
    }
};

// A player's character uses an object: one that lies within its reach, or
// that it holds; with another that it holds, or with nought.
struct Use {
    ObjectId who = 0;
    ObjectId object = 0;
    ObjectId with = 0;
};

// A player's character puts down an object that it holds, to lie at a place.
struct Drop {
    ObjectId who = 0;
    ObjectId object = 0;
    world::Position at;
};

// How far a character reaches to use what lies, in metres, from this high
// over its feet to the nearest of the object's box, or to its place if it
// has none.
inline constexpr float kUseReach = 1.75F;
inline constexpr float kUseFrom = 0.8F;

// The name of the kind a player's character is, which is seen like any
// other object and has no rule here.
inline constexpr std::string_view kCharacterKind = "character";
// The name of the kind that is each partition's own rule.
inline constexpr std::string_view kPartitionKind = "partition";

// The objects of a simulation that are not players' characters: whose each
// is, where it is, what it carries, and the turns their rules take.
//
// Objects that lie are kept by the column of sectors they are over. Those
// over a column a player's character is over or beside are awake: their
// rules have turns. The rest are at rest: they are not here but with a
// keeper (Keeper), and nothing happens to them; but a column is awake for
// the tick in which the world says something to its partition. An object
// that is held has no turn.
//
// What a character holds goes out of the simulation with it, and comes in
// with it again: whoever takes a character out is handed all it holds, to
// keep with it. That is how a character is away, with all it has, and not
// destroyed; and nothing of one that is away is here.
//
// A turn sees, and may change, only what is over its own column and the
// columns beside it, and what it makes or gives to lie goes no further
// than that either. So the columns that are awake fall into groups, each
// joined to the next, and within a tick no group has anything to do with
// another: one that holds only some of the groups (over, put_over,
// drop_over) takes their ticks as one that holds them all does. What
// crosses from one group to another is what is said, which is heard in
// the next tick (crossed).
//
// A tick has three parts: it begins, with where the characters stand; the
// partitions' rules and the objects' take their turns; and it ends, once
// the simulation has moved the characters, when what each turn asked for
// is done, or not (sim/object.h).
class Objects {
public:
    explicit Objects(Kinds kinds);
    ~Objects();
    Objects(const Objects&) = delete;
    Objects& operator=(const Objects&) = delete;
    Objects(Objects&&) = delete;
    Objects& operator=(Objects&&) = delete;

    // Has the columns at rest be kept by `keeper`, which must outlive
    // this: until then they are kept here, in memory, which is enough for
    // a simulation that only goes forward. Before anything else.
    void kept_by(Keeper& keeper);
    // For one that follows another simulation: it hands out no ids of its
    // own, and each column's are given it (grant) as the one it follows
    // hands them out. And for one that is followed: to be told each range
    // a column is handed, as a tick begins.
    void given_ids();
    void grant(world::Sector column, IdRange range);
    void granting(std::function<void(world::Sector, IdRange)> granted);

    // The columns that will be awake in the next tick, with the players'
    // characters standing as given.
    [[nodiscard]] std::set<world::Sector> waking(const std::vector<Seen>& characters) const;

    // Every column that has anything of objects over it, lowest first. And
    // one column whole: all there is over it, with what the characters
    // over it hold, and what has been said to them; having it be exactly
    // what is given, in place of whatever was there; having nothing be
    // over it; and its hash, with sectors counted from the column itself.
    // Between ticks.
    [[nodiscard]] std::vector<world::Sector> occupied() const;
    [[nodiscard]] ColumnObjects over(world::Sector column,
                                     const std::vector<ObjectId>& characters) const;
    void put_over(ColumnObjects all, const std::vector<ObjectId>& characters);
    void drop_over(world::Sector column, const std::vector<ObjectId>& characters);
    [[nodiscard]] std::uint64_t hash_over(std::uint64_t hash, world::Sector column,
                                          const std::vector<ObjectId>& characters) const;

    // What was said to the world in the tick just taken, in the order of
    // the turns.
    [[nodiscard]] const std::vector<Message>& said() const {
        return said_;
    }

    // In the tick just taken, each time something was said from over one
    // column to what is over another: from which, and to which.
    [[nodiscard]] const std::vector<std::pair<world::Sector, world::Sector>>& crossed() const {
        return crossed_;
    }

    // Puts in what is kept of a column that is about to wake: of what is
    // given, only what lies over that column or is held by what does, and
    // is not here already. For one that follows another simulation,
    // between ticks.
    void wake(Rested rested);
    // Every column that has anything over it, as it would go to rest.
    [[nodiscard]] std::vector<Rested> columns() const;

    // The world says something to the partition over a place, which hears
    // it in its next turn: a partition at rest wakes for that. Between
    // ticks.
    void tell(const world::Position& at, std::string what, Values with);
    // The world gives an object to lie at a place, whoever had it. Between
    // ticks.
    void lay(ObjectId id, const world::Position& at);
    // Everything a character holds, and all that those objects hold, lowest
    // id first; the same, taken out, as the character is; and put in, as
    // the character is: of what is given, only what is that character's,
    // and is not here already. Between ticks.
    [[nodiscard]] std::vector<Object> holding(ObjectId by) const;
    std::vector<Object> take_held(ObjectId by);
    void hold(ObjectId by, std::vector<Object> objects);

    // A tick begins: the players' characters as they stand, for the objects
    // to see. The columns no longer near one go to rest, and those newly
    // near one wake. What was said in the tick before is to be heard.
    void begin(std::vector<Seen> characters);
    // The turns of the objects that are used, in the order given, but for
    // those that cannot be; what is put down, each as a turn of its own
    // would do it, whatever kind it is; and then the turns of the
    // partitions that are awake and of the objects in them, lowest column
    // and lowest id first.
    void take_turns(const std::vector<Use>& uses, const std::vector<Drop>& drops);
    // The tick ends: what each turn asked for is done, in the order the
    // turns were taken, or none of it is; and what was said is on its way.
    void end();

    // The still, solid objects over a column or one beside it, lowest id
    // first.
    [[nodiscard]] std::vector<Still> stills_near(world::Sector column) const;

    // The objects that walk and are awake, lowest id first, and where each
    // is; the velocity one was told to go at in the tick being taken; and
    // where one has got to, and how fast it is going, as the tick ends.
    [[nodiscard]] std::vector<std::pair<ObjectId, world::Position>> walking() const;
    [[nodiscard]] world::Vec3 going(ObjectId id) const;
    void moved(ObjectId id, const world::Position& place, world::Vec3 velocity);

    // Every object, awake or at rest, lying or held, lowest id first: one
    // that is held is given no place here. What an object or a character
    // itself holds, lowest id first. And what an object carries.
    [[nodiscard]] std::vector<Seen> all() const;
    [[nodiscard]] std::vector<Seen> held(ObjectId by) const;
    [[nodiscard]] const Value* carried(ObjectId id, std::string_view name) const;
    // What a character whose feet are at a place would use of what lies
    // there: the nearest that can be used and is within its reach, and is
    // not behind it unless it is at its feet.
    [[nodiscard]] std::optional<ObjectId> to_use(const world::Position& feet,
                                                 world::Vec3 facing) const;

    [[nodiscard]] ObjectsKept save() const;
    void restore(const ObjectsKept& kept);

private:
    class Taking;
    struct Column {
        Values carrying;
        Ids ids;
        // Lowest id first.
        std::vector<Object> objects;
    };
    // What one turn asked for, in the order it asked: something carried,
    // an object given, one destroyed, one made, something said.
    struct Carry {
        ObjectId id = 0;
        std::string name;
        Value value;
    };
    struct Give {
        ObjectId id = 0;
        Where where;
    };
    struct Destroy {
        ObjectId id = 0;
    };
    struct ToWorld {
        Message message;
    };
    using Steps = std::vector<std::variant<Carry, Give, Destroy, Object, Due, ToWorld>>;
    struct Asked {
        // The column the turn was taken over, whose partition nought is.
        world::Sector column;
        Steps steps;
    };

    [[nodiscard]] const Object* object(ObjectId id) const;
    [[nodiscard]] Object* object(ObjectId id);
    [[nodiscard]] const Seen* character(ObjectId id) const;
    [[nodiscard]] const world::Position* place_of(const Object& object) const;
    [[nodiscard]] bool there(ObjectId id) const;
    [[nodiscard]] ObjectId top(ObjectId id) const;
    [[nodiscard]] bool is_over(ObjectId id, world::Sector column,
                               const std::vector<ObjectId>& characters) const;
    [[nodiscard]] std::optional<world::Sector> home(ObjectId id) const;
    [[nodiscard]] bool within_reach(world::Sector column, ObjectId id) const;
    [[nodiscard]] bool holds(ObjectId holder, ObjectId id) const;
    [[nodiscard]] bool beside(world::Sector column, world::Sector other) const;
    [[nodiscard]] bool can(const Asked& asked) const;
    void done(Asked asked);
    void take_use(const Use& use);
    void put(Object made);
    [[nodiscard]] Object take(ObjectId id);
    void destroy(ObjectId id);
    void drop_unheld();
    [[nodiscard]] Rested rested(world::Sector column) const;
    void rest(world::Sector column);

    Kinds kinds_;
    // Who keeps the columns at rest: its own, until it is given another.
    std::unique_ptr<Keeper> own_;
    Keeper* keeper_;
    std::map<world::Sector, Column> columns_;
    std::map<ObjectId, world::Sector> where_;
    // The objects that are held, by what holds them, lowest id first; and
    // what holds each.
    std::map<ObjectId, std::vector<Object>> held_;
    std::map<ObjectId, ObjectId> holder_;
    IdAllocator allocator_;
    // Whether its ids are given it, and who is told of those it hands out.
    bool given_ids_ = false;
    std::function<void(world::Sector, IdRange)> granted_;
    // Said, to be heard in the next tick.
    std::vector<Due> due_;
    std::vector<Told> told_;
    // For the tick that is being taken: the characters, which columns are
    // awake, what each object and each partition hears, what each turn has
    // asked for, and as the tick ends, what has been changed in it.
    std::vector<Seen> characters_;
    std::set<world::Sector> awake_;
    std::map<ObjectId, std::vector<Message>> hearing_;
    std::map<world::Sector, std::vector<Message>> partitions_hearing_;
    std::vector<Asked> asked_;
    std::set<ObjectId> changed_;
    std::vector<Due> sent_;
    std::map<ObjectId, world::Vec3> going_;
    // What was said across columns in the tick last taken; and to the
    // world.
    std::vector<std::pair<world::Sector, world::Sector>> crossed_;
    std::vector<Message> said_;
};

} // namespace sim
