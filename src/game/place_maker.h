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

// Makes places with the scripts of a version, each only once for as long as somebody
// uses it. Every thread can use it.
class SharedPlaces {
public:
    // The land's map must outlive it.
    SharedPlaces(std::uint32_t version, const script::SharedScripts& scripts, world::Land land);

    // Does nothing if it has the scripts of that version already.
    void add_scripts(std::uint32_t version, const script::SharedScripts& scripts);

    // Null if it was not given the scripts of that version.
    [[nodiscard]] dungeon::SharedGenerator find_dungeons(std::uint32_t version) const;

    // Both return null if the place cannot be made there. This one waits if another
    // thread is making the same one.
    [[nodiscard]] std::shared_ptr<const places::Place> make(std::uint32_t version, sim::ObjectId id,
                                                            const places::Placement& placement);

    // Without the dungeon's inside. Each call makes a new one.
    [[nodiscard]] std::shared_ptr<const places::Place>
    make_exterior(std::uint32_t version, sim::ObjectId id,
                  const places::Placement& placement) const;

private:
    struct Entry {
        std::mutex mutex;
        places::Placement placement;
        std::weak_ptr<const places::Place> made;
    };

    world::Land land_;
    // Held only to find an entry or a generator, and never while a dungeon is made.
    mutable std::mutex mutex_;
    std::map<std::uint32_t, dungeon::SharedGenerator> dungeons_;
    std::map<std::pair<std::uint32_t, sim::ObjectId>, std::shared_ptr<Entry>> entries_;
};

// Makes places in the background, before they are needed.
class PlaceMaker {
public:
    explicit PlaceMaker(std::shared_ptr<SharedPlaces> places) : places_(std::move(places)) {}

    [[nodiscard]] SharedPlaces& get_places() const {
        return *places_;
    }

    // Does nothing if that dungeon has been started already.
    void start(std::uint32_t version, sim::ObjectId id, const places::Placement& placement);

    // Waits if it is not ready, and makes it now if it was not started. Returns
    // null if the dungeon cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::Place>
    finish(std::uint32_t version, sim::ObjectId id, const places::Placement& placement);

    void cancel(sim::ObjectId id);

private:
    std::shared_ptr<SharedPlaces> places_;
    struct Job {
        std::uint32_t version = 0;
        places::Placement placement;
        work::Task<std::shared_ptr<const places::Place>> task;
    };
    std::map<sim::ObjectId, Job> jobs_;
};

} // namespace game
