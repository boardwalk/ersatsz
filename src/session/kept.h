#pragma once

#include "game/encoding.h"
#include "record/fields.h"
#include "record/value.h"
#include "session/said.h"

// What the machinery's own things hold, to send them: see record/fields.h.
// What they carry of the game's, the game says (game/encoding.h).
namespace session {

template <typename Fields> void describe(Fields& fields, Input& input) {
    fields("seat", input.seat);
    fields("input", input.input);
    fields("tick", input.tick);
}

template <typename Fields> void describe(Fields& fields, LookUpdate& looked) {
    fields("seat", looked.seat);
    fields("look", looked.look);
}

template <typename Fields> void describe(Fields& fields, Follow& follow) {
    fields("resend", follow.resend);
}

template <typename Fields> void describe(Fields& fields, FollowProgress& reached) {
    fields("received", reached.received);
    fields("predicted", reached.predicted);
    fields("newest", reached.newest);
}

template <typename Fields> void describe(Fields& /*fields*/, FollowStopped& /*dropped*/) {}

template <typename Fields> void describe(Fields& fields, TickUpdate& ticked) {
    fields("tick", ticked.tick);
    fields("dropped_parts", ticked.dropped_parts);
    fields("changes", ticked.changes);
    fields("full_parts", ticked.full_parts);
    fields("empty_parts", ticked.empty_parts);
    fields("start_changes", ticked.start_changes);
    fields("inputs", ticked.inputs);
    fields("rules", ticked.rules);
    fields("full_parts_after", ticked.full_parts_after);
    fields("hash", ticked.hash);
    fields("ticks_early", ticked.ticks_early);
    fields("looks", ticked.looks);
}

template <typename Fields> void describe(Fields& fields, SeatAssigned& seated) {
    fields("seat", seated.seat);
    fields("entity", seated.entity);
}

template <typename Fields> void describe(Fields& fields, SeatCleared& unseated) {
    fields("seat", unseated.seat);
}

// A character and how its player looks, as a list of the two.
[[nodiscard]] record::Value encode(const CharacterLook& looking);
[[nodiscard]] bool decode(const record::Value& value, CharacterLook& looking);

template <typename Fields> void describe(Fields& fields, FollowStarted& began) {
    fields("changes", began.changes);
    fields("tick", began.tick);
    fields("held_parts", began.held_parts);
    fields("parts", began.parts);
    fields("looks", began.looks);
}

} // namespace session
