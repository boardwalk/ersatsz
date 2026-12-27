#include "game/place_maker.h"

#include "logging/logging.h"

#include <exception>
#include <mutex>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.places");

template <typename Make>
std::shared_ptr<const places::Place> make_or_log(places::PlaceId id, const Make& make) {
    try {
        return std::make_shared<const places::Place>(make());
    } catch (const std::exception& error) {
        logging::log_warning(kLog, "could not make the place {}: {}", id, error.what());
        return nullptr;
    }
}

} // namespace

std::shared_ptr<const places::Place>
SharedPlaces::make_exterior(places::PlaceId id, const places::Placement& placement) const {
    return make_or_log(
        id, [&] { return places::make_placed_exterior(*dungeons_, land_, id, placement); });
}

std::shared_ptr<const places::Place> SharedPlaces::make(places::PlaceId id,
                                                        const places::Placement& placement) {
    std::shared_ptr<Entry> entry;
    {
        const std::scoped_lock lock(mutex_);
        // Nobody else can have an entry that only the map holds.
        std::erase_if(entries_, [](const auto& each) {
            return each.second.use_count() == 1 && each.second->made.expired();
        });
        std::shared_ptr<Entry>& known = entries_[id];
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
        make_or_log(id, [&] { return places::make_place(*dungeons_, land_, id, placement); });
    entry->placement = placement;
    entry->made = made;
    return made;
}

void PlaceMaker::start(places::PlaceId id, const places::Placement& placement) {
    if (const auto job = jobs_.find(id); job != jobs_.end() && job->second.placement == placement) {
        return;
    }
    jobs_.insert_or_assign(
        id, Job{
                .placement = placement,
                .task = work::start_task([places = places_, id, placement = placement] {
                    return places->make(id, placement);
                }),
            });
}

std::shared_ptr<const places::Place> PlaceMaker::finish(places::PlaceId id,
                                                        const places::Placement& placement) {
    const auto job = jobs_.extract(id);
    if (job.empty() || job.mapped().placement != placement) {
        return places_->make(id, placement);
    }
    return job.mapped().task.take();
}

void PlaceMaker::cancel(places::PlaceId id) {
    jobs_.erase(id);
}

} // namespace game
