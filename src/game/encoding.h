#pragma once

#include "game/level.h"
#include "game/messages.h"
#include "game/simulation_types.h"
#include "places/encoding.h"
#include "record/fields.h"
#include "record/value.h"
#include "record/variant.h"
#include "sim/encoding.h"

// The encoding of the game's messages, for sending and storing
// (record/fields.h). The names of fields and types are part of the format.
namespace game {

// Encoded as a list of numbers, since one is sent every tick.
[[nodiscard]] record::Value encode(const Look& look);
[[nodiscard]] bool decode(const record::Value& value, Look& look);

// The receiver builds the level from its recipe (MessageRestorer).
[[nodiscard]] record::Value encode(const WorldInfo& world);
[[nodiscard]] bool decode(const record::Value& value, WorldInfo& world);
[[nodiscard]] record::Value encode(const ScriptsComing& coming);
[[nodiscard]] bool decode(const record::Value& value, ScriptsComing& coming);
[[nodiscard]] record::Value encode(const AccountsInfo& accounts);
[[nodiscard]] bool decode(const record::Value& value, AccountsInfo& accounts);
[[nodiscard]] record::Value encode(const Login& login);
[[nodiscard]] bool decode(const record::Value& value, Login& login);

template <typename Fields> void describe(Fields& fields, ListCharacters& list) {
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

template <typename Fields> void describe(Fields& fields, SetMode& mode) {
    fields("seat", mode.seat);
    fields("mode", mode.mode);
    fields("on", mode.on);
}

template <typename Fields> void describe(Fields& fields, AskCharacter& ask) {
    fields("seat", ask.seat);
    fields("name", ask.name);
    fields("values", ask.values);
}

template <typename Fields> void describe(Fields& fields, MoveCharacter& move) {
    fields("seat", move.seat);
    fields("feet", move.feet);
}

template <typename Fields> void describe(Fields& fields, Recipe& recipe) {
    fields("kind", recipe.kind);
    fields("parameters", recipe.parameters);
    fields("dungeon", recipe.dungeon);
}

template <typename Fields> void describe(Fields& fields, CharacterInfo& character) {
    fields("number", character.number);
    fields("name", character.name);
    fields("sites_finished", character.sites_finished);
    fields("seconds_played", character.seconds_played);
    fields("in_use", character.in_use);
}

template <typename Fields> void describe(Fields& fields, CharacterList& characters) {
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

template <typename Fields> void describe(Fields& fields, JoinRefused& refused) {
    fields("seat", refused.seat);
    fields("reason", refused.reason);
}

template <typename Fields> void describe(Fields& fields, Command& command) {
    fields("seat", command.seat);
    fields("number", command.number);
    fields("value", command.value);
}
template <typename Fields> void describe(Fields& fields, CommandAnswer& answer) {
    fields("seat", answer.seat);
    fields("number", answer.number);
    fields("error", answer.error);
    fields("value", answer.value);
}
template <typename Fields> void describe(Fields& fields, LoginDenied& denied) {
    fields("seat", denied.seat);
    fields("wait", denied.wait);
}

template <typename Fields> void describe(Fields& fields, LoginAccepted& accepted) {
    fields("seat", accepted.seat);
    fields("name", accepted.name);
    fields("flags", accepted.flags);
}

template <typename Fields> void describe(Fields& fields, CharacterAdded& added) {
    describe(fields, added.added);
}

template <typename Fields> void describe(Fields& fields, CharacterRemoved& removed) {
    fields("character", removed.character);
}

template <typename Fields> void describe(Fields& fields, ColumnWoken& woken) {
    fields("column", woken.column);
    fields("values", woken.values);
    fields("objects", woken.objects);
}

template <typename Fields> void describe(Fields& fields, PartitionMessage& message) {
    fields("at", message.at);
    fields("name", message.name);
    fields("values", message.values);
}

template <typename Fields> void describe(Fields& fields, IdsGranted& granted) {
    fields("column", granted.column);
    fields("range", granted.range);
}

template <typename Fields> void describe(Fields& fields, RequestMade& request) {
    fields("character", request.character);
    fields("name", request.name);
    fields("values", request.values);
}

template <typename Fields> void describe(Fields& fields, ModesSet& set) {
    fields("character", set.character);
    fields("modes", set.modes);
}

template <typename Fields> void describe(Fields& fields, SiteShown& shown) {
    fields("number", shown.number);
    fields("placement", shown.placement);
    fields("is_complete", shown.is_complete);
}
template <typename Fields> void describe(Fields& fields, SiteHidden& hidden) {
    fields("number", hidden.number);
}
template <typename Fields> void describe(Fields& fields, SiteRemoved& removed) {
    fields("number", removed.number);
}

template <typename Fields> void describe(Fields& fields, ScriptsSwitched& switched) {
    fields("version", switched.version);
}
template <typename Fields> void describe(Fields& fields, ClockSet& set) {
    fields("ticks_per_second", set.ticks_per_second);
    fields("tick", set.tick);
    fields("time", set.time);
}
template <typename Fields> void describe(Fields& fields, SiteComing& coming) {
    fields("number", coming.number);
    fields("placement", coming.placement);
}
template <typename Fields> void describe(Fields& fields, SiteAdded& added) {
    fields("number", added.number);
    fields("placement", added.placement);
}

[[nodiscard]] inline record::Value encode(const Change& change) {
    return record::make_variant_value(change);
}
[[nodiscard]] inline bool decode(const record::Value& value, Change& change) {
    return record::read_variant_value(value, change);
}

} // namespace game
