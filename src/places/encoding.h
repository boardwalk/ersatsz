#pragma once

#include "dungeon/encoding.h"
#include "places/places.h"
#include "places/site.h"
#include "places/trail.h"
#include "world/encoding.h"

// Saves and sends sites and players.
namespace places {

template <typename Fields> void describe(Fields& fields, Site& site) {
    fields("kind", site.kind);
    fields("envelope", site.envelope);
    fields("cutting", site.cutting);
    fields("tower", site.tower);
}

template <typename Fields> void describe(Fields& fields, Placement& placement) {
    fields("site", placement.site);
    fields("seed", placement.seed);
    fields("attempt", placement.attempt);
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
}

} // namespace places
