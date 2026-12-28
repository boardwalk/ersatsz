#pragma once

#include "places/places.h"
#include "places/trail.h"
#include "world/encoding.h"

// Saves and sends places and players.
namespace places {

template <typename Fields> void describe(Fields& fields, Placement& placement) {
    fields("kind", placement.kind);
    fields("plan", placement.plan);
    fields("area", placement.area);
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
    fields("places_entered", player.places_entered);
    fields("places_finished", player.places_finished);
    fields("trail", player.trail);
}

} // namespace places
