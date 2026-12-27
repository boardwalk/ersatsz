#include "game/site_maker.h"

#include "logging/logging.h"

#include <exception>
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

void SiteMaker::start(std::uint32_t number, const places::Placement& placement) {
    if (const auto job = jobs_.find(number);
        job != jobs_.end() && is_same_dungeon(job->second.placement, placement)) {
        return;
    }
    jobs_.insert_or_assign(
        number, Job{
                    .placement = placement,
                    .task = work::start_task([dungeons = dungeons_, number, placement = placement] {
                        return make_site(*dungeons, number, placement);
                    }),
                });
}

std::shared_ptr<const places::PlacedSite> SiteMaker::finish(std::uint32_t number,
                                                            const places::Placement& placement) {
    const auto job = jobs_.extract(number);
    if (job.empty() || !is_same_dungeon(job.mapped().placement, placement)) {
        return make_site(*dungeons_, number, placement);
    }
    return job.mapped().task.take();
}

void SiteMaker::cancel(std::uint32_t number) {
    jobs_.erase(number);
}

} // namespace game
