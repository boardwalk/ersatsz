#pragma once

#include "sim/ids.h"
#include "world/position.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Things: what is in the simulation, and what moves it.
//
// A thing is an id, which is its alone; a kind, which says what rule
// drives it; and an owner. One that lies somewhere is its partition's: it
// has a place in the world, which says which partition that is and
// whether it is awake. One that is held is another thing's, or a
// character's, and is wherever that is. Beside those it carries whatever
// is kept on it, by name, which the machinery writes down and reads back
// and never looks into; and one that lies may have a body.
//
// Nothing that is a thing is ever lost. It is made, by something that
// says whose it is; it is given, to another owner; and it is destroyed,
// by something that says so, and everything it holds with it, all the way
// down. Nothing else ends it, and it is never without an owner. So what
// must not be lost or had twice is a thing, and is given: it is never put
// into words and said, since what is said may not be heard.
//
// A rule has a turn for each of its things that lies and is awake, each
// tick. In it, it may read anything about any live thing near it, as the
// tick began, and ask for anything to be done to any of them: something
// carried, a thing given, made or destroyed, something said. What a turn
// asks for is done at the end of the tick, all of it or none of it: none
// if any thing it changes is no longer there, or has been changed by a
// turn taken before it in the same tick, which had not seen what this one
// would do. A turn that comes to nothing is told nothing: it sees the
// world as it is in its next turn. So what one thing does to another
// always takes a tick, and two that would change the same thing in one
// tick cannot both.
//
// Each partition has a rule of its own, with the same shape: it has a turn
// each tick before the things in it, and is what the world speaks to.
namespace sim {

// The id of a thing, where it is carried as a value among numbers.
struct Ref {
    ThingId id = 0;

    bool operator==(const Ref&) const = default;
};

// Something a thing may carry, or a message may: nothing, a truth, a
// number, text, so many metres each way, a thing's id, or a place in the
// world.
using Value =
    std::variant<std::monostate, bool, double, std::string, world::Vec3, Ref, world::Position>;

// Values by name, in the order of the names.
using Values = std::vector<std::pair<std::string, Value>>;
[[nodiscard]] const Value* value_of(const Values& values, std::string_view name);
void set_value(Values& values, std::string_view name, Value value);

// Something said by one thing to another, or by the world to a partition:
// what it is, in a word, and whatever goes with it. `from` is nought from
// the world, and from a partition's own rule.
struct Message {
    ThingId from = 0;
    std::string what;
    Values with;
};

// What any rule may know of a live thing without asking: its kind, whose
// it is, where it is and how fast it is going. `owner` is nought of one
// that lies, which is its partition's, and of a character; one that is
// held is where what holds it is.
struct Seen {
    ThingId id = 0;
    std::string_view kind;
    ThingId owner = 0;
    world::Position place;
    world::Vec3 velocity;
};

// Whose a thing is to be: a place for it to lie at, which makes it the
// partition's over that place, or the thing or character to hold it.
using Where = std::variant<world::Position, ThingId>;

// A rule's turn for one thing: what it may read, and what it may do.
class Turn {
public:
    Turn() = default;
    virtual ~Turn() = default;
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
    Turn(Turn&&) = delete;
    Turn& operator=(Turn&&) = delete;

    // The thing whose turn it is: nought in a partition's own turn.
    [[nodiscard]] virtual ThingId self() const = 0;

    // A live thing in this partition or one beside it, as it stood when
    // the tick began: nothing if there is none of that id. And something
    // it carries, by name: nothing if it carries none of that name. What
    // this turn has itself asked to be carried is read back as asked.
    [[nodiscard]] virtual std::optional<Seen> seen(ThingId id) const = 0;
    [[nodiscard]] virtual const Value* carried(ThingId id, std::string_view name) const = 0;

    // The live things within `reach` metres of the one whose turn it is
    // that lie, and the characters, lowest id first, and not itself: in a
    // partition's own turn, every thing that lies in the partition. How
    // far, each way, another is from it. And what a thing or a character
    // holds, lowest id first.
    [[nodiscard]] virtual std::vector<ThingId> near(float reach) const = 0;
    [[nodiscard]] virtual world::Vec3 toward(ThingId other) const = 0;
    [[nodiscard]] virtual std::vector<ThingId> held(ThingId by) const = 0;

    // What has been said to it since its last turn, in the order of who
    // said it.
    [[nodiscard]] virtual const std::vector<Message>& messages() const = 0;

    // Has a thing carry something, or with nothing, carry it no more:
    // nought, in a partition's own turn, is the partition itself.
    virtual void carry(ThingId id, std::string_view name, Value value) = 0;

    // Gives a thing: to lie at a place, or to be held.
    virtual void give(ThingId id, const Where& where) = 0;

    // Makes a thing of a kind, lying at a place or held, carrying what is
    // given: it is there from the next tick, and this is its id. Nought if
    // there is no such kind.
    virtual ThingId make(std::string_view kind, const Where& where, Values carrying) = 0;

    // Destroys a thing, and everything it holds.
    virtual void destroy(ThingId id) = 0;

    // Says something to another thing, which hears it in its next turn if
    // it lies somewhere then. What is said may go unheard, and nothing may
    // depend on its being heard.
    virtual void send(ThingId to, std::string what, Values with) = 0;

    // Says something to the world, which is whoever runs the simulation:
    // it hears it once the tick is taken, and does what it will about it
    // before the next. That is how a rule has something done that is not
    // the simulation's to do: something put on the land, changed there or
    // taken off it.
    virtual void world(std::string what, Values with) = 0;

    // Has its own thing go over the ground at a velocity this tick, if it
    // walks (kWalks): it stands still in a tick it is not told to go in.
    // This is done as the tick is taken, whatever comes of the turn.
    virtual void go(world::Vec3 velocity) = 0;
};

// The rule that drives the things of a kind.
class Kind {
public:
    Kind() = default;
    virtual ~Kind() = default;
    Kind(const Kind&) = delete;
    Kind& operator=(const Kind&) = delete;
    Kind(Kind&&) = delete;
    Kind& operator=(Kind&&) = delete;

    virtual void step(Turn& turn) const = 0;
};

// The kinds there are, by name: what whoever makes a simulation gives it.
// The one called "partition" is the rule of each partition; "character"
// is a player's character, which the simulation moves itself and so needs
// no rule here.
using Kinds = std::map<std::string, std::unique_ptr<Kind>, std::less<>>;

// What a thing with a still, solid body carries to say so: how big a box
// it is, in metres, from its place as the lowest corner.
inline constexpr std::string_view kBox = "box";

// What a thing that walks carries to say so, a truth: while it is awake it
// has a body like a character's, which goes over the ground the way its
// rule says each tick (Turn::go), no faster than a character runs, and
// falls. Where characters are solid to each other, it is solid to them.
inline constexpr std::string_view kWalks = "walks";

} // namespace sim
