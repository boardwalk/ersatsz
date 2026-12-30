#include "game/place_maker.h"

#include "logging/logging.h"

#include <exception>
#include <mutex>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.places");

template <typename Make>
std::shared_ptr<const places::Place> make_or_log(sim::ObjectId id, const Make& make) {
    try {
        return std::make_shared<const places::Place>(make());
    } catch (const std::exception& error) {
        logging::log_warning(kLog, "could not make the place {}: {}", id, error.what());
        return nullptr;
    }
}

} // namespace

SharedPlaces::SharedPlaces(script::Version version, const script::SharedScripts& scripts,
                           world::Land land)
    : land_(std::move(land)) {
    add_scripts(version, scripts);
}

void SharedPlaces::add_scripts(script::Version version, const script::SharedScripts& scripts) {
    if (find_dungeons(version)) {
        return;
    }
    // Reads the scripts, so it is made before the lock is taken.
    const dungeon::SharedGenerator dungeons = std::make_shared<const dungeon::Generator>(scripts);
    const std::scoped_lock lock(mutex_);
    dungeons_.try_emplace(version, dungeons);
}

void SharedPlaces::forget_old_scripts(script::Version in_use) {
    const std::scoped_lock lock(mutex_);
    std::erase_if(dungeons_, [&](const auto& each) { return each.first.get_next() < in_use; });
}

dungeon::SharedGenerator SharedPlaces::find_dungeons(script::Version version) const {
    const std::scoped_lock lock(mutex_);
    const auto found = dungeons_.find(version);
    return found == dungeons_.end() ? nullptr : found->second;
}

std::shared_ptr<const places::Place>
SharedPlaces::make_exterior(script::Version version, sim::ObjectId id,
                            const places::Placement& placement) const {
    const dungeon::SharedGenerator dungeons = find_dungeons(version);
    if (!dungeons) {
        return nullptr;
    }
    return make_or_log(
        id, [&] { return places::make_placed_exterior(*dungeons, land_, id, placement); });
}

std::shared_ptr<const places::Place> SharedPlaces::make(script::Version version, sim::ObjectId id,
                                                        const places::Placement& placement) {
    const dungeon::SharedGenerator dungeons = find_dungeons(version);
    if (!dungeons) {
        return nullptr;
    }
    std::shared_ptr<Entry> entry;
    {
        const std::scoped_lock lock(mutex_);
        // Nobody else can have an entry that only the map holds.
        std::erase_if(entries_, [](const auto& each) {
            Entry& old = *each.second;
            // The thread that had it may only just have written it.
            const std::unique_lock own(old.mutex, std::try_to_lock);
            return each.second.use_count() == 1 && own.owns_lock() && old.made.expired();
        });
        std::shared_ptr<Entry>& known = entries_[{version, id}];
        if (!known) {
            known = std::make_shared<Entry>();
        }
        entry = known;
    }
    const std::scoped_lock lock(entry->mutex);
    if (std::shared_ptr<const places::Place> made = entry->made.lock();
        made && entry->placement == placement) {
        return made;
    }
    std::shared_ptr<const places::Place> made =
        make_or_log(id, [&] { return places::make_place(*dungeons, land_, id, placement); });
    entry->placement = placement;
    entry->made = made;
    return made;
}

void PlaceMaker::start(script::Version version, sim::ObjectId id,
                       const places::Placement& placement) {
    if (const auto job = jobs_.find(id); job != jobs_.end() && job->second.version == version &&
                                         job->second.placement == placement) {
        return;
    }
    jobs_.insert_or_assign(
        id, Job{
                .version = version,
                .placement = placement,
                .task = work::start_task([places = places_, version, id, placement = placement] {
                    return places->make(version, id, placement);
                }),
            });
}

std::shared_ptr<const places::Place> PlaceMaker::finish(script::Version version, sim::ObjectId id,
                                                        const places::Placement& placement) {
    const auto job = jobs_.extract(id);
    if (job.empty() || job.mapped().version != version || job.mapped().placement != placement) {
        return places_->make(version, id, placement);
    }
    return job.mapped().task.take();
}

void PlaceMaker::cancel(sim::ObjectId id) {
    jobs_.erase(id);
}

} // namespace game
