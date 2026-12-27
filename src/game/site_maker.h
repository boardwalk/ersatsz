#pragma once

#include "dungeon/generator.h"
#include "places/places.h"
#include "work/work.h"

#include <cstdint>
#include <map>
#include <memory>
#include <utility>

namespace game {

// Makes sites with their dungeons in the background, before they are needed.
class SiteMaker {
public:
    explicit SiteMaker(dungeon::SharedGenerator dungeons) : dungeons_(std::move(dungeons)) {}

    // Does nothing if that dungeon has been started already.
    void start(std::uint32_t number, const places::Placement& placement);

    // Waits if it is not ready, and makes it now if it was not started. Returns
    // null if the dungeon cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::PlacedSite>
    finish(std::uint32_t number, const places::Placement& placement);

    void cancel(std::uint32_t number);

private:
    dungeon::SharedGenerator dungeons_;
    struct Job {
        places::Placement placement;
        work::Task<std::shared_ptr<const places::PlacedSite>> task;
    };
    std::map<std::uint32_t, Job> jobs_;
};

} // namespace game
