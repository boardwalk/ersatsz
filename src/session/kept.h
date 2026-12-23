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
    fields("leaving", ticked.leaving);
    fields("changes", ticked.changes);
    fields("given", ticked.given);
    fields("coming", ticked.coming);
    fields("begins", ticked.begins);
    fields("inputs", ticked.inputs);
    fields("rules", ticked.rules);
    fields("after", ticked.after);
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
[[nodiscard]] record::Value encode(const Looking& looking);
[[nodiscard]] bool decode(const record::Value& value, Looking& looking);

template <typename Fields> void describe(Fields& fields, Began& began) {
    fields("before", began.before);
    fields("tick", began.tick);
    fields("holds", began.holds);
    fields("parts", began.parts);
    fields("looks", began.looks);
}

} // namespace session
