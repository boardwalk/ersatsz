#pragma once

#include "game/carried.h"
#include "sim/scripts.h"
#include "sim/thing.h"
#include "world/dungeon.h"
#include "world/position.h"

// The kinds of thing there are, and what the world says of a lock. All of
// it is here in the header, for a program that has a simulation and no
// host to say the same.
namespace game {

// The rules of the kinds of thing there are: the scripts in assets/kinds
// (sim/scripts.h). The host and whoever follows it have the same.
[[nodiscard]] inline sim::Kinds kinds() {
    return sim::scripted_kinds("assets/kinds");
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

} // namespace game
