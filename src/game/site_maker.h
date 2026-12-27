#pragma once

#include "dungeon/generator.h"
#include "places/places.h"
#include "work/work.h"
#include "world/level.h"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

namespace game {

// Makes sites with their dungeons, each only once for as long as somebody uses it.
// Every thread can use it.
class SharedSites {
public:
    // The land's map must outlive it.
    SharedSites(dungeon::SharedGenerator dungeons, world::Land land)
        : dungeons_(std::move(dungeons)), land_(std::move(land)) {}

    // Both return null if the site cannot be made there. This one waits if another
    // thread is making the same one.
    [[nodiscard]] std::shared_ptr<const places::PlacedSite>
    make(places::SiteId id, const places::Placement& placement);

    // Without the dungeon's inside. Each call makes a new one.
    [[nodiscard]] std::shared_ptr<const places::PlacedSite>
    make_exterior(places::SiteId id, const places::Placement& placement) const;

private:
    struct Entry {
        std::mutex mutex;
        places::Placement placement;
        std::weak_ptr<const places::PlacedSite> made;
    };

    dungeon::SharedGenerator dungeons_;
    world::Land land_;
    // Held only to find an entry, and never while a dungeon is made.
    std::mutex mutex_;
    std::map<places::SiteId, std::shared_ptr<Entry>> entries_;
};

// Makes sites in the background, before they are needed.
class SiteMaker {
public:
    explicit SiteMaker(std::shared_ptr<SharedSites> sites) : sites_(std::move(sites)) {}

    // Does nothing if that dungeon has been started already.
    void start(places::SiteId id, const places::Placement& placement);

    // Waits if it is not ready, and makes it now if it was not started. Returns
    // null if the dungeon cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::PlacedSite>
    finish(places::SiteId id, const places::Placement& placement);

    void cancel(places::SiteId id);

private:
    std::shared_ptr<SharedSites> sites_;
    struct Job {
        places::Placement placement;
        work::Task<std::shared_ptr<const places::PlacedSite>> task;
    };
    std::map<places::SiteId, Job> jobs_;
};

} // namespace game
