#pragma once

#include "sim/objects.h"
#include "store/store.h"
#include "world/position.h"

#include <functional>
#include <map>
#include <set>
#include <vector>

namespace game {

// Stores sleeping columns. Those that slept since the world was opened stay in
// memory, and the rest are read from the store when they wake.
class ColumnStore final : public sim::ColumnStorage {
public:
    // With no `store`, everything stays in memory. `on_wake` is called with
    // the contents of each column that wakes.
    ColumnStore(store::Store* store, std::function<void(const sim::ColumnContents&)> on_wake);

    [[nodiscard]] sim::ColumnContents load(world::Sector column) override;
    void store(sim::ColumnContents contents, bool replace) override;

    // Adds all changed columns to `batch`, or every column if `lost`: an
    // earlier write failed. `in_simulation` is what the simulation has now.
    void save(store::Batch& batch, const std::vector<sim::ColumnContents>& in_simulation,
              bool lost);

private:
    [[nodiscard]] sim::ColumnContents load_column(world::Sector column);

    store::Store* store_;
    std::function<void(const sim::ColumnContents&)> on_wake_;
    // Every column that has gone to sleep since the world was opened.
    std::map<world::Sector, sim::ColumnContents> sleeping_;
    std::set<world::Sector> awake_;
    // Sleeping columns that differ from the store.
    std::set<world::Sector> unsaved_;
    // Columns that have a record in the store.
    std::set<world::Sector> stored_;
};

} // namespace game
