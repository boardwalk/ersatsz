#pragma once

#include "host/link.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/places.h"

#include <cstdint>
#include <map>
#include <memory>

// What a client has of a host that is somewhere else: nothing of the
// host's own, only what it is told over a link (host/link.h).
namespace remote {

// A simulation kept in step with a host's by what the host tells a client
// that follows it (host::Follow), and by nothing else. It is made from the
// level the host told (World), given each site as it is told (Placed),
// begun from how the host's simulation stood (Began), and then given each
// tick (Ticked). After each it stands as the host's did after that tick.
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
    [[nodiscard]] bool began(const host::Began& began);
    [[nodiscard]] bool begun() const {
        return begun_;
    }

    // Whether a tick can be taken yet: it is the one after the last, and
    // every site it puts in the world has been told.
    [[nodiscard]] bool ready_for(const host::Ticked& ticked) const;

    // One tick, as the host took it. False if the simulation does not come
    // out as the host's did, which nothing but a fault brings about: the
    // tick could not be taken yet, or the two have come apart.
    [[nodiscard]] bool ticked(const host::Ticked& ticked);

    // The parts of a tick, for a simulation that looks ahead of the host:
    // one thing done between ticks, which is false if it is a site that
    // was not told; and one tick taken with what is asked.
    [[nodiscard]] bool change(const host::Change& change);
    void step(const sim::Inputs& inputs, const sim::Rules& rules);

    // Makes this stand as another does, which was told the same sites.
    // False if that cannot be done.
    [[nodiscard]] bool match(const Replica& other);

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
    // The sites told, by number.
    std::map<std::uint32_t, world::Placement> told_;
    std::unique_ptr<sim::Simulation> simulation_;
    bool begun_ = false;
};

} // namespace remote
