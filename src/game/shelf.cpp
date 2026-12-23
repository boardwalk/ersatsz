#include "game/shelf.h"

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

std::string key_of(world::Sector column) {
    return std::format("column/{}/{}", column.x, column.z);
}

bool empty(const sim::Rested& rested) {
    return rested.carrying.empty() && rested.objects.empty();
}

} // namespace

Shelf::Shelf(store::Store* store, std::function<void(const sim::Rested&)> woke)
    : store_(store), woke_(std::move(woke)) {}

sim::Rested Shelf::kept_of(world::Sector column) {
    if (const auto here = resting_.find(column); here != resting_.end()) {
        return here->second;
    }
    sim::Rested kept{.column = column, .carrying = {}, .objects = {}};
    const std::optional<std::string> bytes =
        store_ != nullptr ? store_->get(key_of(column)) : std::nullopt;
    if (!bytes) {
        return kept;
    }
    stored_.insert(column);
    const std::optional<record::Value> value = record::value_of_cbor(*bytes);
    if (!value || !record::read(*value, kept)) {
        logging::error(kLog, "what is kept of the objects at {} east, {} south cannot be read",
                       column.x, column.z);
        return {.column = column, .carrying = {}, .objects = {}};
    }
    kept.column = column;
    return kept;
}

sim::Rested Shelf::wake(world::Sector column) {
    sim::Rested kept = kept_of(column);
    // It is the simulation's now, and is written from there.
    resting_.erase(column);
    unkept_.erase(column);
    awake_.insert(column);
    if (!empty(kept) && woke_) {
        woke_(kept);
    }
    return kept;
}

void Shelf::rest(sim::Rested rested, bool whole) {
    const world::Sector column = rested.column;
    if (!whole) {
        // Objects that have come to be over a column at rest, beside what
        // is kept of it.
        sim::Rested kept = kept_of(column);
        std::ranges::move(rested.objects, std::back_inserter(kept.objects));
        std::ranges::sort(kept.objects, {}, &sim::Object::id);
        resting_[column] = std::move(kept);
        unkept_.insert(column);
        return;
    }
    awake_.erase(column);
    // One with nothing over it, and nothing of it in the store, is not
    // kept at all.
    if (empty(rested) && !stored_.contains(column)) {
        return;
    }
    resting_[column] = std::move(rested);
    unkept_.insert(column);
}

void Shelf::keep(store::Batch& batch, const std::vector<sim::Rested>& in_simulation, bool lost) {
    const auto put = [&](const sim::Rested& kept) {
        if (!empty(kept)) {
            batch.put(key_of(kept.column), record::cbor_of(record::value_of(kept)));
            stored_.insert(kept.column);
        } else if (stored_.erase(kept.column) > 0) {
            batch.erase(key_of(kept.column));
        }
    };
    if (lost) {
        for (const auto& [column, kept] : resting_) {
            unkept_.insert(column);
        }
    }
    // Those awake, as the simulation has them: one with nothing over it
    // now is taken out of the store.
    std::set<world::Sector> seen;
    std::set<world::Sector> merged;
    for (const sim::Rested& each : in_simulation) {
        seen.insert(each.column);
        if (awake_.contains(each.column)) {
            put(each);
            continue;
        }
        // Objects that have come to be over a column at rest, and are not
        // yet handed over: written with what is kept of it. What is here
        // of it changes when they are handed over, and is put down then.
        sim::Rested kept = kept_of(each.column);
        std::ranges::copy(each.objects, std::back_inserter(kept.objects));
        std::ranges::sort(kept.objects, {}, &sim::Object::id);
        put(kept);
        merged.insert(each.column);
    }
    for (const world::Sector column : awake_) {
        if (!seen.contains(column)) {
            put({.column = column, .carrying = {}, .objects = {}});
        }
    }
    for (const world::Sector column : std::exchange(unkept_, {})) {
        const auto here = resting_.find(column);
        if (here != resting_.end() && !merged.contains(column)) {
            put(here->second);
        }
    }
}

} // namespace game
