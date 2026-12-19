#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "world/made_dungeon.h"
#include "world/places.h"
#include "world/position.h"
#include "world/site.h"
#include "world/trail.h"

// What the things of the world are kept as: see record/fields.h. Anything
// that keeps one, in a store or to send it, includes this.
//
// A cell, a sector and a step in metres are each a list of three numbers,
// east, up and south; everything else is a map of its fields by name.
namespace world {

[[nodiscard]] record::Value kept(const Cell& cell);
[[nodiscard]] bool kept_as(const record::Value& value, Cell& cell);
[[nodiscard]] record::Value kept(const Sector& sector);
[[nodiscard]] bool kept_as(const record::Value& value, Sector& sector);
[[nodiscard]] record::Value kept(const Vec3& metres);
[[nodiscard]] bool kept_as(const record::Value& value, Vec3& metres);

template <typename Fields> void describe(Fields& fields, Position& position) {
    fields("sector", position.sector);
    fields("offset", position.offset);
}

template <typename Fields> void describe(Fields& fields, Box& box) {
    fields("low", box.low);
    fields("size", box.size);
}

template <typename Fields> void describe(Fields& fields, Cutting& cutting) {
    fields("length", cutting.length);
    fields("top", cutting.top);
    fields("rims", cutting.rims);
    fields("back", cutting.back);
    fields("out", cutting.out);
    fields("plinth_bottom", cutting.plinth_bottom);
    fields("approach", cutting.approach);
}

template <typename Fields> void describe(Fields& fields, Site& site) {
    fields("envelope", site.envelope);
    fields("cutting", site.cutting);
    fields("tower", site.tower);
}

// What is kept of a site that has been placed: where it is, and the seed
// its dungeon is made from again whenever it is read back.
template <typename Fields> void describe(Fields& fields, Placement& placement) {
    fields("site", placement.site);
    fields("seed", placement.seed);
}

template <typename Fields> void describe(Fields& fields, Stay& stay) {
    fields("at", stay.at);
    fields("since", stay.since);
    fields("seconds", stay.seconds);
}

template <typename Fields> void describe(Fields& fields, Trail& trail) {
    fields("played", trail.played);
    fields("stays", trail.stays);
}

template <typename Fields> void describe(Fields& fields, Player& player) {
    fields("number", player.number);
    fields("name", player.name);
    fields("start", player.start);
    fields("sites", player.sites);
    fields("entered", player.entered);
    fields("done", player.done);
    fields("trail", player.trail);
    fields("feet", player.feet);
    fields("keys", player.keys);
}

template <typename Fields> void describe(Fields& fields, Unlocked& unlocked) {
    fields("taken", unlocked.taken);
    fields("opened", unlocked.opened);
}

} // namespace world
