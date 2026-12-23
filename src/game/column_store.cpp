#include "game/column_store.h"

#include "logging/logging.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/encoding.h"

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

bool is_empty(const sim::ColumnContents& contents) {
    return contents.values.empty() && contents.objects.empty();
}

} // namespace

ColumnStore::ColumnStore(store::Store* store,
                         std::function<void(const sim::ColumnContents&)> on_wake)
    : store_(store), on_wake_(std::move(on_wake)) {}

sim::ColumnContents ColumnStore::load_column(world::Sector column) {
    if (const auto found = sleeping_.find(column); found != sleeping_.end()) {
        return found->second;
    }
    sim::ColumnContents loaded{.column = column, .values = {}, .objects = {}};
    const std::optional<std::string> bytes =
        store_ != nullptr ? store_->get(make_key(column)) : std::nullopt;
    if (!bytes) {
        return loaded;
    }
    stored_.insert(column);
    const std::optional<record::Value> value = record::read_cbor(*bytes);
    if (!value || !record::read_value(*value, loaded)) {
        logging::log_error(kLog, "could not read the saved column {} east, {} south", column.x,
                           column.z);
        return {.column = column, .values = {}, .objects = {}};
    }
    loaded.column = column;
    return loaded;
}

sim::ColumnContents ColumnStore::load(world::Sector column) {
    sim::ColumnContents loaded = load_column(column);
    // The simulation owns it from now on.
    sleeping_.erase(column);
    unsaved_.erase(column);
    awake_.insert(column);
    if (!is_empty(loaded) && on_wake_) {
        on_wake_(loaded);
    }
    return loaded;
}

void ColumnStore::save(sim::ColumnContents contents, bool replace) {
    const world::Sector column = contents.column;
    if (!replace) {
        // New objects over a sleeping column, to add to what is there.
        sim::ColumnContents combined = load_column(column);
        std::ranges::move(contents.objects, std::back_inserter(combined.objects));
        std::ranges::sort(combined.objects, {}, &sim::Object::id);
        sleeping_[column] = std::move(combined);
        unsaved_.insert(column);
        return;
    }
    awake_.erase(column);
    // Nothing to store, and no old record to replace.
    if (is_empty(contents) && !stored_.contains(column)) {
        return;
    }
    sleeping_[column] = std::move(contents);
    unsaved_.insert(column);
}

void ColumnStore::save(store::Batch& batch, const std::vector<sim::ColumnContents>& in_simulation,
                       bool lost) {
    const auto write = [&](const sim::ColumnContents& column_data) {
        if (!is_empty(column_data)) {
            batch.put(make_key(column_data.column),
                      record::write_cbor(record::make_value(column_data)));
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
    for (const sim::ColumnContents& each : in_simulation) {
        seen.insert(each.column);
        if (awake_.contains(each.column)) {
            write(each);
            continue;
        }
        // These objects are not handed over yet. Store them with the rest of the column,
        // and again once they are.
        sim::ColumnContents column_data = load_column(each.column);
        std::ranges::copy(each.objects, std::back_inserter(column_data.objects));
        std::ranges::sort(column_data.objects, {}, &sim::Object::id);
        write(column_data);
        merged.insert(each.column);
    }
    for (const world::Sector column : awake_) {
        if (!seen.contains(column)) {
            write({.column = column, .values = {}, .objects = {}});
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
