#pragma once

#include "game/encoding.h"
#include "record/fields.h"
#include "record/value.h"
#include "session/messages.h"

// The fields of the session's messages, to send them. See record/fields.h.
namespace session {

template <typename Fields> void describe(Fields& fields, Input& input) {
    fields("seat", input.seat);
    fields("input", input.input);
    fields("tick", input.tick);
}

template <typename Fields> void describe(Fields& fields, LookUpdate& update) {
    fields("seat", update.seat);
    fields("look", update.look);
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
    fields("dropped_parts", update.dropped_parts);
    fields("changes", update.changes);
    fields("full_parts", update.full_parts);
    fields("empty_parts", update.empty_parts);
    fields("start_changes", update.start_changes);
    fields("inputs", update.inputs);
    fields("rules", update.rules);
    fields("full_parts_after", update.full_parts_after);
    fields("hash", update.hash);
    fields("ticks_early", update.ticks_early);
    fields("looks", update.looks);
}

template <typename Fields> void describe(Fields& fields, SeatAssigned& assigned) {
    fields("seat", assigned.seat);
    fields("entity", assigned.entity);
}

template <typename Fields> void describe(Fields& fields, SeatCleared& cleared) {
    fields("seat", cleared.seat);
}

[[nodiscard]] record::Value encode(const CharacterLook& look);
[[nodiscard]] bool decode(const record::Value& value, CharacterLook& look);

template <typename Fields> void describe(Fields& fields, FollowStarted& started) {
    fields("changes", started.changes);
    fields("tick", started.tick);
    fields("held_parts", started.held_parts);
    fields("parts", started.parts);
    fields("looks", started.looks);
}

} // namespace session
