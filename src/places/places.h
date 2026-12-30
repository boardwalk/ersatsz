#pragma once

#include "dungeon/generator.h"
#include "places/trail.h"
#include "sim/ids.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The places in the world, and the players. docs/world.md explains them.
namespace places {

// A copy of the object's values that the ground depends on, which never change.
struct Placement {
    // The kind of the object and the plan, which the scripts may not know.
    std::string kind;
    std::string plan;
    // Nothing else is placed here. Flat, with its corner on a multiple of kAlign cells.
    world::Area area;
    std::uint64_t seed = 0;

    bool operator==(const Placement&) const = default;
};

[[nodiscard]] bool is_valid(const Placement& placement);

struct Place {
    sim::ObjectId id;
    Placement placement;
    dungeon::Outside outside;
    // If false, the dungeon has only what can be seen from outside.
    bool is_complete = true;
    world::Level dungeon;
    struct Group {
        // Unique among the groups of all places.
        std::uint64_t id = 0;
        world::Area area;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
};

// The cell of the object that brings a place: on the ground, at the corner of its area.
[[nodiscard]] world::Cell get_origin(const world::Land& land, const world::Area& area);

// These work on any thread. The first returns nothing if the ground is unsuitable, and
// the last two throw if it cannot be made.
[[nodiscard]] std::optional<dungeon::Outside> make_outside(const dungeon::Generator& dungeons,
                                                           const world::Land& land,
                                                           const Placement& placement);
[[nodiscard]] Place make_place(const dungeon::Generator& dungeons, const world::Land& land,
                               sim::ObjectId id, const Placement& placement);
[[nodiscard]] Place make_placed_exterior(const dungeon::Generator& dungeons,
                                         const world::Land& land, sim::ObjectId id,
                                         const Placement& placement);

// Returns the nearest free position, if `at` is lost on the ground that the place claims:
// inside something solid of it, or under the land and in none of its rooms.
[[nodiscard]] std::optional<world::Position>
find_free_position(const Place& place, const world::Land& land, const world::Position& at);

// Keeps the roofed spaces of both before those open to the sky.
void add_spaces(world::Level& level, const world::Level& dungeon);

// Small enough to be a number in a script.
[[nodiscard]] std::uint64_t make_place_seed(const world::Area& area);

// Returns the columns of sectors that the area touches, sorted.
[[nodiscard]] std::vector<world::Sector> get_columns(const world::Area& area);

class PlaceStorage {
public:
    PlaceStorage() = default;
    virtual ~PlaceStorage() = default;
    PlaceStorage(const PlaceStorage&) = delete;
    PlaceStorage& operator=(const PlaceStorage&) = delete;
    PlaceStorage(PlaceStorage&&) = delete;
    PlaceStorage& operator=(PlaceStorage&&) = delete;

    [[nodiscard]] virtual std::vector<sim::ObjectId> get_ids(world::Sector column) = 0;
    [[nodiscard]] virtual std::optional<Placement> load(sim::ObjectId id) = 0;
};

// A place that is in the world. Its dungeon is only made when it is needed.
struct KnownPlace {
    sim::ObjectId id;
    Placement placement;
    std::shared_ptr<const Place> made; // or null
    // The scripts that could not make it, so that nobody tries again with the same.
    std::optional<script::Version> failed_with;
};

class Places {
public:
    void set_storage(PlaceStorage& storage) {
        storage_ = &storage;
    }

    void add(sim::ObjectId id, const Placement& placement);
    // Replaces any place with the same id.
    void put(const std::shared_ptr<const Place>& made);
    bool remove(sim::ObjectId id);

    // Other scripts may still make the place, so it keeps its ground.
    void set_failed(sim::ObjectId id, script::Version version);

    [[nodiscard]] const std::map<sim::ObjectId, KnownPlace>& get_places() const {
        return places_;
    }
    // This and the functions below return pointers that are valid until that
    // place changes or is removed.
    [[nodiscard]] const KnownPlace* find(sim::ObjectId id) const {
        const auto found = places_.find(id);
        return found == places_.end() ? nullptr : &found->second;
    }

    [[nodiscard]] const KnownPlace* find_or_load(sim::ObjectId id);

    // Loads the places that touch the area. `high` is exclusive, here and
    // below. Returns true if there were new ones.
    bool load_area(world::Cell low, world::Cell high);

    // Only the loaded ones, sorted by id.
    [[nodiscard]] std::vector<const KnownPlace*> find_in_area(world::Cell low,
                                                              world::Cell high) const;
    [[nodiscard]] std::vector<const Place::Group*> find_groups_in_area(world::Cell low,
                                                                       world::Cell high) const;

    // Loads the area first. Returns what the places claim.
    [[nodiscard]] std::vector<world::Area> get_areas(world::Cell low, world::Cell high);

private:
    void insert(KnownPlace place);

    std::map<sim::ObjectId, KnownPlace> places_;
    std::map<world::Sector, std::vector<sim::ObjectId>> ids_by_column_;
    std::set<world::Sector> loaded_columns_;
    // Saved places that are not valid.
    std::set<sim::ObjectId> invalid_;
    PlaceStorage* storage_ = nullptr;
};

struct Player {
    sim::CharacterId number;
    std::string name;
    world::Position start;
    // Each once, in the order of the first visit.
    std::vector<sim::ObjectId> places_entered;
    std::vector<sim::ObjectId> places_finished;
    Trail trail;
};

// These two return false if the place was already there.
bool add_entered_place(Player& player, sim::ObjectId place);
bool add_finished_place(Player& player, sim::ObjectId place);

// Checks a player that was loaded.
[[nodiscard]] bool is_valid(const Player& player);

} // namespace places
