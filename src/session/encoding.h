#pragma once

#include "game/encoding.h"
#include "record/fields.h"
#include "session/messages.h"

// The fields of the session's messages, to send them. See record/fields.h.
namespace session {

template <typename Fields> void describe(Fields& fields, Input& input) {
    fields("seat", input.seat);
    fields("input", input.input);
    fields("tick", input.tick);
}

template <typename Fields> void describe(Fields& fields, Follow& follow) {
    fields("resend", follow.resend);
}

template <typename Fields> void describe(Fields& fields, FollowProgress& progress) {
    fields("received", progress.received);
    fields("predicted", progress.predicted);
    fields("newest", progress.newest);
}

template <typename Fields> void describe(Fields& /*fields*/, FollowStopped& /*stopped*/) {}

template <typename Fields> void describe(Fields& fields, TickUpdate& update) {
    fields("tick", update.tick);
    fields.add_unless_empty("dropped_parts", update.dropped_parts);
    fields.add_unless_empty("changes", update.changes);
    fields.add_unless_empty("full_parts", update.full_parts);
    fields.add_unless_empty("empty_parts", update.empty_parts);
    fields.add_unless_empty("start_changes", update.start_changes);
    fields.add_unless_empty("inputs", update.inputs);
    fields.add_unless_empty("rules", update.rules);
    fields.add_unless_empty("full_parts_after", update.full_parts_after);
    fields("hash", update.hash);
}

[[nodiscard]] inline record::Value encode(const SharedUpdate& shared) {
    return record::make_value(*shared.update);
}

[[nodiscard]] inline bool decode(const record::Value& value, SharedUpdate& shared) {
    auto update = std::make_shared<TickUpdate>();
    const bool is_read = record::read_value(value, *update);
    shared = {.update = std::move(update), .wire = std::make_shared<std::string>()};
    return is_read;
}

template <typename Fields> void describe(Fields& fields, Lead& lead) {
    fields("ticks", lead.ticks);
}

template <typename Fields> void describe(Fields& fields, SeatAssigned& assigned) {
    fields("seat", assigned.seat);
    fields("entity", assigned.entity);
}

template <typename Fields> void describe(Fields& fields, SeatCleared& cleared) {
    fields("seat", cleared.seat);
}

template <typename Fields> void describe(Fields& fields, FollowStarted& started) {
    fields("changes", started.changes);
    fields("tick", started.tick);
    fields("held_parts", started.held_parts);
    fields("parts", started.parts);
}

} // namespace session
