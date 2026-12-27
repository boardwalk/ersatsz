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

// Makes places with their dungeons, each only once for as long as somebody uses it.
// Every thread can use it.
class SharedPlaces {
public:
    // The land's map must outlive it.
    SharedPlaces(dungeon::SharedGenerator dungeons, world::Land land)
        : dungeons_(std::move(dungeons)), land_(std::move(land)) {}

    // Both return null if the place cannot be made there. This one waits if another
    // thread is making the same one.
    [[nodiscard]] std::shared_ptr<const places::Place> make(places::PlaceId id,
                                                            const places::Placement& placement);

    // Without the dungeon's inside. Each call makes a new one.
    [[nodiscard]] std::shared_ptr<const places::Place>
    make_exterior(places::PlaceId id, const places::Placement& placement) const;

private:
    struct Entry {
        std::mutex mutex;
        places::Placement placement;
        std::weak_ptr<const places::Place> made;
    };

    dungeon::SharedGenerator dungeons_;
    world::Land land_;
    // Held only to find an entry, and never while a dungeon is made.
    std::mutex mutex_;
    std::map<places::PlaceId, std::shared_ptr<Entry>> entries_;
};

// Makes places in the background, before they are needed.
class PlaceMaker {
public:
    explicit PlaceMaker(std::shared_ptr<SharedPlaces> places) : places_(std::move(places)) {}

    // Does nothing if that dungeon has been started already.
    void start(places::PlaceId id, const places::Placement& placement);

    // Waits if it is not ready, and makes it now if it was not started. Returns
    // null if the dungeon cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::Place> finish(places::PlaceId id,
                                                              const places::Placement& placement);

    void cancel(places::PlaceId id);

private:
    std::shared_ptr<SharedPlaces> places_;
    struct Job {
        places::Placement placement;
        work::Task<std::shared_ptr<const places::Place>> task;
    };
    std::map<places::PlaceId, Job> jobs_;
};

} // namespace game
