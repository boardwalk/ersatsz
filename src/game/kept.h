#pragma once

#include "game/carried.h"
#include "game/level.h"
#include "game/said.h"
#include "places/kept.h"
#include "record/fields.h"
#include "record/named.h"
#include "record/value.h"
#include "sim/kept.h"

// What the game's own things hold, to send them and to keep them: see
// record/fields.h. One of several kinds goes with its name before it
// (record/named.h).
namespace game {

// A look goes as a list of whole numbers: the sector of the eye and how far
// into it, the same of what it looks at, how much wider it sees, and
// whether it is behind a portal and whether it jumped.
[[nodiscard]] record::Value kept(const Look& look);
[[nodiscard]] bool kept_as(const record::Value& value, Look& look);

// A realm and a proof go as bytes.
[[nodiscard]] record::Value kept(const Accounts& accounts);
[[nodiscard]] bool kept_as(const record::Value& value, Accounts& accounts);
[[nodiscard]] record::Value kept(const Login& login);
[[nodiscard]] bool kept_as(const record::Value& value, Login& login);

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

template <typename Fields> void describe(Fields& fields, Mode& mode) {
    fields("seat", mode.seat);
    fields("mode", mode.mode);
    fields("on", mode.on);
}

template <typename Fields> void describe(Fields& fields, Place& place) {
    fields("seat", place.seat);
    fields("feet", place.feet);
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

template <typename Fields> void describe(Fields& fields, Denied& denied) {
    fields("seat", denied.seat);
    fields("wait", denied.wait);
}

template <typename Fields> void describe(Fields& fields, LoggedIn& logged_in) {
    fields("seat", logged_in.seat);
    fields("name", logged_in.name);
    fields("flags", logged_in.flags);
}

template <typename Fields> void describe(Fields& fields, Added& added) {
    fields("character", added.character);
    fields("spawn", added.spawn);
    fields("holding", added.holding);
}

template <typename Fields> void describe(Fields& fields, Removed& removed) {
    fields("character", removed.character);
}

template <typename Fields> void describe(Fields& fields, Laid& laid) {
    fields("thing", laid.thing);
    fields("at", laid.at);
}

template <typename Fields> void describe(Fields& fields, Woke& woke) {
    fields("column", woke.column);
    fields("carrying", woke.carrying);
    fields("things", woke.things);
}

template <typename Fields> void describe(Fields& fields, Heard& heard) {
    fields("at", heard.at);
    fields("what", heard.what);
    fields("with", heard.with);
}

template <typename Fields> void describe(Fields& fields, Granted& granted) {
    fields("column", granted.column);
    fields("range", granted.range);
}

template <typename Fields> void describe(Fields& fields, Moded& moded) {
    fields("character", moded.character);
    fields("modes", moded.modes);
}

// A level goes as what it was made from, and a site as how it was placed:
// either end makes them (game::Arrival).
template <typename Fields> void describe(Fields& fields, World& world) {
    fields("made_from", world.made_from);
}

template <typename Fields> void describe(Fields& fields, Placed& placed) {
    fields("number", placed.site.number);
    fields("placement", placed.site.placement);
    fields("whole", placed.site.whole);
}
template <typename Fields> void describe(Fields& fields, Unplaced& unplaced) {
    fields("number", unplaced.number);
}
template <typename Fields> void describe(Fields& fields, Unsited& unsited) {
    fields("number", unsited.number);
}

template <typename Fields> void describe(Fields& fields, Sited& sited) {
    fields("number", sited.number);
    fields("placement", sited.placement);
}

// One thing done to the simulation between ticks: its name and what it
// holds.
[[nodiscard]] inline record::Value kept(const Change& change) {
    return record::named_of(change);
}
[[nodiscard]] inline bool kept_as(const record::Value& value, Change& change) {
    return record::read_named(value, change);
}

} // namespace game
