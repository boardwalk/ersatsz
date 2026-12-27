#pragma once

#include "dungeon/generator.h"
#include "places/places.h"
#include "work/work.h"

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
    explicit SharedSites(dungeon::SharedGenerator dungeons) : dungeons_(std::move(dungeons)) {}

    // Waits if another thread is making the same one. Returns null if the dungeon
    // cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::PlacedSite>
    make(std::uint32_t number, const places::Placement& placement);

private:
    struct Entry {
        std::mutex mutex;
        places::Placement placement;
        std::weak_ptr<const places::PlacedSite> made;
    };

    dungeon::SharedGenerator dungeons_;
    // Held only to find an entry, and never while a dungeon is made.
    std::mutex mutex_;
    std::map<std::uint32_t, std::shared_ptr<Entry>> entries_;
};

// Makes sites in the background, before they are needed.
class SiteMaker {
public:
    explicit SiteMaker(std::shared_ptr<SharedSites> sites) : sites_(std::move(sites)) {}

    // Does nothing if that dungeon has been started already.
    void start(std::uint32_t number, const places::Placement& placement);

    // Waits if it is not ready, and makes it now if it was not started. Returns
    // null if the dungeon cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::PlacedSite>
    finish(std::uint32_t number, const places::Placement& placement);

    void cancel(std::uint32_t number);

private:
    std::shared_ptr<SharedSites> sites_;
    struct Job {
        places::Placement placement;
        work::Task<std::shared_ptr<const places::PlacedSite>> task;
    };
    std::map<std::uint32_t, Job> jobs_;
};

} // namespace game
