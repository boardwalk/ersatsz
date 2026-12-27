#pragma once

#include "game/simulation_types.h"
#include "game/site_maker.h"
#include "land/land.h"
#include "places/places.h"
#include "script/scripts.h"
#include "world/level.h"

#include <memory>

namespace game {

// `land` is read each time ground is made, and must outlive the result.
sim::GroundSource make_land_ground(const world::Land& land);

// `places` must outlive the result.
sim::PlacedSource make_site_lookup(const places::PlacedSites& places);

// A client's copy of the world, kept in step by the host's changes and inputs.
// A physics::Runtime and the land's map must outlive it.
class FollowerWorld {
public:
    FollowerWorld(world::Level level, const script::SharedScripts& scripts,
                  timing::TickRate tick_rate);

    // Returns false if the change does not fit this world.
    [[nodiscard]] bool apply_change(const Change& change);

    void step(const Inputs& inputs, const Rules& rules);

    // Empties the simulation.
    void reset_to_tick(std::uint64_t tick);
    void put_part(Part part);
    void drop_part(PartId part);
    void keep_only(const std::vector<PartId>& parts);

    // Returns false on failure.
    [[nodiscard]] bool copy_from(const FollowerWorld& other);

    [[nodiscard]] const Simulation& get_simulation() const {
        return *simulation_;
    }
    // The land has a hole at each site.
    [[nodiscard]] const world::Level& get_level() const {
        return level_;
    }

private:
    [[nodiscard]] bool put_site(const SiteAdded& sited);
    void update_sites();

    world::Level level_;
    places::PlacedSites placed_sites_;
    SiteMaker site_maker_;
    std::unique_ptr<Simulation> simulation_;
};

} // namespace game
