#pragma once

#include "physics/runtime.h"
#include "places/places.h"
#include "sim/sim.h"
#include "world/position.h"

#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

// What the machinery that runs a session carries of the game's without
// opening it (src/session): it is given these, keeps them, sends them and
// hands them back, and what they hold is the game's alone to know.
//
// What the machinery may ask of a game is little. There is a simulation
// that can be stepped a tick, hashed, saved and put back (Simulation,
// Snapshot). Each player asks something of it each tick, which can be
// compared, merged with what was asked the tick before and sent (Input,
// with the rules the tick is taken by, Rules). Things are done to it
// between ticks, which whoever follows it can be given to do the same
// (Change). What a player is, in it, has a number (Entity). And each
// player looks at the world some way that is only passed on (Look).
namespace game {

using sim::Input;
using sim::Inputs;
using sim::Rules;
using sim::Snapshot;
using Entity = sim::CharacterId;
using sim::Simulation;

// A simulation can be held in part. It is in parts, each with a place
// that names it (Where) and all that there is of it (Part): a simulation
// that has some of the parts, each exactly as another has it, takes their
// ticks as the other does, so long as it has every part that those reach
// within a tick, which the game says (session::Game::parts). A part is
// put in whole, hashed and dropped.
using Where = world::Sector;
using Part = sim::Whole;

// The part of a simulation that something in it is in.
[[nodiscard]] Where where(const Simulation& simulation, Entity entity);

// What has to be alive round every simulation in the program: exactly
// one, kept by whoever has no host of their own to keep it.
using physics::Runtime;

// How many ticks the simulation takes in a second.
constexpr std::uint32_t kTicksPerSecond = sim::kTicksPerSecond;

// What to ask in one tick when what was asked in two, one after the other,
// has to be taken at once.
[[nodiscard]] constexpr Input merged(Input earlier, Input later) {
    return sim::merged(earlier, later);
}

// What to take it to be in a tick for which nothing has been heard, by what
// was asked last: the same, but for what is done once each time it is asked.
[[nodiscard]] constexpr Input going_on(Input input) {
    return sim::going_on(input);
}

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
// side of a portal their character has gone through; whether it has
// jumped from where it was, and not moved there; and whether they are
// looking at the map (docs/map-view.md).
//
// It is not part of the simulation, and nothing in the world goes by it.
// A client says it each tick, beside what its player asks, and the host
// only passes it on, with the tick it goes with, to the clients that hold
// the part of the simulation the player's character is in: so that what
// such a client was told has how that player saw the world, to within a
// tick, and a recording of it can be played from where any of them
// looked.
struct Look {
    Spot eye;
    Spot aim;
    std::int16_t wider = 0;
    bool behind = false;
    bool jumped = false;
    bool mapped = false;

    bool operator==(const Look&) const = default;
};

// One thing done to the simulation between two ticks. Each is whole in
// itself: whoever is given every one, in order, and takes every tick with
// what was asked in it, has the simulation the host has.
//
// One thing done to the simulation between two ticks.
//
// A character put in, standing at `spawn` and holding `holding`: all it
// held when it was taken out, if it was.
struct Added {
    static constexpr std::string_view kName = "added";
    sim::CharacterId character = 0;
    world::Position spawn;
    std::vector<sim::Object> holding;
};
// A character taken out, and all it holds with it. It is away, if the
// host keeps it and what it holds to put in again, and destroyed if not:
// to whoever follows, it is gone either way.
struct Removed {
    static constexpr std::string_view kName = "removed";
    sim::CharacterId character = 0;
};
// An object given to lie at a place, whoever had it.
struct Laid {
    static constexpr std::string_view kName = "laid";
    sim::ObjectId object = 0;
    world::Position at;
};
// What a column of sectors that was at rest wakes with, at the next tick:
// what its partition's rule carries, and the objects over it. Whoever
// follows keeps nothing of a column at rest, and is given it so.
struct Woke {
    static constexpr std::string_view kName = "woke";
    world::Sector column;
    sim::Values carrying;
    std::vector<sim::Object> objects;
};
// Something the world said to the partition over a place, which its rule
// hears in its next turn.
struct Heard {
    static constexpr std::string_view kName = "heard";
    world::Position at;
    std::string what;
    sim::Values with;
};
// A site that one that follows is to have, or to have otherwise than it
// does: its number, and how it is placed now, from which it is the same
// site wherever it is made. And a site it is to have no longer. One that
// follows has the sites over the parts of the simulation it holds, which
// what is in those parts may stand on, and is told as those change.
struct Sited {
    static constexpr std::string_view kName = "sited";
    std::uint32_t number = 0;
    places::Placement placement;
};
struct Unsited {
    static constexpr std::string_view kName = "unsited";
    std::uint32_t number = 0;
};
// A column of sectors handed more ids to give the objects made over it,
// as a tick begins: by the host alone, which tells of each.
struct Granted {
    static constexpr std::string_view kName = "granted";
    world::Sector column;
    sim::IdRange range;
};

// A character made to be in these modes and no others.
struct Moded {
    static constexpr std::string_view kName = "moded";
    sim::CharacterId character = 0;
    std::uint8_t modes = 0;
};
using Change = std::variant<Added, Removed, Laid, Woke, Heard, Sited, Unsited, Moded, Granted>;

} // namespace game
