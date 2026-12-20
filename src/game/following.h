#pragma once

#include "game/carried.h"
#include "game/locks.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/places.h"

#include <memory>

namespace game {

// The ground of a land for whichever chunk is asked for: blocks of the
// made-up land, and of the land of a map the surface that is drawn of it.
// The land is read as it is when the ground is made, holes and all, and
// must outlive the ground.
sim::Ground land_ground_of(const world::Land& land);

// What has been placed in the world near a square, for a simulation. The
// places must outlive what is given back.
sim::Nearby placed_near(const world::Places& places);

// The game's world as one that follows a host has it: its level, the sites
// that have been put in it, and a simulation of its own. Whoever keeps it
// in step gives it what was done between ticks and what was asked in each
// (session/replica.h), and knows no more of it than that.
//
// Something else in the program keeps a physics::Runtime, and the land of
// a map that the level's land is made from, for as long as this is.
class Following {
public:
    // With the rules of the kinds of thing there are: as the host has them.
    Following(world::Dungeon level, sim::Kinds kinds);

    // One thing done between ticks. False if it cannot be: a site that is
    // not the next, or a mode for a character that is not there.
    [[nodiscard]] bool change(const Change& change);

    // One tick taken with what is asked.
    void step(const Inputs& inputs, const Rules& rules);

    // Has the simulation be at a tick, with nothing in it; has a part of
    // it be exactly what is given; drops a part; and drops every part
    // there is anything in but those named, lowest first.
    void begin(std::uint64_t tick);
    void put(Part part);
    void drop(Where part);
    void hold_only(const std::vector<Where>& parts);

    // Makes this stand as another does. False if that cannot be done.
    [[nodiscard]] bool match(const Following& other);

    [[nodiscard]] const Simulation& simulation() const {
        return *simulation_;
    }
    // The level, with a hole in its land over each site that is in the
    // world.
    [[nodiscard]] const world::Dungeon& level() const {
        return level_;
    }

private:
    [[nodiscard]] bool site(const Sited& sited);
    void placed();

    world::Dungeon level_;
    world::Places places_;
    std::unique_ptr<Simulation> simulation_;
};

} // namespace game
