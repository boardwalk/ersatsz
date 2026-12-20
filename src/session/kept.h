#pragma once

#include "game/kept.h"
#include "record/fields.h"
#include "record/value.h"
#include "session/said.h"

// What the machinery's own things hold, to send them: see record/fields.h.
// What they carry of the game's, the game says (game/kept.h).
namespace session {

template <typename Fields> void describe(Fields& fields, Input& input) {
    fields("seat", input.seat);
    fields("input", input.input);
    fields("tick", input.tick);
}

template <typename Fields> void describe(Fields& fields, Looked& looked) {
    fields("seat", looked.seat);
    fields("look", looked.look);
}

template <typename Fields> void describe(Fields& fields, Follow& follow) {
    fields("again", follow.again);
}

template <typename Fields> void describe(Fields& fields, Reached& reached) {
    fields("told", reached.told);
    fields("ahead", reached.ahead);
    fields("seen", reached.seen);
}

template <typename Fields> void describe(Fields& /*fields*/, Dropped& /*dropped*/) {}

template <typename Fields> void describe(Fields& fields, Ticked& ticked) {
    fields("tick", ticked.tick);
    fields("changes", ticked.changes);
    fields("inputs", ticked.inputs);
    fields("rules", ticked.rules);
    fields("hash", ticked.hash);
    fields("early", ticked.early);
    fields("looks", ticked.looks);
}

template <typename Fields> void describe(Fields& fields, Seated& seated) {
    fields("seat", seated.seat);
    fields("entity", seated.entity);
}

template <typename Fields> void describe(Fields& fields, Unseated& unseated) {
    fields("seat", unseated.seat);
}

// A character and how its player looks, as a list of the two.
[[nodiscard]] record::Value kept(const Looking& looking);
[[nodiscard]] bool kept_as(const record::Value& value, Looking& looking);

template <typename Fields> void describe(Fields& fields, Began& began) {
    fields("before", began.before);
    fields("snapshot", began.snapshot);
    fields("looks", began.looks);
}

} // namespace session
