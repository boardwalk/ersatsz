#pragma once

#include "account/account.h"
#include "host/level.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/places.h"
#include "world/position.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// What goes between the host and a client of it. A client does not reach
// into the host for what the world is, or to change it: it asks, and it is
// told, and each thing asked or told is whole in itself, with nothing in it
// that points into the host, so that it could as well go to another machine.
//
// A host may have several clients, each with a link of its own. A client
// may have several players, each in a seat of its own: a number the client
// chooses for it, which is how it and the host speak of that player from
// when they ask to join until they leave.
//
// A host that keeps a world keeps accounts in it, and every player there
// has one: a name and a password (account/account.h), which a seat says
// before anything else is asked for it. Who plays is a character of that
// account's, each with a name of its own that no other character on the
// host has: one the host keeps, or a new one. A host that keeps nothing
// has no accounts, and every character there is new and has no name.
namespace host {

using Seat = std::uint32_t;

// A point in the world to within a 256th of a metre: its sector, and how
// far into the sector it is along each axis, in 256ths of a metre.
struct Spot {
    world::Sector sector;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint16_t z = 0;

    bool operator==(const Spot&) const = default;
};
[[nodiscard]] Spot spot_of(const world::Position& position);
[[nodiscard]] world::Position position_of(const Spot& spot);

// How a player looks at the world, which only their client knows: where
// their camera is and the point it looks at; how much wider than usual it
// sees, in ten-thousandths of a radian; whether it is still on the near
// side of a portal their character has gone through; and whether it has
// jumped from where it was, and not moved there.
//
// It is not part of the simulation, and nothing in the world goes by it.
// A client says it each tick, beside what its player asks (Looked), and
// the host only passes it on to whoever follows the simulation, so that
// any of them can see the world as that player does, to within a tick.
struct Look {
    Spot eye;
    Spot aim;
    std::int16_t wider = 0;
    bool behind = false;
    bool jumped = false;

    bool operator==(const Look&) const = default;
};

// ---- What a client asks ----

// Which characters there are for a seat to play: on a host that keeps
// accounts, those of the account the seat has said is its own.
struct List {
    Seat seat = 0;
};

// A player joining, in a seat no player of the client's is in: as the
// character kept under a number, which the host gave it; or as a new one,
// called `name` on a host that keeps accounts, which is the account's from
// then on.
struct Join {
    Seat seat = 0;
    std::optional<std::uint64_t> character;
    std::string name;
};

// A player leaving: their character goes out of the world, and is kept.
// The seat is nobody's from then on, whether anyone was playing in it or
// had only said who they were: whoever sits there next says who they are.
struct Leave {
    Seat seat = 0;
};

// What a player asks of their character: in the next tick, or with `tick`
// in the tick that leaves the simulation at that one, which is how a
// client that is ahead of the host says when it meant. Something asked for
// a tick that has been taken is taken in the next; nothing asked for a
// tick, the character goes on as it was asked last, for a while.
struct Input {
    Seat seat = 0;
    sim::Input input;
    std::uint64_t tick = 0;
};

// How the player in a seat looks at the world now: said each tick, and
// soon out of date, so that one lost on the way is made up for by the
// next. The host passes it on and does nothing else with it.
struct Looked {
    Seat seat = 0;
    Look look;
};

// A player's character put in a mode of the simulation's, or taken out of
// it (sim::kFlying and the like): a way of getting about and looking at
// things while the game is made, and not part of the game. It is not what
// a player asks in a tick, but something said to the host once, as a
// command would be, which the host does or does not let.
struct Mode {
    Seat seat = 0;
    std::uint8_t mode = 0;
    bool on = false;
};

// A player's character put down at `feet`, as one new to the world there.
struct Place {
    Seat seat = 0;
    world::Position feet;
};

// Who the player in a seat is: the name of an account, and the proof that
// goes with its password (account/account.h). A name the host has not
// heard makes an account with that proof. Asked of a host that keeps
// accounts, for a seat nobody is playing in, before anything else is asked
// for it; asked again, the seat is another account's.
struct Login {
    Seat seat = 0;
    std::string name;
    account::Proof proof{};
};

// To be told all that happens to the simulation, a tick at a time: by a
// client that has a simulation of its own to keep in step with the host's,
// as one on another machine has to. It is told how the simulation stands
// (Began), and from then on of every tick (Ticked).
//
// With `again`, what it is told of a tick may be lost on the way: the
// client says how far it has got (Reached), and until it has said it has a
// tick, it is told that tick again now and then, a few of them each tick.
struct Follow {
    bool again = false;
};

// How far a client that follows has got: the last tick it has been told
// of, with every one before it; and the tick its own simulation has looked
// ahead to, which is the one it last asked something for.
struct Reached {
    std::uint64_t told = 0;
    std::uint64_t ahead = 0;
};

using Asked = std::variant<List, Join, Leave, Input, Mode, Place, Follow, Reached, Login, Looked>;

// ---- What a client is told ----

// The first thing told to a client: the level the players are in, as it is
// before anything has been placed in it, and what it is made from, if
// something that makes levels made it (host/level.h). Between machines
// only the recipe goes, and the client makes the level.
struct World {
    Recipe made_from;
    world::Dungeon level;
};

// Told after the level: whether the host keeps accounts, and its realm if
// it does. One that does lets a player in only once their seat has said
// who they are (Login), and only as one of that account's characters,
// whichever client they are of.
struct Accounts {
    bool kept = false;
    account::Realm realm{};
};

// The player in a seat is who they said: the account's name as it is kept,
// and what it is let do that others are not. Or they are not: the name is
// no name, the proof is not the account's, or someone is playing in the
// seat.
struct LoggedIn {
    Seat seat = 0;
    std::string name;
    std::vector<std::string> flags;
};
struct Denied {
    Seat seat = 0;
};

// A character there is to play: the number it is kept under and its name,
// how many sites it has been through, how many seconds it has been played,
// and whether someone is playing it now.
struct Character {
    std::uint64_t number = 0;
    std::string name;
    std::size_t done = 0;
    std::uint32_t played = 0;
    bool playing = false;
};

// The characters there are for a seat, lowest number first: what was asked
// for with List.
struct Characters {
    Seat seat = 0;
    std::vector<Character> characters;
};

// A player has joined: which character they play, by number and by name;
// which character of the simulation is theirs; where going back takes it;
// and where it is put.
struct Welcome {
    Seat seat = 0;
    std::uint64_t number = 0;
    std::string name;
    sim::CharacterId character = 0;
    world::Position start;
    world::Position feet;
};

// A player has not joined, and why, in a word: someone is playing that
// character already (kPlaying); what a new one was to be called is no name
// a character can have (kNoName), or is another's on this host (kNameTaken);
// or anything else, as that the seat has a player in it or has not said
// who they are. They may ask again.
struct Refused {
    Seat seat = 0;
    std::string why;

    static constexpr std::string_view kPlaying = "playing";
    static constexpr std::string_view kNoName = "name";
    static constexpr std::string_view kNameTaken = "taken";
};

// A site that has been placed in the world: each one there is, oldest
// first, after the world, and then each as it is placed. Every client is
// told.
struct Placed {
    world::PlacedSite site;
};

// Where a player's way through the world has got to: the site they are
// going to, if there is one, and how many they have been through. Told in
// a world as they join, and again whenever it changes.
struct Going {
    Seat seat = 0;
    std::optional<std::uint32_t> site;
    std::size_t done = 0;

    bool operator==(const Going&) const = default;
};

// A player has left, as was asked for their seat: their character is out
// of the world, and the seat is nobody's.
struct Left {
    Seat seat = 0;
};

// How a character's player looks at the world.
struct Looking {
    sim::CharacterId character = 0;
    Look look;
};

// How the simulation stands, for a client that asked to follow it: all
// that changes in it, and how many of the sites that have been told are in
// the world already. Any told after that many is in the world only from
// the tick that says so. And how each player whose client has said looks
// at the world.
struct Began {
    sim::Snapshot snapshot;
    std::uint32_t sites = 0;
    std::vector<Looking> looks;
};

// One thing done to the simulation between two ticks.
//
// A character put in, standing at `spawn` and holding `keys`.
struct Added {
    sim::CharacterId character = 0;
    world::Position spawn;
    std::vector<std::uint64_t> keys;
};
// A character taken out.
struct Removed {
    sim::CharacterId character = 0;
};
// The keys that are taken and the doors that are open made to be these.
struct Carried {
    std::vector<std::uint64_t> taken;
    std::vector<std::uint64_t> opened;
};
// The site told with this number is in the world.
struct Sited {
    std::uint32_t site = 0;
};
// A character made to be in these modes and no others.
struct Moded {
    sim::CharacterId character = 0;
    std::uint8_t modes = 0;
};
using Change = std::variant<Added, Removed, Carried, Sited, Moded>;

// A tick that has been taken, for a client that follows the simulation:
// what was done to the simulation since the tick before, in order; what was
// asked of each character in it and the rules it was taken by; and after
// it, which tick the simulation is at and its hash. A simulation that began
// as the host's stood, and is given each tick's changes and then stepped
// with what was asked, stands as the host's does: that is all that changes
// the host's.
//
// `early` is how many ticks ahead of this one the client had looked, as far
// as the host had heard when it took the tick, if it had heard: what a
// client keeps a little over nought, for what it asks to come in time.
//
// `looks` is how each player whose way of looking at the world has changed
// since the tick before looks at it now: beside the simulation, not in it.
struct Ticked {
    std::uint64_t tick = 0;
    std::vector<Change> changes;
    sim::Inputs inputs;
    sim::Rules rules;
    std::uint64_t hash = 0;
    std::optional<std::int64_t> early;
    std::vector<Looking> looks;
};

// The host has stopped telling a client that follows of ticks: it had not
// said for ten seconds that it had them. To go on, the client asks to
// follow again, and begins from how the simulation stands then.
struct Dropped {};

using Told = std::variant<World, Characters, Welcome, Refused, Placed, Going, Began, Ticked,
                          Dropped, Accounts, LoggedIn, Denied, Left>;

// The way between the host and a client in its own program: what each has
// sent that the other has not taken yet, in the order it was sent.
struct Link {
    std::deque<Asked> asked;
    std::deque<Told> told;
};

} // namespace host
