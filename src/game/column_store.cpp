#include "game/column_store.h"

#include "logging/logging.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/kept.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game");

std::string make_key(world::Sector column) {
    return std::format("column/{}/{}", column.x, column.z);
}

bool is_empty(const sim::Rested& rested) {
    return rested.carrying.empty() && rested.objects.empty();
}

} // namespace

ColumnStore::ColumnStore(store::Store* store, std::function<void(const sim::Rested&)> on_wake)
    : store_(store), on_wake_(std::move(on_wake)) {}

sim::Rested ColumnStore::load_column(world::Sector column) {
    if (const auto found = sleeping_.find(column); found != sleeping_.end()) {
        return found->second;
    }
    sim::Rested loaded{.column = column, .carrying = {}, .objects = {}};
    const std::optional<std::string> bytes =
        store_ != nullptr ? store_->get(make_key(column)) : std::nullopt;
    if (!bytes) {
        return loaded;
    }
    stored_.insert(column);
    const std::optional<record::Value> value = record::value_of_cbor(*bytes);
    if (!value || !record::read(*value, loaded)) {
        logging::error(kLog, "could not read the saved column {} east, {} south", column.x,
                       column.z);
        return {.column = column, .carrying = {}, .objects = {}};
    }
    loaded.column = column;
    return loaded;
}

sim::Rested ColumnStore::wake(world::Sector column) {
    sim::Rested loaded = load_column(column);
    // The simulation owns it from now on.
    sleeping_.erase(column);
    unsaved_.erase(column);
    awake_.insert(column);
    if (!is_empty(loaded) && on_wake_) {
        on_wake_(loaded);
    }
    return loaded;
}

void ColumnStore::rest(sim::Rested rested, bool whole) {
    const world::Sector column = rested.column;
    if (!whole) {
        // New objects over a sleeping column, to add to what is there.
        sim::Rested combined = load_column(column);
        std::ranges::move(rested.objects, std::back_inserter(combined.objects));
        std::ranges::sort(combined.objects, {}, &sim::Object::id);
        sleeping_[column] = std::move(combined);
        unsaved_.insert(column);
        return;
    }
    awake_.erase(column);
    // Nothing to store, and no old record to replace.
    if (is_empty(rested) && !stored_.contains(column)) {
        return;
    }
    sleeping_[column] = std::move(rested);
    unsaved_.insert(column);
}

void ColumnStore::save(store::Batch& batch, const std::vector<sim::Rested>& in_simulation,
                       bool lost) {
    const auto write = [&](const sim::Rested& column_data) {
        if (!is_empty(column_data)) {
            batch.put(make_key(column_data.column), record::cbor_of(record::value_of(column_data)));
            stored_.insert(column_data.column);
        } else if (stored_.erase(column_data.column) > 0) {
            batch.erase(make_key(column_data.column));
        }
    };
    if (lost) {
        for (const auto& [column, column_data] : sleeping_) {
            unsaved_.insert(column);
        }
    }
    // An empty record removes the column from the store.
    std::set<world::Sector> seen;
    std::set<world::Sector> merged;
    for (const sim::Rested& each : in_simulation) {
        seen.insert(each.column);
        if (awake_.contains(each.column)) {
            write(each);
            continue;
        }
        // These objects are not handed over yet. Store them with the rest of the column,
        // and again once they are.
        sim::Rested column_data = load_column(each.column);
        std::ranges::copy(each.objects, std::back_inserter(column_data.objects));
        std::ranges::sort(column_data.objects, {}, &sim::Object::id);
        write(column_data);
        merged.insert(each.column);
    }
    for (const world::Sector column : awake_) {
        if (!seen.contains(column)) {
            write({.column = column, .carrying = {}, .objects = {}});
        }
    }
    for (const world::Sector column : std::exchange(unsaved_, {})) {
        const auto found = sleeping_.find(column);
        if (found != sleeping_.end() && !merged.contains(column)) {
            write(found->second);
        }
    }
}

} // namespace game
