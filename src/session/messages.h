#pragma once

#include "game/simulation_types.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// The session's own messages between a client and a host. The game's are in
// game/messages.h. docs/session.md explains how they work together.
namespace session {

// The number of one of a client's players, which the client chooses. Zero is no seat.
struct Seat {
    std::uint32_t value = 0;

    constexpr auto operator<=>(const Seat&) const = default;
};

// Saved and sent as its number.
[[nodiscard]] inline record::Value encode(Seat seat) {
    return record::make_value(seat.value);
}

[[nodiscard]] inline bool decode(const record::Value& value, Seat& seat) {
    return record::read_value(value, seat.value);
}

// Without a `tick`, it is for the next one. A client that runs ahead names the
// tick, and late inputs are used in the next one.
struct Input {
    static constexpr std::string_view kName = "input";
    Seat seat;
    game::Input input;
    std::uint64_t tick = 0;
};

// Sent every tick. The host only passes it on to clients near the character.
struct LookUpdate {
    static constexpr std::string_view kName = "look_update";
    Seat seat;
    game::Look look;
};

// Asks for FollowStarted, and then every tick as a TickUpdate. With `resend`,
// ticks may be lost, and are sent again until they are reported.
struct Follow {
    static constexpr std::string_view kName = "follow";
    bool resend = false;
};

// The last tick received with all before it, the last one predicted, and the
// newest received at all.
struct FollowProgress {
    static constexpr std::string_view kName = "follow_progress";
    std::uint64_t received = 0;
    std::uint64_t predicted = 0;
    std::uint64_t newest = 0;
};

struct SeatAssigned {
    static constexpr std::string_view kName = "seat_assigned";
    Seat seat;
    game::Entity entity;
};
struct SeatCleared {
    static constexpr std::string_view kName = "seat_cleared";
    Seat seat;
};

struct CharacterLook {
    game::Entity character;
    game::Look look;
};

// `changes` must be applied before the parts are added. Parts with nothing in
// them are only in `held_parts`.
struct FollowStarted {
    static constexpr std::string_view kName = "follow_started";
    std::vector<game::Change> changes;
    std::uint64_t tick = 0;
    std::vector<game::PartId> held_parts;
    std::vector<game::Part> parts;
    std::vector<CharacterLook> looks;
};

// The fields are in the order to apply them, up to `hash`. It covers only the
// parts that the client holds.
struct TickUpdate {
    static constexpr std::string_view kName = "tick_update";
    std::uint64_t tick = 0;
    std::vector<game::PartId> dropped_parts;
    std::vector<game::Change> changes;
    std::vector<game::Part> full_parts;
    std::vector<game::PartId> empty_parts;
    std::vector<game::Change> start_changes;
    game::Inputs inputs;
    game::Rules rules;
    std::vector<game::Part> full_parts_after;
    std::uint64_t hash = 0;
    // Ticks that the client was ahead of this one, if the host knows.
    std::optional<std::int64_t> ticks_early;
    std::vector<CharacterLook> looks;
};

// The client was silent for too long, and must ask to follow again.
struct FollowStopped {
    static constexpr std::string_view kName = "follow_stopped";
};

} // namespace session
