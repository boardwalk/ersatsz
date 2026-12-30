#include "game/column_store.h"

#include "logging/logging.h"
#include "record/fields.h"
#include "record/struct_cbor.h"
#include "sim/encoding.h"
#include "sim/state_hash.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <format>
#include <limits>
#include <optional>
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
    double seconds = 0.0; // world time
};

template <typename Fields> void describe(Fields& fields, ForgetTime& time) {
    fields("column", time.column);
    fields("seconds", time.seconds);
}

bool is_empty(const sim::ColumnContents& contents) {
    return contents.values.empty() && contents.objects.empty();
}

// Replaces those that are there already, since a save can come before the simulation hands
// an object over.
void add_objects(sim::ColumnContents& column, const std::vector<sim::Object>& objects) {
    std::erase_if(column.objects, [&](const sim::Object& each) {
        return std::ranges::contains(objects, each.id, &sim::Object::id);
    });
    column.objects.append_range(objects);
    std::ranges::sort(column.objects, {}, &sim::Object::id);
}

// The world time when the object is not needed any more: zero for one that does not
// say, and infinity for one that stays.
double get_decay_time(const sim::Object& object) {
    const auto* seconds = std::get_if<double>(sim::find_value(object.values, sim::kDecaysAt));
    return seconds != nullptr ? *seconds : 0.0;
}

// Removes the objects whose time has come. One that holds another, or is held,
// stays as long as the other. Returns the next world time that one can go, or infinity.
double remove_forgotten(std::vector<sim::Object>& objects, double now) {
    std::map<sim::ObjectId, sim::ObjectId> owners;
    for (const sim::Object& each : objects) {
        owners.emplace(each.id, each.owner);
    }
    const auto find_top = [&](sim::ObjectId id) {
        for (std::size_t steps = 0; steps < owners.size(); ++steps) {
            const auto owner = owners.find(id);
            if (owner == owners.end() || !owner->second) {
                break;
            }
            id = owner->second;
        }
        return id;
    };
    double next = std::numeric_limits<double>::infinity();
    std::set<sim::ObjectId> kept;
    for (const sim::Object& each : objects) {
        if (const double decays_at = get_decay_time(each); decays_at > now) {
            kept.insert(find_top(each.id));
            next = std::min(next, decays_at);
        }
    }
    std::erase_if(objects,
                  [&](const sim::Object& each) { return !kept.contains(find_top(each.id)); });
    return next;
}

} // namespace

ColumnStore::ColumnStore(store::Store* store, double now,
                         std::function<void(const sim::ColumnContents&)> on_wake)
    : store_(store), on_wake_(std::move(on_wake)), now_(now) {
    const std::optional<std::string> bytes =
        store_ != nullptr ? store_->get(kForgetTimesKey) : std::nullopt;
    if (!bytes) {
        return;
    }
    std::vector<ForgetTime> times;
    if (!record::decode_cbor(*bytes, times)) {
        logging::log_error(kLog, "could not read when to forget the saved columns");
        return;
    }
    for (const ForgetTime& time : times) {
        forget_at_.emplace(time.column, time.seconds);
        earliest_forget_ = std::min(earliest_forget_, time.seconds);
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
    SavedColumn saved;
    if (!record::decode_cbor(*bytes, saved)) {
        // Going on would save an empty one over it.
        logging::log_error(kLog, "could not read the saved column {} east, {} south", column.x,
                           column.z);
        std::abort();
    }
    if (saved.is_bare) {
        bare_.insert(column);
    }
    saved.contents.column = column;
    return std::move(saved.contents);
}

sim::ColumnContents ColumnStore::load(world::Sector column) {
    sim::ColumnContents loaded = load_column(column);
    // Its turn to be forgotten may not have come yet, because that is one column a tick.
    if (const auto due = forget_at_.find(column); due != forget_at_.end() && due->second <= now_) {
        static_cast<void>(remove_forgotten(loaded.objects, now_));
        bare_.insert(column);
    }
    // The simulation owns it from now on.
    sleeping_.erase(column);
    unsaved_.erase(column);
    forget_at_.erase(column);
    awake_.insert(column);
    update_waiting(column);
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
        add_objects(combined, contents.objects);
        sleeping_[column] = std::move(combined);
        unsaved_.insert(column);
        forget_at_.try_emplace(column, now_ + kForgetSeconds);
        earliest_forget_ = std::min(earliest_forget_, now_ + kForgetSeconds);
        return;
    }
    awake_.erase(column);
    update_waiting(column);
    // Nothing to store, and no old record to replace.
    if (is_empty(contents) && !stored_.contains(column)) {
        bare_.erase(column);
        return;
    }
    sleeping_[column] = std::move(contents);
    unsaved_.insert(column);
    forget_at_.insert_or_assign(column, now_ + kForgetSeconds);
    earliest_forget_ = std::min(earliest_forget_, now_ + kForgetSeconds);
}

void ColumnStore::forget_next(double now) {
    now_ = now;
    // Nothing is due before `earliest_forget_`, which may be too early but never too
    // late. So in most ticks the columns are not looked through.
    if (earliest_forget_ > now) {
        return;
    }
    const auto next =
        std::ranges::min_element(forget_at_, {}, [](const auto& each) { return each.second; });
    if (next == forget_at_.end() || next->second > now) {
        earliest_forget_ =
            next == forget_at_.end() ? std::numeric_limits<double>::infinity() : next->second;
        return;
    }
    const world::Sector column = next->first;
    forget_at_.erase(next);
    sim::ColumnContents contents = load_column(column);
    const std::size_t before = contents.objects.size();
    const double again = remove_forgotten(contents.objects, now);
    logging::log_debug(kLog, "forgot {} of {} objects in the column {} east, {} south",
                       before - contents.objects.size(), before, column.x, column.z);
    if (std::isfinite(again)) {
        forget_at_.emplace(column, again);
        earliest_forget_ = std::min(earliest_forget_, again);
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

void ColumnStore::update_waiting(world::Sector column) {
    if (awake_.contains(column) && bare_.contains(column)) {
        waiting_.insert(column);
    } else {
        waiting_.erase(column);
    }
}

void ColumnStore::set_filled(world::Sector column) {
    bare_.erase(column);
    update_waiting(column);
}

void ColumnStore::set_bare(world::Sector column) {
    if (!awake_.contains(column)) {
        sim::ColumnContents contents = load_column(column);
        // One without a record is bare whenever it wakes.
        if (!stored_.contains(column) && is_empty(contents)) {
            return;
        }
        sleeping_[column] = std::move(contents);
        unsaved_.insert(column);
    }
    bare_.insert(column);
    update_waiting(column);
}

void ColumnStore::save(store::Batch& batch, const std::vector<sim::ColumnContents>& in_simulation) {
    const auto write = [&](const sim::ColumnContents& column_data) {
        if (!is_empty(column_data)) {
            const SavedColumn saved{
                .contents = column_data,
                .is_bare = bare_.contains(column_data.column),
            };
            // Little changes in most columns between two saves.
            sim::StateHasher hasher(column_data.column);
            hasher.add(saved);
            const std::uint64_t hash = hasher.get_hash();
            const auto before = written_.find(column_data.column);
            if (before != written_.end() && before->second == hash) {
                return;
            }
            written_.insert_or_assign(column_data.column, hash);
            batch.put(make_key(column_data.column), record::encode_cbor(saved));
            stored_.insert(column_data.column);
            return;
        }
        written_.erase(column_data.column);
        if (stored_.erase(column_data.column) > 0) {
            batch.erase(make_key(column_data.column));
        }
    };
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
        add_objects(column_data, each.objects);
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
    std::map<world::Sector, double> forget_at = forget_at_;
    for (const sim::ColumnContents& each : in_simulation) {
        forget_at.try_emplace(each.column, now_ + kForgetSeconds);
    }
    std::vector<ForgetTime> times;
    times.reserve(forget_at.size());
    for (const auto& [column, seconds] : forget_at) {
        times.push_back({.column = column, .seconds = seconds});
    }
    batch.put(std::string(kForgetTimesKey), record::encode_cbor(times));
}

} // namespace game
