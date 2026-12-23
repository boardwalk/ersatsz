// What is kept of what has been placed in the world, and of the players it
// was placed for: see world/kept.h.
#pragma once

#include "dungeon/kept.h"
#include "places/places.h"
#include "places/site.h"
#include "places/trail.h"
#include "world/kept.h"

namespace places {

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
    fields("arrival_seconds", stay.arrival_seconds);
    fields("seconds", stay.seconds);
}

template <typename Fields> void describe(Fields& fields, Trail& trail) {
    fields("seconds_played", trail.seconds_played);
    fields("stays", trail.stays);
}

template <typename Fields> void describe(Fields& fields, Player& player) {
    fields("number", player.number);
    fields("name", player.name);
    fields("start", player.start);
    fields("sites_entered", player.sites_entered);
    fields("sites_finished", player.sites_finished);
    fields("trail", player.trail);
    fields("feet", player.feet);
}

} // namespace places
