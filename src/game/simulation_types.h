#pragma once

#include "physics/runtime.h"
#include "places/places.h"
#include "sim/sim.h"
#include "world/position.h"

#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

// The parts of the simulation that the session code handles without looking
// inside: the simulation itself, each player's input, the changes made between
// ticks, and each player's camera.
namespace game {

using sim::Input;
using sim::Inputs;
using sim::Rules;
using sim::Snapshot;
using Entity = sim::CharacterId;
using sim::Simulation;

// A client may hold only some parts. A part matches the host's if every part
// it can affect in a tick is there too (session::Game::find_parts_in_reach).
using PartId = world::Sector;
using Part = sim::ColumnSnapshot;

[[nodiscard]] inline PartId get_column(const world::Position& place) {
    const world::Sector sector = world::normalize(place).sector;
    return {sector.x, 0, sector.z};
}

[[nodiscard]] PartId get_part(const Simulation& simulation, Entity entity);

// Exactly one must exist while any simulation does.
using physics::Runtime;

// Combines the inputs of two ticks into one.
[[nodiscard]] inline Input merge_inputs(const Input& earlier, Input later) {
    return sim::merge_inputs(earlier, std::move(later));
}

// An input like those that players send, for training the wire's compression.
[[nodiscard]] inline Input make_sample_input() {
    return sim::make_sample_input();
}

// Guesses the next input when none has arrived: the last one.
[[nodiscard]] inline Input predict_input(Input input) {
    return sim::predict_input(std::move(input));
}

// A position rounded to 1/256 m, as an offset from the sector's corner.
struct Spot {
    world::Sector sector;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint16_t z = 0;

    bool operator==(const Spot&) const = default;
};
[[nodiscard]] Spot make_spot(const world::Position& position);
[[nodiscard]] world::Position get_position(const Spot& spot);

// A player's camera, for replays. `extra_fov` is in 1/10,000 radians, and
// `behind_portal` is set if only the character has gone through.
struct Look {
    Spot eye;
    Spot aim;
    std::int16_t extra_fov = 0;
    bool behind_portal = false;
    bool jumped = false;
    bool map_open = false;

    bool operator==(const Look&) const = default;
};

// The changes made between ticks. A follower that applies them all, with the
// same inputs, matches the host. kName is part of the format.
struct CharacterAdded {
    static constexpr std::string_view kName = "character_added";
    sim::CharacterObjects added;
};
// The host may keep the character and what it holds, to add it again.
struct CharacterRemoved {
    static constexpr std::string_view kName = "character_removed";
    sim::CharacterId character = 0;
};
// More contents for a column: those stored of one that wakes at the next tick, or a new
// object that the host brings.
struct ContentsAdded {
    static constexpr std::string_view kName = "contents_added";
    world::Sector column;
    sim::Values values;
    std::vector<sim::Object> objects;
};
// Handled by the script of the partition at `at`.
struct PartitionMessage {
    static constexpr std::string_view kName = "partition_message";
    world::Position at;
    std::string name;
    sim::Values values;
};
// A player's request, for their character's next turn.
struct RequestMade {
    static constexpr std::string_view kName = "request_made";
    sim::CharacterId character = 0;
    std::string name;
    sim::Values values;
};
// A place that may be added soon, so that a follower can make its dungeon in the
// background. It changes nothing yet.
struct PlaceComing {
    static constexpr std::string_view kName = "place_coming";
    places::PlaceId id = 0;
    places::Placement placement;
};
// Followers only have the places over the parts they hold.
struct PlaceAdded {
    static constexpr std::string_view kName = "place_added";
    places::PlaceId id = 0;
    places::Placement placement;
};
struct PlaceRemoved {
    static constexpr std::string_view kName = "place_removed";
    places::PlaceId id = 0;
};
// More ids for the objects created over a column.
struct IdsGranted {
    static constexpr std::string_view kName = "ids_granted";
    world::Sector column;
    sim::IdRange range;
};
// From the next tick on, everyone runs the scripts of this version. A follower that
// does not have them yet has to wait for them.
struct ScriptsSwitched {
    static constexpr std::string_view kName = "scripts_switched";
    std::uint32_t version = 0;
};

// A new tick rate from the next tick on. `tick` was the last one of the old rate, with
// the world time `time`.
struct ClockSet {
    static constexpr std::string_view kName = "clock_set";
    std::uint32_t ticks_per_second = timing::TickRate::kDefault;
    std::uint64_t tick = 0;
    double time = 0.0;
};

// Replaces all of the character's modes.
struct ModesSet {
    static constexpr std::string_view kName = "modes_set";
    sim::CharacterId character = 0;
    std::uint8_t modes = 0;
};
using Change = std::variant<CharacterAdded, CharacterRemoved, ContentsAdded, PartitionMessage,
                            RequestMade, PlaceComing, PlaceAdded, PlaceRemoved, ModesSet,
                            IdsGranted, ScriptsSwitched, ClockSet>;

} // namespace game
