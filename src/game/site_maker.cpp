#include "game/site_maker.h"

#include "logging/logging.h"

#include <exception>
#include <mutex>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.sites");

template <typename Make>
std::shared_ptr<const places::PlacedSite> make_or_log(places::SiteId id, const Make& make) {
    try {
        return std::make_shared<const places::PlacedSite>(make());
    } catch (const std::exception& error) {
        logging::log_warning(kLog, "could not make the site {}: {}", id, error.what());
        return nullptr;
    }
}

} // namespace

std::shared_ptr<const places::PlacedSite>
SharedSites::make_exterior(places::SiteId id, const places::Placement& placement) const {
    return make_or_log(
        id, [&] { return places::make_placed_exterior(*dungeons_, land_, id, placement); });
}

std::shared_ptr<const places::PlacedSite> SharedSites::make(places::SiteId id,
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
    if (std::shared_ptr<const places::PlacedSite> made = entry->made.lock();
        made && entry->placement == placement) {
        return made;
    }
    std::shared_ptr<const places::PlacedSite> made =
        make_or_log(id, [&] { return places::make_placed_site(*dungeons_, land_, id, placement); });
    entry->placement = placement;
    entry->made = made;
    return made;
}

void SiteMaker::start(places::SiteId id, const places::Placement& placement) {
    if (const auto job = jobs_.find(id); job != jobs_.end() && job->second.placement == placement) {
        return;
    }
    jobs_.insert_or_assign(
        id, Job{
                .placement = placement,
                .task = work::start_task([sites = sites_, id, placement = placement] {
                    return sites->make(id, placement);
                }),
            });
}

std::shared_ptr<const places::PlacedSite> SiteMaker::finish(places::SiteId id,
                                                            const places::Placement& placement) {
    const auto job = jobs_.extract(id);
    if (job.empty() || job.mapped().placement != placement) {
        return sites_->make(id, placement);
    }
    return job.mapped().task.take();
}

void SiteMaker::cancel(places::SiteId id) {
    jobs_.erase(id);
}

} // namespace game
