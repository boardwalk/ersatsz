#include "game/column_store.h"

#include "logging/logging.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/encoding.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace game {

namespace {

const logging::Tag kLog("game");

std::string make_key(world::Sector column) {
    return std::format("column/{}/{}", column.x, column.z);
}

constexpr std::string_view kForgetTimesKey = "world/forget_times";

// A column's record in the store.
struct SavedColumn {
    sim::ColumnContents contents;
    bool is_bare = false;
};

template <typename Fields> void describe(Fields& fields, SavedColumn& saved) {
    describe(fields, saved.contents);
    fields("is_bare", saved.is_bare);
}

struct ForgetTime {
    world::Sector column;
    std::uint64_t tick = 0;
};

template <typename Fields> void describe(Fields& fields, ForgetTime& time) {
    fields("column", time.column);
    fields("tick", time.tick);
}

bool is_empty(const sim::ColumnContents& contents) {
    return contents.values.empty() && contents.objects.empty();
}

// The tick when the object is not needed any more: zero for one that does not
// say, and infinity for one that stays.
double get_decay_tick(const sim::Object& object) {
    const sim::Value* value = sim::find_value(object.values, sim::kDecaysAt);
    const double* seconds = value != nullptr ? std::get_if<double>(value) : nullptr;
    return seconds != nullptr ? *seconds * double{sim::kTicksPerSecond} : 0.0;
}

// Removes the objects whose time has come. One that holds another, or is held,
// stays as long as the other. Returns the next time that one can go, or infinity.
double remove_forgotten(std::vector<sim::Object>& objects, double now) {
    std::map<sim::ObjectId, sim::ObjectId> owners;
    for (const sim::Object& each : objects) {
        owners.emplace(each.id, each.owner);
    }
    const auto find_top = [&](sim::ObjectId id) {
        for (std::size_t steps = 0; steps < owners.size(); ++steps) {
            const auto owner = owners.find(id);
            if (owner == owners.end() || owner->second == 0) {
                break;
            }
            id = owner->second;
        }
        return id;
    };
    double next = std::numeric_limits<double>::infinity();
    std::set<sim::ObjectId> kept;
    for (const sim::Object& each : objects) {
        if (const double tick = get_decay_tick(each); tick > now) {
            kept.insert(find_top(each.id));
            next = std::min(next, tick);
        }
    }
    std::erase_if(objects,
                  [&](const sim::Object& each) { return !kept.contains(find_top(each.id)); });
    return next;
}

} // namespace

ColumnStore::ColumnStore(store::Store* store, std::uint64_t now,
                         std::function<void(const sim::ColumnContents&)> on_wake)
    : store_(store), on_wake_(std::move(on_wake)), now_(now) {
    const std::optional<std::string> bytes =
        store_ != nullptr ? store_->get(kForgetTimesKey) : std::nullopt;
    if (!bytes) {
        return;
    }
    const std::optional<record::Value> value = record::read_cbor(*bytes);
    std::vector<ForgetTime> times;
    if (!value || !record::read_value(*value, times)) {
        logging::log_error(kLog, "could not read when to forget the saved columns");
        return;
    }
    for (const ForgetTime& time : times) {
        forget_at_.emplace(time.column, time.tick);
    }
}

sim::ColumnContents ColumnStore::load_column(world::Sector column) {
    if (const auto found = sleeping_.find(column); found != sleeping_.end()) {
        return found->second;
    }
    sim::ColumnContents loaded{.column = column, .values = {}, .objects = {}};
    const std::optional<std::string> bytes =
        store_ != nullptr ? store_->get(make_key(column)) : std::nullopt;
    if (!bytes) {
        bare_.insert(column);
        return loaded;
    }
    stored_.insert(column);
    const std::optional<record::Value> value = record::read_cbor(*bytes);
    SavedColumn saved;
    if (!value || !record::read_value(*value, saved)) {
        logging::log_error(kLog, "could not read the saved column {} east, {} south", column.x,
                           column.z);
        bare_.insert(column);
        return loaded;
    }
    if (saved.is_bare) {
        bare_.insert(column);
    }
    saved.contents.column = column;
    return std::move(saved.contents);
}

sim::ColumnContents ColumnStore::load(world::Sector column) {
    sim::ColumnContents loaded = load_column(column);
    // The simulation owns it from now on.
    sleeping_.erase(column);
    unsaved_.erase(column);
    forget_at_.erase(column);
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
        combined.objects.append_range(std::views::as_rvalue(contents.objects));
        std::ranges::sort(combined.objects, {}, &sim::Object::id);
        sleeping_[column] = std::move(combined);
        unsaved_.insert(column);
        forget_at_.try_emplace(column, now_ + kForgetTicks);
        return;
    }
    awake_.erase(column);
    // Nothing to store, and no old record to replace.
    if (is_empty(contents) && !stored_.contains(column)) {
        bare_.erase(column);
        return;
    }
    sleeping_[column] = std::move(contents);
    unsaved_.insert(column);
    forget_at_.insert_or_assign(column, now_ + kForgetTicks);
}

void ColumnStore::forget_next(std::uint64_t now) {
    now_ = now;
    const auto next =
        std::ranges::min_element(forget_at_, {}, [](const auto& each) { return each.second; });
    if (next == forget_at_.end() || next->second > now) {
        return;
    }
    const world::Sector column = next->first;
    forget_at_.erase(next);
    sim::ColumnContents contents = load_column(column);
    const std::size_t before = contents.objects.size();
    const double again = remove_forgotten(contents.objects, static_cast<double>(now));
    logging::log_debug(kLog, "forgot {} of {} objects in the column {} east, {} south",
                       before - contents.objects.size(), before, column.x, column.z);
    if (std::isfinite(again)) {
        forget_at_.emplace(column, static_cast<std::uint64_t>(std::ceil(again)));
    }
    if (is_empty(contents) && !stored_.contains(column)) {
        sleeping_.erase(column);
        unsaved_.erase(column);
        bare_.erase(column);
        return;
    }
    // An empty one stays until the store has lost its record.
    bare_.insert(column);
    sleeping_[column] = std::move(contents);
    unsaved_.insert(column);
}

bool ColumnStore::is_bare(world::Sector column) const {
    return awake_.contains(column) && bare_.contains(column);
}

void ColumnStore::set_filled(world::Sector column) {
    bare_.erase(column);
}

void ColumnStore::save(store::Batch& batch, const std::vector<sim::ColumnContents>& in_simulation,
                       bool lost) {
    const auto write = [&](const sim::ColumnContents& column_data) {
        if (!is_empty(column_data)) {
            const SavedColumn saved{
                .contents = column_data,
                .is_bare = bare_.contains(column_data.column),
            };
            batch.put(make_key(column_data.column), record::write_cbor(record::make_value(saved)));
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
        column_data.objects.append_range(each.objects);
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
    std::erase_if(sleeping_, [&](const auto& each) {
        const bool is_done = is_empty(each.second);
        if (is_done) {
            bare_.erase(each.first);
        }
        return is_done;
    });
    // If the program stops now, nobody is near the awake ones from now on.
    std::map<world::Sector, std::uint64_t> forget_at = forget_at_;
    for (const sim::ColumnContents& each : in_simulation) {
        forget_at.try_emplace(each.column, now_ + kForgetTicks);
    }
    std::vector<ForgetTime> times;
    times.reserve(forget_at.size());
    for (const auto& [column, tick] : forget_at) {
        times.push_back({.column = column, .tick = tick});
    }
    batch.put(std::string(kForgetTimesKey), record::write_cbor(record::make_value(times)));
}

} // namespace game
