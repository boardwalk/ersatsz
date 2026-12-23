#pragma once

#include "sim/objects.h"
#include "store/store.h"
#include "world/position.h"

#include <functional>
#include <map>
#include <set>
#include <vector>

namespace game {

// The columns of a world that are at rest, kept for its simulation
// (sim::Keeper).
//
// Where there is a store, each column that has anything over it is a
// record of its own there, under column/EAST/SOUTH: read when the column
// first wakes, and written when the world is kept, if it is awake or has
// gone to rest since it was last written. So opening a world reads no
// column, and keeping it writes those near a player and those just left.
// Where there is no store they are kept here, in memory.
//
// A column that has rested since the world was opened stays here, in
// memory, as well: what is here is what is so, and the store is written
// from it and read only for a column that is not here.
class Shelf final : public sim::Keeper {
public:
    // `store` may be nothing, and must outlive this. `woke` is told what a
    // column wakes with, when that is anything, for those that follow the
    // simulation to be given the same.
    Shelf(store::Store* store, std::function<void(const sim::Rested&)> woke);

    [[nodiscard]] sim::Rested wake(world::Sector column) override;
    void rest(sim::Rested rested, bool whole) override;

    // Puts down to be written what is over each column, given what the
    // simulation has now (sim::Simulation::columns): those that are
    // awake, as they are; and those that have gone to rest, or had objects
    // come to be over them, since they were last put down. With `lost`,
    // something given to the store before could not be written: every
    // column here is put down again.
    void keep(store::Batch& batch, const std::vector<sim::Rested>& in_simulation, bool lost);

private:
    // What is kept of a column that is at rest: from here, or from the
    // store.
    [[nodiscard]] sim::Rested kept_of(world::Sector column);

    store::Store* store_;
    std::function<void(const sim::Rested&)> woke_;
    // The columns at rest that have rested since the world was opened.
    std::map<world::Sector, sim::Rested> resting_;
    // The columns that are awake: in the simulation, and not here.
    std::set<world::Sector> awake_;
    // The columns here that are not in the store as they are here.
    std::set<world::Sector> unkept_;
    // The columns known to have a record in the store.
    std::set<world::Sector> stored_;
};

} // namespace game
