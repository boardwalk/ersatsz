#pragma once

#include "places/fit.h"
#include "places/trail.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The places in the world, and the players. docs/world.md
// explains how places are saved and loaded.
namespace places {

// The id of the object that brings the place, which is never reused.
using PlaceId = std::uint64_t;

// A copy of the object's values that the ground depends on, for while it is asleep. They
// never change.
struct Placement {
    // The kind of dungeon, which the scripts may not know.
    std::string plan;
    // Nothing else is placed here. Seen from above, without any height.
    world::Box area;
    std::uint64_t seed = 0;

    bool operator==(const Placement&) const = default;
};

[[nodiscard]] bool is_valid(const Placement& placement);

struct Place {
    PlaceId id = 0;
    Placement placement;
    Fit fit;
    // If false, the dungeon has only what can be seen from outside.
    bool is_complete = true;
    world::Level dungeon;
    // The surface of the land is left out here, for the cutting.
    world::Box hole;
    struct Group {
        // Unique among the groups of all places.
        std::uint64_t id = 0;
        world::Box area;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
};

// These work on any thread. The last two throw if it cannot be made.
[[nodiscard]] std::optional<Fit> make_fit(const dungeon::Generator& dungeons,
                                          const world::Land& land, const Placement& placement);
[[nodiscard]] Place make_place(const dungeon::Generator& dungeons, const world::Land& land,
                               PlaceId id, const Placement& placement);
[[nodiscard]] Place make_placed_exterior(const dungeon::Generator& dungeons,
                                         const world::Land& land, PlaceId id,
                                         const Placement& placement);

// Returns the columns of sectors that the area touches, sorted.
[[nodiscard]] std::vector<world::Sector> get_columns(const world::Box& area);

class PlaceStorage {
public:
    PlaceStorage() = default;
    virtual ~PlaceStorage() = default;
    PlaceStorage(const PlaceStorage&) = delete;
    PlaceStorage& operator=(const PlaceStorage&) = delete;
    PlaceStorage(PlaceStorage&&) = delete;
    PlaceStorage& operator=(PlaceStorage&&) = delete;

    [[nodiscard]] virtual std::vector<PlaceId> get_ids(world::Sector column) = 0;
    [[nodiscard]] virtual std::optional<Placement> load(PlaceId id) = 0;
};

// A place that is in the world. Its dungeon is only made when it is needed.
struct KnownPlace {
    PlaceId id = 0;
    Placement placement;
    std::shared_ptr<const Place> made; // or null
};

class Places {
public:
    // The storage must outlive this object.
    void set_storage(PlaceStorage& storage) {
        storage_ = &storage;
    }

    void add(PlaceId id, const Placement& placement);
    // Replaces any place with the same id.
    void put(const std::shared_ptr<const Place>& made);
    bool remove(PlaceId id);

    // Removes a place that cannot be made, and does not load it again.
    void remove_invalid(PlaceId id);

    [[nodiscard]] const std::map<PlaceId, KnownPlace>& get_places() const {
        return places_;
    }
    // This and the functions below return pointers that are valid until that
    // place changes or is removed.
    [[nodiscard]] const KnownPlace* find(PlaceId id) const {
        const auto found = places_.find(id);
        return found == places_.end() ? nullptr : &found->second;
    }

    [[nodiscard]] const KnownPlace* find_or_load(PlaceId id);

    // Loads the places that touch the area. `high` is exclusive, here and
    // below. Returns true if there were new ones.
    bool load_area(world::Cell low, world::Cell high);

    // Only the loaded ones, sorted by id.
    [[nodiscard]] std::vector<const KnownPlace*> find_in_area(world::Cell low,
                                                              world::Cell high) const;
    // Returns the pieces of the places that are made.
    [[nodiscard]] std::vector<const Place::Group*> find_groups_in_area(world::Cell low,
                                                                       world::Cell high) const;

    // Loads the area first. Returns what the places claim.
    [[nodiscard]] std::vector<world::Box> get_areas(world::Cell low, world::Cell high);

private:
    void insert(KnownPlace place);

    std::map<PlaceId, KnownPlace> places_;
    std::map<world::Sector, std::vector<PlaceId>> ids_by_column_;
    std::set<world::Sector> loaded_columns_;
    // Saved places that are not valid or cannot be made.
    std::set<PlaceId> invalid_;
    PlaceStorage* storage_ = nullptr;
};

struct Player {
    std::uint64_t number = 0;
    std::string name;
    world::Position start;
    // Each once, in the order of the first visit.
    std::vector<PlaceId> places_entered;
    std::vector<PlaceId> places_finished;
    Trail trail;
};

// These two return false if the place was already there.
bool add_entered_place(Player& player, PlaceId place);
bool add_finished_place(Player& player, PlaceId place);

// Checks a player that was loaded.
[[nodiscard]] bool is_valid(const Player& player);

} // namespace places
