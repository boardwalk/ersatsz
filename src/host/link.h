#pragma once

#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/places.h"
#include "world/position.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <variant>
#include <vector>

// What goes between the host and a client of it. A client does not reach
// into the host for what the world is, or to change it: it asks, and it is
// told, and each thing asked or told is whole in itself, with nothing in it
// that points into the host, so that it could as well go to another machine.
//
// A client may have several players, each in a seat of its own: a number
// the client chooses for it, which is how it and the host speak of that
// player from when they ask to join until they leave. Who plays is a
// character: one of those the host keeps, by its number, or a new one.
namespace host {

using Seat = std::uint32_t;

// ---- What a client asks ----

// Which characters there are to play.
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

// What a player asks of their character in the next tick.
struct Input {
    Seat seat = 0;
    sim::Input input;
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

using Asked = std::variant<List, Join, Leave, Input, Lift, Place>;

// ---- What a client is told ----

// The first thing told: the level the players are in, as it is before
// anything has been placed in it.
struct World {
    world::Dungeon level;
};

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
// simulation is theirs, and where going back takes it.
struct Welcome {
    Seat seat = 0;
    std::uint64_t number = 0;
    sim::CharacterId character = 0;
    world::Position start;
};

// A player has not joined: someone is playing that character already, or
// the seat has a player in it. They may ask again.
struct Refused {
    Seat seat = 0;
};

// A site that has been placed in the world: each one there is, oldest
// first, after the world, and then each as it is placed.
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

using Told = std::variant<World, Characters, Welcome, Refused, Placed, Going>;

// The way between the host and a client in its own program: what each has
// sent that the other has not taken yet, in the order it was sent.
struct Link {
    std::deque<Asked> asked;
    std::deque<Told> told;
};

} // namespace host
