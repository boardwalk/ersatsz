#pragma once

#include "sim/objects.h"
#include "store/store.h"
#include "world/position.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace game {

constexpr double kForgetSeconds = 600.0;

// Stores sleeping columns, and forgets them later (docs/saved-world.md). A new or
// forgotten one is bare: it lacks what the world places. Times are world time.
class ColumnStore final : public sim::ColumnStorage {
public:
    // With no `store`, everything stays in memory. `on_wake` gets each column that
    // wakes. `now` is the world time, in seconds.
    ColumnStore(store::Store* store, double now,
                std::function<void(const sim::ColumnContents&)> on_wake);

    [[nodiscard]] sim::ColumnContents load(world::Sector column) override;
    void save(sim::ColumnContents contents, bool replace) override;

    // Adds all changed columns to `batch`. `in_simulation` is what the simulation has now.
    void save(store::Batch& batch, const std::vector<sim::ColumnContents>& in_simulation);

    // Call in every tick. Forgets at most one column, which may have to be read.
    void forget_next(double now);
    [[nodiscard]] const std::set<world::Sector>& get_waiting() const {
        return waiting_;
    }
    void set_filled(world::Sector column);
    // For a column where the world now places more.
    void set_bare(world::Sector column);

private:
    [[nodiscard]] sim::ColumnContents load_column(world::Sector column);
    void update_waiting(world::Sector column);

    store::Store* store_;
    std::function<void(const sim::ColumnContents&)> on_wake_;
    std::map<world::Sector, sim::ColumnContents> sleeping_;
    std::set<world::Sector> awake_;
    // Sleeping columns that differ from the store.
    std::set<world::Sector> unsaved_;
    std::set<world::Sector> stored_; // has a record in the store
    std::set<world::Sector> bare_;
    std::set<world::Sector> waiting_; // awake and bare
    // The hash of what was last written.
    std::map<world::Sector, std::uint64_t> written_;
    // Both are world times, in seconds.
    double now_;
    std::map<world::Sector, double> forget_at_;
    double earliest_forget_ = 0.0;
};

} // namespace game
