#pragma once

#include "sim/objects.h"
#include "sim/sim.h"
#include "store/store.h"
#include "world/position.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace game {

constexpr std::uint64_t kForgetTicks = std::uint64_t{600} * sim::kTicksPerSecond;

// Stores sleeping columns, and forgets them later (docs/saved-world.md). A new or
// forgotten column is bare: it lacks what the world places there.
class ColumnStore final : public sim::ColumnStorage {
public:
    // With no `store`, everything stays in memory. `on_wake` gets each column that
    // wakes.
    ColumnStore(store::Store* store, std::uint64_t now,
                std::function<void(const sim::ColumnContents&)> on_wake);

    [[nodiscard]] sim::ColumnContents load(world::Sector column) override;
    void save(sim::ColumnContents contents, bool replace) override;

    // Adds all changed columns to `batch`, or every column if `lost`: an
    // earlier write failed. `in_simulation` is what the simulation has now.
    void save(store::Batch& batch, const std::vector<sim::ColumnContents>& in_simulation,
              bool lost);

    // Call in every tick. Forgets at most one column, which may have to be read.
    void forget_next(std::uint64_t now);
    // Only true for awake columns.
    [[nodiscard]] bool is_bare(world::Sector column) const;
    void set_filled(world::Sector column);

private:
    [[nodiscard]] sim::ColumnContents load_column(world::Sector column);

    store::Store* store_;
    std::function<void(const sim::ColumnContents&)> on_wake_;
    std::map<world::Sector, sim::ColumnContents> sleeping_;
    std::set<world::Sector> awake_;
    // Sleeping columns that differ from the store.
    std::set<world::Sector> unsaved_;
    std::set<world::Sector> stored_; // has a record in the store
    std::set<world::Sector> bare_;
    std::uint64_t now_;
    std::map<world::Sector, std::uint64_t> forget_at_;
};

} // namespace game
