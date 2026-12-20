#pragma once

#include "sim/thing.h"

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

// A thing as it is kept: its id, its kind's name, whose it is, where it
// lies, and what it carries. `owner` is nought of one that lies, which is
// its partition's; one that is held has no place of its own.
struct Thing {
    ThingId id = 0;
    std::string kind;
    ThingId owner = 0;
    world::Position place;
    Values carrying;
    // How fast it is going, if it has a body that moves.
    world::Vec3 velocity;
};

// What is kept of a column of sectors beside the things over it: what its
// partition's own rule carries, and the ids it has left to give.
struct ColumnKept {
    world::Sector column;
    Values carrying;
    std::vector<IdRange> ids;
};

// Something said that has not been heard yet: to a thing, or to the
// partition over a column.
struct Due {
    ThingId to = 0;
    Message message;
};
struct Told {
    world::Sector column;
    Message message;
};

// All there is of things that is kept, to save a simulation and to have
// another stand the same: every thing, lowest id first; each column's own;
// what has been said and not heard; and the ids not yet given to anyone.
struct ThingsKept {
    std::vector<Thing> things;
    std::vector<ColumnKept> columns;
    std::vector<Due> due;
    std::vector<Told> told;
    ThingId next_id = IdAllocator::kFirst;
    std::vector<IdRange> free_ids;
};

// A column of sectors as it goes to rest and wakes: what its partition's
// own rule carries, and the things that lie over it, each with all it
// holds, lowest id first.
struct Rested {
    world::Sector column;
    Values carrying;
    std::vector<Thing> things;
};

// All there is of things over one column of sectors, whole, for one that
// holds only part of a simulation and is given the column: what its
// partition's own rule carries and the ids it has left to give; the things
// that lie over it, and all that they and the characters over it hold,
// lowest id first; and what has been said to any of those, and to its
// partition, and not heard yet, in the order it was said.
struct ColumnThings {
    world::Sector column;
    Values carrying;
    std::vector<IdRange> ids;
    std::vector<Thing> things;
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
// wakes by whoever it follows (Things::wake), before the tick.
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
    // place of whatever was kept of it (`whole`); or things have come to
    // be over a column that is at rest, to be kept with what is kept of
    // it.
    virtual void rest(Rested rested, bool whole) = 0;
};

// A keeper that keeps nothing and has nothing to give.
[[nodiscard]] Keeper& nobody();

// What is kept of things with every column at rest: no things, since each
// column's are its keeper's, nothing said to a thing, and each column's
// unused ids given back.
[[nodiscard]] ThingsKept at_rest(ThingsKept kept);

// A thing that is solid and still: a box, from its lowest corner.
struct Still {
    ThingId id = 0;
    world::Position low;
    world::Vec3 size;

    bool operator==(const Still& other) const {
        return id == other.id && low.sector == other.low.sector && low.offset == other.low.offset &&
               size == other.size;
    }
};

// The name of the kind a player's character is, which is seen like any
// other thing and has no rule here.
inline constexpr std::string_view kCharacterKind = "character";
// The name of the kind that is each partition's own rule.
inline constexpr std::string_view kPartitionKind = "partition";

// The things of a simulation that are not players' characters: whose each
// is, where it is, what it carries, and the turns their rules take.
//
// Things that lie are kept by the column of sectors they are over. Those
// over a column a player's character is over or beside are awake: their
// rules have turns. The rest are at rest: they are not here but with a
// keeper (Keeper), and nothing happens to them; but a column is awake for
// the tick in which the world says something to its partition. A thing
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
// A tick has four parts: it begins, with where the characters stand; the
// partitions' rules and the things' take their turns; each character's own
// rule takes a turn of the same shape, as the simulation moves it; and it
// ends, when what each turn asked for is done, or not (sim/thing.h).
class Things {
public:
    explicit Things(Kinds kinds);
    ~Things();
    Things(const Things&) = delete;
    Things& operator=(const Things&) = delete;
    Things(Things&&) = delete;
    Things& operator=(Things&&) = delete;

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

    // Every column that has anything of things over it, lowest first. And
    // one column whole: all there is over it, with what the characters
    // over it hold, and what has been said to them; having it be exactly
    // what is given, in place of whatever was there; having nothing be
    // over it; and its hash, with sectors counted from the column itself.
    // Between ticks.
    [[nodiscard]] std::vector<world::Sector> occupied() const;
    [[nodiscard]] ColumnThings over(world::Sector column,
                                    const std::vector<ThingId>& characters) const;
    void put_over(ColumnThings all, const std::vector<ThingId>& characters);
    void drop_over(world::Sector column, const std::vector<ThingId>& characters);
    [[nodiscard]] std::uint64_t hash_over(std::uint64_t hash, world::Sector column,
                                          const std::vector<ThingId>& characters) const;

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
    // The world gives a thing to lie at a place, whoever had it. Between
    // ticks.
    void lay(ThingId id, const world::Position& at);
    // Everything a character holds, and all that those things hold, lowest
    // id first; the same, taken out, as the character is; and put in, as
    // the character is: of what is given, only what is that character's,
    // and is not here already. Between ticks.
    [[nodiscard]] std::vector<Thing> holding(ThingId by) const;
    std::vector<Thing> take_held(ThingId by);
    void hold(ThingId by, std::vector<Thing> things);

    // A tick begins: the players' characters as they stand, for the things
    // to see. The columns no longer near one go to rest, and those newly
    // near one wake. What was said in the tick before is to be heard.
    void begin(std::vector<Seen> characters);
    // The turns of the partitions that are awake and of the things in
    // them, lowest column and lowest id first.
    void take_turns();
    // A turn for a character's own rule.
    [[nodiscard]] std::unique_ptr<Turn> turn_of(ThingId character);
    // The tick ends: what each turn asked for is done, in the order the
    // turns were taken, or none of it is; and what was said is on its way.
    void end();

    // The still, solid things over a column or one beside it, lowest id
    // first.
    [[nodiscard]] std::vector<Still> stills_near(world::Sector column) const;

    // The things that walk and are awake, lowest id first, and where each
    // is; the velocity one was told to go at in the tick being taken; and
    // where one has got to, and how fast it is going, as the tick ends.
    [[nodiscard]] std::vector<std::pair<ThingId, world::Position>> walking() const;
    [[nodiscard]] world::Vec3 going(ThingId id) const;
    void moved(ThingId id, const world::Position& place, world::Vec3 velocity);

    // Every thing, awake or at rest, lying or held, lowest id first: one
    // that is held is given no place here. What a thing or a character
    // itself holds, lowest id first. And what a thing carries.
    [[nodiscard]] std::vector<Seen> all() const;
    [[nodiscard]] std::vector<Seen> held(ThingId by) const;
    [[nodiscard]] const Value* carried(ThingId id, std::string_view name) const;

    [[nodiscard]] ThingsKept save() const;
    void restore(const ThingsKept& kept);

private:
    class Taking;
    struct Column {
        Values carrying;
        Ids ids;
        // Lowest id first.
        std::vector<Thing> things;
    };
    // What one turn asked for, in the order it asked: something carried,
    // a thing given, one destroyed, one made, something said.
    struct Carry {
        ThingId id = 0;
        std::string name;
        Value value;
    };
    struct Give {
        ThingId id = 0;
        Where where;
    };
    struct Destroy {
        ThingId id = 0;
    };
    struct ToWorld {
        Message message;
    };
    using Steps = std::vector<std::variant<Carry, Give, Destroy, Thing, Due, ToWorld>>;
    struct Asked {
        // The column the turn was taken over, whose partition nought is.
        world::Sector column;
        Steps steps;
    };

    [[nodiscard]] const Thing* thing(ThingId id) const;
    [[nodiscard]] Thing* thing(ThingId id);
    [[nodiscard]] const Seen* character(ThingId id) const;
    [[nodiscard]] const world::Position* place_of(const Thing& thing) const;
    [[nodiscard]] bool there(ThingId id) const;
    [[nodiscard]] ThingId top(ThingId id) const;
    [[nodiscard]] bool is_over(ThingId id, world::Sector column,
                               const std::vector<ThingId>& characters) const;
    [[nodiscard]] std::optional<world::Sector> home(ThingId id) const;
    [[nodiscard]] bool within_reach(world::Sector column, ThingId id) const;
    [[nodiscard]] bool holds(ThingId holder, ThingId id) const;
    [[nodiscard]] bool beside(world::Sector column, world::Sector other) const;
    [[nodiscard]] bool can(const Asked& asked) const;
    void done(Asked asked);
    void put(Thing made);
    [[nodiscard]] Thing take(ThingId id);
    void destroy(ThingId id);
    void drop_unheld();
    [[nodiscard]] Rested rested(world::Sector column) const;
    void rest(world::Sector column);

    Kinds kinds_;
    // Who keeps the columns at rest: its own, until it is given another.
    std::unique_ptr<Keeper> own_;
    Keeper* keeper_;
    std::map<world::Sector, Column> columns_;
    std::map<ThingId, world::Sector> where_;
    // The things that are held, by what holds them, lowest id first; and
    // what holds each.
    std::map<ThingId, std::vector<Thing>> held_;
    std::map<ThingId, ThingId> holder_;
    IdAllocator allocator_;
    // Whether its ids are given it, and who is told of those it hands out.
    bool given_ids_ = false;
    std::function<void(world::Sector, IdRange)> granted_;
    // Said, to be heard in the next tick.
    std::vector<Due> due_;
    std::vector<Told> told_;
    // For the tick that is being taken: the characters, which columns are
    // awake, what each thing and each partition hears, what each turn has
    // asked for, and as the tick ends, what has been changed in it.
    std::vector<Seen> characters_;
    std::set<world::Sector> awake_;
    std::map<ThingId, std::vector<Message>> hearing_;
    std::map<world::Sector, std::vector<Message>> partitions_hearing_;
    std::vector<Asked> asked_;
    std::set<ThingId> changed_;
    std::vector<Due> sent_;
    std::map<ThingId, world::Vec3> going_;
    // What was said across columns in the tick last taken; and to the
    // world.
    std::vector<std::pair<world::Sector, world::Sector>> crossed_;
    std::vector<Message> said_;
};

} // namespace sim
