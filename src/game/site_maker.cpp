#include "game/site_maker.h"

#include "logging/logging.h"

#include <exception>
#include <mutex>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.sites");

// The attempt does not matter, because it is found again.
bool is_same_dungeon(const places::Placement& a, const places::Placement& b) {
    return a.site == b.site && a.seed == b.seed;
}

std::shared_ptr<const places::PlacedSite> make_site(const dungeon::Generator& dungeons,
                                                    std::uint32_t number,
                                                    const places::Placement& placement) {
    try {
        return std::make_shared<const places::PlacedSite>(
            places::make_placed_site(dungeons, number, placement));
    } catch (const std::exception& error) {
        logging::log_warning(kLog, "could not make the dungeon of site {}: {}", number,
                             error.what());
        return nullptr;
    }
}

} // namespace

std::shared_ptr<const places::PlacedSite> SharedSites::make(std::uint32_t number,
                                                            const places::Placement& placement) {
    std::shared_ptr<Entry> entry;
    {
        const std::scoped_lock lock(mutex_);
        // Nobody else can have an entry that only the map holds.
        std::erase_if(entries_, [](const auto& each) {
            return each.second.use_count() == 1 && each.second->made.expired();
        });
        std::shared_ptr<Entry>& known = entries_[number];
        if (!known) {
            known = std::make_shared<Entry>();
        }
        entry = known;
    }
    const std::scoped_lock lock(entry->mutex);
    if (std::shared_ptr<const places::PlacedSite> made = entry->made.lock();
        made && is_same_dungeon(entry->placement, placement)) {
        return made;
    }
    std::shared_ptr<const places::PlacedSite> made = make_site(*dungeons_, number, placement);
    entry->placement = placement;
    entry->made = made;
    return made;
}

void SiteMaker::start(std::uint32_t number, const places::Placement& placement) {
    if (const auto job = jobs_.find(number);
        job != jobs_.end() && is_same_dungeon(job->second.placement, placement)) {
        return;
    }
    jobs_.insert_or_assign(
        number, Job{
                    .placement = placement,
                    .task = work::start_task([sites = sites_, number, placement = placement] {
                        return sites->make(number, placement);
                    }),
                });
}

std::shared_ptr<const places::PlacedSite> SiteMaker::finish(std::uint32_t number,
                                                            const places::Placement& placement) {
    const auto job = jobs_.extract(number);
    if (job.empty() || !is_same_dungeon(job.mapped().placement, placement)) {
        return sites_->make(number, placement);
    }
    return job.mapped().task.take();
}

void SiteMaker::cancel(std::uint32_t number) {
    jobs_.erase(number);
}

} // namespace game
