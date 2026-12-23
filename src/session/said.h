#pragma once

#include "game/simulation_types.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// What the machinery of a session says for itself between a host and a
// client: what a player asks of the simulation each tick, how they look at
// it, and how a client follows the simulation with one of its own. It
// names nothing of the game's but what game/simulation_types.h says it carries.
//
// Everything else that goes between them is the game's own (game/messages.h),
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
// next. The host does nothing with it but pass it on, with the tick it
// goes with, to each client that holds the part of the simulation the
// player's character is in: their own, and any whose players are near.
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
// it has to do to its own first, in order, to have what goes with the
// parts it holds and is not in them, which is the game's to say;
// the tick it is at; the parts of it the client holds, and each of those
// that has anything in it, whole; and how the player of each character
// in those parts looks at the world, as their client last said.
//
// A client holds the parts its own players' characters reach, and no
// others: one with no player holds none.
struct Began {
    static constexpr std::string_view kName = "began";
    std::vector<game::Change> before;
    std::uint64_t tick = 0;
    std::vector<game::PartId> holds;
    std::vector<game::Part> parts;
    std::vector<Looking> looks;
};

// A tick that has been taken, for a client that follows the simulation,
// as far as it has to do with the parts the client holds. In the order it
// is to be taken in:
//
//   leaving   the parts it holds no longer, which it drops
//   changes   what was done since the tick before to parts it held and
//             still holds, in order; and then what it has to do to have
//             what goes with the parts it now holds, and is not in them
//   given     parts given whole, each to be exactly that: those it comes
//             to hold that have anything in them, and those it holds that
//             something was done to that it could not be told, since
//             that touched a part it does not hold
//   coming    the parts it comes to hold with nothing given
//   begins    what the beginning of the tick brings to the parts it now
//             holds, in order: what a column wakes with, and ids
//   inputs    what was asked of each character in those parts, and the
//   rules     rules the tick was taken by
//   after     parts given whole again once the tick is taken: those that
//             something came into, in the tick, from a part it does not
//             hold
//   hash      of the parts it holds, as they then stand
//
// A simulation that began as the host's stood in those parts, and takes
// each tick so, stands in them as the host's does.
//
// `early` is how many ticks ahead of this one the client had looked, as far
// as the host had heard when it took the tick, if it had heard: what a
// client keeps a little over nought, for what it asks to come in time.
//
// `looks` is how the player of each character in the parts the client
// holds looks at the world now, where that has changed since the client
// was last told, or the character has come into those parts: beside the
// simulation, not in it.
struct Ticked {
    static constexpr std::string_view kName = "ticked";
    std::uint64_t tick = 0;
    std::vector<game::PartId> leaving;
    std::vector<game::Change> changes;
    std::vector<game::Part> given;
    std::vector<game::PartId> coming;
    std::vector<game::Change> begins;
    game::Inputs inputs;
    game::Rules rules;
    std::vector<game::Part> after;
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
