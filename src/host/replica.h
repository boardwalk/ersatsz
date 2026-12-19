#pragma once

#include "host/link.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/places.h"

#include <cstdint>
#include <map>
#include <memory>

namespace host {

// A simulation kept in step with a host's by what the host tells a client
// that follows it (Follow), and by nothing else: what a client on another
// machine has of the world as it goes on. It is made from the level the
// host told (World), given each site as it is told (Placed), begun from how
// the host's simulation stood (Began), and then given each tick (Ticked).
// After each it stands as the host's did after that tick.
//
// Something else in the program keeps a physics::Runtime, and the land of
// a map that the level's land is made from, for as long as this is.
class Replica {
public:
    explicit Replica(world::Dungeon level);

    // A site the host has told. It is in the world once a tick says so, or
    // from the beginning if it was there when the host said how things
    // stood.
    void placed(const world::PlacedSite& site);

    // Begins as the host's simulation stood. False if that cannot be done.
    [[nodiscard]] bool began(const Began& began);
    [[nodiscard]] bool begun() const {
        return begun_;
    }

    // One tick, as the host took it. False if the simulation does not come
    // out as the host's did, which nothing but a fault brings about: the
    // tick is not the one after the last, a site it names was never told,
    // or the two have come apart.
    [[nodiscard]] bool ticked(const Ticked& ticked);

    [[nodiscard]] const sim::Simulation& simulation() const {
        return *simulation_;
    }
    // The level, with a hole in its land over each site that is in the
    // world.
    [[nodiscard]] const world::Dungeon& level() const {
        return level_;
    }

private:
    // Puts the sites told up to a number into the world, in order. False
    // if one of them was not told.
    [[nodiscard]] bool site_up_to(std::uint32_t number);

    world::Dungeon level_;
    world::Places places_;
    // The sites told that are not in the world yet, by number.
    std::map<std::uint32_t, world::Placement> told_;
    std::unique_ptr<sim::Simulation> simulation_;
    bool begun_ = false;
};

} // namespace host
