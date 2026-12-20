#pragma once

#include "game/carried.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// What the machinery of a session says for itself between a host and a
// client: what a player asks of the simulation each tick, how they look at
// it, and how a client follows the simulation with one of its own. It
// names nothing of the game's but what game/carried.h says it carries.
//
// Everything else that goes between them is the game's own (game/said.h),
// which the machinery carries without reading. Both kinds go over the one
// link (session/link.h).
namespace session {

// A client may have several players, each in a seat of its own: a number
// the client chooses for it, which is how it and the host speak of that
// player.
using Seat = std::uint32_t;

// ---- What a client asks ----

// What a player asks of their character: in the next tick, or with `tick`
// in the tick that leaves the simulation at that one, which is how a
// client that is ahead of the host says when it meant. Something asked for
// a tick that has been taken is taken in the next; nothing asked for a
// tick, the character goes on as it was asked last, for a while.
struct Input {
    static constexpr std::string_view kName = "input";
    Seat seat = 0;
    game::Input input;
    std::uint64_t tick = 0;
};

// How the player in a seat looks at the world now: said each tick, and
// soon out of date, so that one lost on the way is made up for by the
// next. The host passes it on and does nothing else with it.
struct Looked {
    static constexpr std::string_view kName = "looked";
    Seat seat = 0;
    game::Look look;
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
    static constexpr std::string_view kName = "follow";
    bool again = false;
};

// How far a client that follows has got: the last tick it has been told
// of, with every one before it; the tick its own simulation has looked
// ahead to, which is the one it last asked something for; and the newest
// tick it has been told of at all, whether or not it has those before it,
// by which the host knows how long its telling and the client's word take
// there and back.
struct Reached {
    static constexpr std::string_view kName = "reached";
    std::uint64_t told = 0;
    std::uint64_t ahead = 0;
    std::uint64_t seen = 0;
};

// ---- What a client is told ----

// The player in a seat of the client's has something in the simulation to
// play: what they ask each tick is asked of it. And they have it no more.
// The game says when, as players join and leave.
struct Seated {
    static constexpr std::string_view kName = "seated";
    Seat seat = 0;
    game::Entity entity = 0;
};
struct Unseated {
    static constexpr std::string_view kName = "unseated";
    Seat seat = 0;
};

// How a character's player looks at the world.
struct Looking {
    game::Entity character = 0;
    game::Look look;
};

// How the simulation stands, for a client that asked to follow it: what
// was done to it before any tick that a follower has to do too, in order;
// all that changes in it; and how each player whose client has said looks
// at the world.
struct Began {
    static constexpr std::string_view kName = "began";
    std::vector<game::Change> before;
    game::Snapshot snapshot;
    std::vector<Looking> looks;
};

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
    static constexpr std::string_view kName = "ticked";
    std::uint64_t tick = 0;
    std::vector<game::Change> changes;
    game::Inputs inputs;
    game::Rules rules;
    std::uint64_t hash = 0;
    std::optional<std::int64_t> early;
    std::vector<Looking> looks;
};

// The host has stopped telling a client that follows of ticks: it had not
// said for ten seconds that it had them. To go on, the client asks to
// follow again, and begins from how the simulation stands then.
struct Dropped {
    static constexpr std::string_view kName = "dropped";
};

} // namespace session
