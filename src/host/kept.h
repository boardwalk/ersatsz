#pragma once

#include "host/level.h"
#include "host/link.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/kept.h"
#include "world/kept.h"

// What the things a client asks and is told hold, to send them: see
// record/fields.h and host/wire.h.
namespace host {

// One thing done to the simulation between ticks: a list of its name and
// what it holds.
[[nodiscard]] record::Value kept(const Change& change);
[[nodiscard]] bool kept_as(const record::Value& value, Change& change);

template <typename Fields> void describe(Fields& fields, List& list) {
    fields("seat", list.seat);
}

template <typename Fields> void describe(Fields& fields, Join& join) {
    fields("seat", join.seat);
    fields("character", join.character);
    fields("name", join.name);
}

template <typename Fields> void describe(Fields& fields, Leave& leave) {
    fields("seat", leave.seat);
}

// A look goes as a list of whole numbers: the sector of the eye and how far
// into it, the same of what it looks at, how much wider it sees, and
// whether it is behind a portal and whether it jumped.
[[nodiscard]] record::Value kept(const Look& look);
[[nodiscard]] bool kept_as(const record::Value& value, Look& look);

template <typename Fields> void describe(Fields& fields, Input& input) {
    fields("seat", input.seat);
    fields("input", input.input);
    fields("tick", input.tick);
}

template <typename Fields> void describe(Fields& fields, Looked& looked) {
    fields("seat", looked.seat);
    fields("look", looked.look);
}

template <typename Fields> void describe(Fields& fields, Mode& mode) {
    fields("seat", mode.seat);
    fields("mode", mode.mode);
    fields("on", mode.on);
}

template <typename Fields> void describe(Fields& fields, Place& place) {
    fields("seat", place.seat);
    fields("feet", place.feet);
}

template <typename Fields> void describe(Fields& fields, Follow& follow) {
    fields("again", follow.again);
}

template <typename Fields> void describe(Fields& fields, Reached& reached) {
    fields("told", reached.told);
    fields("ahead", reached.ahead);
}

template <typename Fields> void describe(Fields& fields, Recipe& recipe) {
    fields("kind", recipe.kind);
    fields("with", recipe.with);
}

template <typename Fields> void describe(Fields& fields, Character& character) {
    fields("number", character.number);
    fields("name", character.name);
    fields("done", character.done);
    fields("played", character.played);
    fields("playing", character.playing);
}

template <typename Fields> void describe(Fields& fields, Characters& characters) {
    fields("seat", characters.seat);
    fields("characters", characters.characters);
}

template <typename Fields> void describe(Fields& fields, Welcome& welcome) {
    fields("seat", welcome.seat);
    fields("number", welcome.number);
    fields("name", welcome.name);
    fields("character", welcome.character);
    fields("start", welcome.start);
    fields("feet", welcome.feet);
}

template <typename Fields> void describe(Fields& fields, Refused& refused) {
    fields("seat", refused.seat);
    fields("why", refused.why);
}

template <typename Fields> void describe(Fields& fields, Going& going) {
    fields("seat", going.seat);
    fields("site", going.site);
    fields("done", going.done);
}

template <typename Fields> void describe(Fields& fields, Left& left) {
    fields("seat", left.seat);
}

// A character and how its player looks, as a list of the two.
[[nodiscard]] record::Value kept(const Looking& looking);
[[nodiscard]] bool kept_as(const record::Value& value, Looking& looking);

template <typename Fields> void describe(Fields& fields, Began& began) {
    fields("snapshot", began.snapshot);
    fields("sites", began.sites);
    fields("looks", began.looks);
}

template <typename Fields> void describe(Fields& /*fields*/, Dropped& /*dropped*/) {}

template <typename Fields> void describe(Fields& fields, Denied& denied) {
    fields("seat", denied.seat);
}

template <typename Fields> void describe(Fields& fields, LoggedIn& logged_in) {
    fields("seat", logged_in.seat);
    fields("name", logged_in.name);
    fields("flags", logged_in.flags);
}

// A realm and a proof go as bytes.
[[nodiscard]] record::Value kept(const Accounts& accounts);
[[nodiscard]] bool kept_as(const record::Value& value, Accounts& accounts);
[[nodiscard]] record::Value kept(const Login& login);
[[nodiscard]] bool kept_as(const record::Value& value, Login& login);

template <typename Fields> void describe(Fields& fields, Added& added) {
    fields("character", added.character);
    fields("spawn", added.spawn);
    fields("keys", added.keys);
}

template <typename Fields> void describe(Fields& fields, Removed& removed) {
    fields("character", removed.character);
}

template <typename Fields> void describe(Fields& fields, Carried& carried) {
    fields("taken", carried.taken);
    fields("opened", carried.opened);
}

template <typename Fields> void describe(Fields& fields, Sited& sited) {
    fields("site", sited.site);
}

template <typename Fields> void describe(Fields& fields, Moded& moded) {
    fields("character", moded.character);
    fields("modes", moded.modes);
}

template <typename Fields> void describe(Fields& fields, Ticked& ticked) {
    fields("tick", ticked.tick);
    fields("changes", ticked.changes);
    fields("inputs", ticked.inputs);
    fields("rules", ticked.rules);
    fields("hash", ticked.hash);
    fields("early", ticked.early);
    fields("looks", ticked.looks);
}

} // namespace host
