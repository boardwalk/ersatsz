#pragma once

#include "dungeon/generator.h"
#include "places/places.h"
#include "work/work.h"
#include "world/level.h"

#include <map>
#include <memory>
#include <mutex>
#include <utility>

namespace game {

// Makes places with the scripts of a version, each only once for as long as somebody
// uses it. Every thread can use it.
class SharedPlaces {
public:
    SharedPlaces(script::Version version, const script::SharedScripts& scripts, world::Land land);

    // Does nothing if it has the scripts of that version already.
    void add_scripts(script::Version version, const script::SharedScripts& scripts);

    // Call when a version is taken into use. Keeps the one before it too, because the
    // predicted and the confirmed world change at different times.
    void forget_old_scripts(script::Version in_use);

    // Null if it was not given the scripts of that version.
    [[nodiscard]] dungeon::SharedGenerator find_dungeons(script::Version version) const;

    // Both return null if the place cannot be made there. This one waits if another
    // thread is making the same one.
    [[nodiscard]] std::shared_ptr<const places::Place>
    make(script::Version version, sim::ObjectId id, const places::Placement& placement);

    // Without the dungeon's inside. Each call makes a new one.
    [[nodiscard]] std::shared_ptr<const places::Place>
    make_exterior(script::Version version, sim::ObjectId id,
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
    std::map<script::Version, dungeon::SharedGenerator> dungeons_;
    std::map<std::pair<script::Version, sim::ObjectId>, std::shared_ptr<Entry>> entries_;
};

// Makes places in the background, before they are needed.
class PlaceMaker {
public:
    explicit PlaceMaker(std::shared_ptr<SharedPlaces> places) : places_(std::move(places)) {}

    [[nodiscard]] SharedPlaces& get_places() const {
        return *places_;
    }

    // Does nothing if that dungeon has been started already.
    void start(script::Version version, sim::ObjectId id, const places::Placement& placement);

    // Waits until it is ready. Returns null if the dungeon cannot be made there.
    [[nodiscard]] std::shared_ptr<const places::Place>
    finish(script::Version version, sim::ObjectId id, const places::Placement& placement);

    void cancel(sim::ObjectId id);

private:
    std::shared_ptr<SharedPlaces> places_;
    struct Job {
        script::Version version;
        places::Placement placement;
        work::Task<std::shared_ptr<const places::Place>> task;
    };
    std::map<sim::ObjectId, Job> jobs_;
};

} // namespace game
