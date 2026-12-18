#pragma once

#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/places.h"
#include "world/position.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <variant>

// What goes between the host and a client of it. A client does not reach
// into the host for what the world is, or to change it: it asks, and it is
// told, and each thing asked or told is whole in itself, with nothing in it
// that points into the host, so that it could as well go to another machine.
namespace host {

// ---- What a client asks ----

// What the player asks of their character in the next tick.
struct Input {
    sim::Input input;
};

// The character put down at `feet`, as one new to the world there: where
// flying, which is a way of getting about and not part of the game, leaves
// it.
struct Place {
    world::Position feet;
};

using Asked = std::variant<Input, Place>;

// ---- What a client is told ----

// The first thing told: the level the player is in, as it is before
// anything has been placed in it; which character in the simulation is the
// player's; and where going back takes it.
struct Welcome {
    world::Dungeon level;
    sim::CharacterId character = 0;
    world::Position start;
};

// A site that has been placed in the world: each one there is, oldest
// first, after the welcome, and then each as it is placed.
struct Placed {
    world::PlacedSite site;
};

// Where the player's way through the world has got to: the site they are
// going to, if there is one, and how many they have been through. Told in
// a world, and again whenever it changes.
struct Going {
    std::optional<std::uint32_t> site;
    std::size_t done = 0;

    bool operator==(const Going&) const = default;
};

using Told = std::variant<Welcome, Placed, Going>;

// The way between the host and a client in its own program: what each has
// sent that the other has not taken yet, in the order it was sent.
struct Link {
    std::deque<Asked> asked;
    std::deque<Told> told;
};

} // namespace host
