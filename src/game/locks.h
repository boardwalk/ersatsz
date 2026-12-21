#pragma once

#include "assets/assets.h"
#include "game/carried.h"
#include "places/places.h"
#include "sim/scripts.h"
#include "sim/thing.h"
#include "world/level.h"
#include "world/position.h"

#include <vector>

// The kinds of thing there are, and what the world says of a lock and of a
// site. All of it is here in the header, for a program that has a
// simulation and no host to say the same.
namespace game {

// The rules of the kinds of thing there are: the scripts in assets/kinds
// (sim/scripts.h). The host and whoever follows it have the same.
[[nodiscard]] inline sim::Kinds kinds() {
    return sim::scripted_kinds(assets::find("kinds"));
}

// What the world says to have a lock's key lie where it lies, and its door
// be shut: each to the partition over where it is, which sees to it if it
// is not so already (assets/kinds/partition.luau).
[[nodiscard]] inline Heard key_lies(const world::Lock& lock) {
    return {
        .at = lock.key,
        .what = "key",
        .with = {{"at", lock.key}, {"id", static_cast<double>(lock.id)}},
    };
}

[[nodiscard]] inline Heard door_shut(const world::Lock& lock) {
    const world::Position low = world::position_of(lock.door.low);
    return {
        .at = low,
        .what = "door",
        .with =
            {
                {"at", low},
                {"id", static_cast<double>(lock.id)},
                {"size", world::to_metres(lock.door.size)},
            },
    };
}

// What the world tells the simulation when a lock is no more, as the site
// it was of is changed or taken away: to the partition over where its key
// lay, and to the one over its door, each of which takes away what it has
// of it. A key that someone holds is left with them.
[[nodiscard]] inline std::vector<Heard> lock_gone(const world::Lock& lock) {
    const world::Position door = world::position_of(lock.door.low);
    return {
        {.at = lock.key, .what = "gone", .with = {{"id", static_cast<double>(lock.id)}}},
        {.at = door, .what = "gone", .with = {{"id", static_cast<double>(lock.id)}}},
    };
}

// What the world says to have a site stand in the simulation, as the thing
// whose rule sees who goes into its dungeon and who comes out of it
// (assets/kinds/site.luau): to the partition over the lowest corner of its
// envelope, where it lies. And what it says when the site is no more.
[[nodiscard]] inline Heard site_stands(const places::PlacedSite& site) {
    const world::Box& envelope = site.placement.site.envelope;
    const world::Position low = world::position_of(envelope.low);
    return {
        .at = low,
        .what = "site",
        .with =
            {
                {"at", low},
                {"id", static_cast<double>(site.number)},
                {"out", world::from_to(low, world::position_of(site.placement.site.cutting.out))},
                {"size", world::to_metres(envelope.size)},
            },
    };
}

[[nodiscard]] inline Heard site_gone(const places::PlacedSite& site) {
    return {
        .at = world::position_of(site.placement.site.envelope.low),
        .what = "site_gone",
        .with = {{"id", static_cast<double>(site.number)}},
    };
}

} // namespace game
