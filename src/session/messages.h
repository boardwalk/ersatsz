#pragma once

#include "game/simulation_types.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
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
    std::optional<timing::Tick> tick;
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
    timing::Tick received;
    timing::Tick predicted;
    timing::Tick newest;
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

// `changes` must be applied before the parts are added. Parts with nothing in
// them are only in `held_parts`.
struct FollowStarted {
    static constexpr std::string_view kName = "follow_started";
    std::vector<game::Change> changes;
    timing::Tick tick;
    std::vector<game::PartId> held_parts;
    std::vector<game::Part> parts;
};

// Half is enough to notice a difference.
[[nodiscard]] constexpr std::uint32_t convert_hash(std::uint64_t hash) {
    return static_cast<std::uint32_t>(hash ^ (hash >> 32U));
}

// The fields are in the order to apply them, up to `hash`, for the parts that the
// client holds. `inputs` and `rules` have only what differs from the tick before.
struct TickUpdate {
    timing::Tick tick;
    std::vector<game::PartId> dropped_parts;
    std::vector<game::Change> changes;
    std::vector<game::Part> full_parts;
    std::vector<game::PartId> empty_parts;
    std::vector<game::Change> start_changes;
    game::Inputs inputs;
    std::optional<game::Rules> rules;
    std::vector<game::Part> full_parts_after;
    std::uint32_t hash = 0;
};

// A TickUpdate for all clients that hold the same parts. It is turned into bytes once.
struct SharedUpdate {
    static constexpr std::string_view kName = "shared_update";
    std::shared_ptr<const TickUpdate> update = std::make_shared<const TickUpdate>();
    std::shared_ptr<std::string> wire = std::make_shared<std::string>();
};

// The ticks between the client's last report and the tick that it predicted.
struct Lead {
    static constexpr std::string_view kName = "lead";
    std::int64_t ticks = 0;
};

// The client was silent for too long, and must ask to follow again.
struct FollowStopped {
    static constexpr std::string_view kName = "follow_stopped";
};

} // namespace session
