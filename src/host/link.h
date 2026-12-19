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
// when they ask to join until they leave. Who plays is a
// character: one of those the host keeps, by its number, or a new one.
namespace host {

using Seat = std::uint32_t;

// ---- What a client asks ----

// Which characters there are to play: on a host that keeps accounts, those
// of the client's account.
struct List {};

// A player joining, in a seat no player of the client's is in: as the
// character kept under a number, or as a new one, which the host numbers.
// A number nothing is kept under makes a new character with that number.
struct Join {
    Seat seat = 0;
    std::optional<std::uint64_t> character;
};

// A player leaving: their character goes out of the world, and is kept.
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

// A player's character taken out of the world, to fly, which is a way of
// getting about and not part of the game: it stands nowhere, and nothing
// touches it, until it is put down. It holds the keys it held.
struct Lift {
    Seat seat = 0;
};

// A player's character put down at `feet`, as one new to the world there:
// where flying leaves it.
struct Place {
    Seat seat = 0;
    world::Position feet;
};

// Who a client's players are: the name of an account, and the proof that
// goes with its password (account/account.h). A name the host has not
// heard makes an account with that proof. Asked of a host that keeps
// accounts, before anything is asked for a player.
struct Login {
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

using Asked = std::variant<List, Join, Leave, Input, Lift, Place, Follow, Reached, Login>;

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
// it does. One that does lets a client's players in only once the client
// has said who they are (Login), and only as that account's characters;
// the client in the host's own program is whoever runs the host, and is
// not asked.
struct Accounts {
    bool kept = false;
    account::Realm realm{};
};

// The client is who it said: the account's name as it is kept, what it is
// let do that others are not, and its characters, by number. Or it is not:
// the name is no name, or the proof is not the account's.
struct LoggedIn {
    std::string name;
    std::vector<std::string> flags;
    std::vector<std::uint64_t> characters;
};
struct Denied {};

// A character there is to play: the number it is kept under, how many
// sites it has been through, how many seconds it has been played, and
// whether someone is playing it now.
struct Character {
    std::uint64_t number = 0;
    std::size_t done = 0;
    std::uint32_t played = 0;
    bool playing = false;
};

// The characters there are, lowest number first: what was asked for with
// List.
struct Characters {
    std::vector<Character> characters;
};

// A player has joined: which character they play, which character of the
// simulation is theirs, where going back takes it, and where it is put.
struct Welcome {
    Seat seat = 0;
    std::uint64_t number = 0;
    sim::CharacterId character = 0;
    world::Position start;
    world::Position feet;
};

// A player has not joined: someone is playing that character already, or
// the seat has a player in it. They may ask again.
struct Refused {
    Seat seat = 0;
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

// How the simulation stands, for a client that asked to follow it: all
// that changes in it, and how many of the sites that have been told are in
// the world already. Any told after that many is in the world only from
// the tick that says so.
struct Began {
    sim::Snapshot snapshot;
    std::uint32_t sites = 0;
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
using Change = std::variant<Added, Removed, Carried, Sited>;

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
struct Ticked {
    std::uint64_t tick = 0;
    std::vector<Change> changes;
    sim::Inputs inputs;
    sim::Rules rules;
    std::uint64_t hash = 0;
    std::optional<std::int64_t> early;
};

// The host has stopped telling a client that follows of ticks: it had not
// said for ten seconds that it had them. To go on, the client asks to
// follow again, and begins from how the simulation stands then.
struct Dropped {};

using Told = std::variant<World, Characters, Welcome, Refused, Placed, Going, Began, Ticked,
                          Dropped, Accounts, LoggedIn, Denied>;

// The way between the host and a client in its own program: what each has
// sent that the other has not taken yet, in the order it was sent.
struct Link {
    std::deque<Asked> asked;
    std::deque<Told> told;
};

} // namespace host
