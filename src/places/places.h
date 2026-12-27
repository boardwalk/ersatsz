#pragma once

#include "places/site.h"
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

// The sites that have been placed in the world, and the players. docs/world.md
// explains how sites are saved and loaded.
namespace places {

// The id of the object that brings the site, which is never reused.
using SiteId = std::uint64_t;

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

struct PlacedSite {
    SiteId id = 0;
    Placement placement;
    Site site;
    // If false, the dungeon has only what can be seen from outside.
    bool is_complete = true;
    world::Level dungeon;
    // The surface of the land is left out here, for the cutting.
    world::Box hole;
    struct Group {
        // Unique among the groups of all sites.
        std::uint64_t id = 0;
        world::Box area;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
};

// These work on any thread. The last two throw if it cannot be made.
[[nodiscard]] std::optional<Site> make_site(const dungeon::Generator& dungeons,
                                            const world::Land& land, const Placement& placement);
[[nodiscard]] PlacedSite make_placed_site(const dungeon::Generator& dungeons,
                                          const world::Land& land, SiteId id,
                                          const Placement& placement);
[[nodiscard]] PlacedSite make_placed_exterior(const dungeon::Generator& dungeons,
                                              const world::Land& land, SiteId id,
                                              const Placement& placement);

// Returns the columns of sectors that the area touches, sorted.
[[nodiscard]] std::vector<world::Sector> get_columns(const world::Box& area);

class SiteStorage {
public:
    SiteStorage() = default;
    virtual ~SiteStorage() = default;
    SiteStorage(const SiteStorage&) = delete;
    SiteStorage& operator=(const SiteStorage&) = delete;
    SiteStorage(SiteStorage&&) = delete;
    SiteStorage& operator=(SiteStorage&&) = delete;

    [[nodiscard]] virtual std::vector<SiteId> get_ids(world::Sector column) = 0;
    [[nodiscard]] virtual std::optional<Placement> load(SiteId id) = 0;
};

// A site that is in the world. Its dungeon is only made when it is needed.
struct KnownSite {
    SiteId id = 0;
    Placement placement;
    std::shared_ptr<const PlacedSite> made; // or null
};

class PlacedSites {
public:
    // The storage must outlive this object.
    void set_storage(SiteStorage& storage) {
        storage_ = &storage;
    }

    void add(SiteId id, const Placement& placement);
    // Replaces any site with the same id.
    void put(const std::shared_ptr<const PlacedSite>& made);
    bool remove(SiteId id);

    // Removes a site that cannot be made, and does not load it again.
    void remove_invalid(SiteId id);

    [[nodiscard]] const std::map<SiteId, KnownSite>& get_sites() const {
        return sites_;
    }
    // This and the functions below return pointers that are valid until that
    // site changes or is removed.
    [[nodiscard]] const KnownSite* find(SiteId id) const {
        const auto found = sites_.find(id);
        return found == sites_.end() ? nullptr : &found->second;
    }

    [[nodiscard]] const KnownSite* find_or_load(SiteId id);

    // Loads the sites that touch the area. `high` is exclusive, here and
    // below. Returns true if there were new ones.
    bool load_area(world::Cell low, world::Cell high);

    // Only the loaded ones, sorted by id.
    [[nodiscard]] std::vector<const KnownSite*> find_in_area(world::Cell low,
                                                             world::Cell high) const;
    // Returns the pieces of the sites that are made.
    [[nodiscard]] std::vector<const PlacedSite::Group*> find_groups_in_area(world::Cell low,
                                                                            world::Cell high) const;

    // Loads the area first. Returns what the sites claim.
    [[nodiscard]] std::vector<world::Box> get_areas(world::Cell low, world::Cell high);

private:
    void insert(KnownSite site);

    std::map<SiteId, KnownSite> sites_;
    std::map<world::Sector, std::vector<SiteId>> ids_by_column_;
    std::set<world::Sector> loaded_columns_;
    // Saved sites that are not valid or cannot be made.
    std::set<SiteId> invalid_;
    SiteStorage* storage_ = nullptr;
};

struct Player {
    std::uint64_t number = 0;
    std::string name;
    world::Position start;
    // Each once, in the order of the first visit.
    std::vector<SiteId> sites_entered;
    std::vector<SiteId> sites_finished;
    Trail trail;
};

// These two return false if the site was already there.
bool add_entered_site(Player& player, SiteId site);
bool add_finished_site(Player& player, SiteId site);

// Checks a player that was loaded.
[[nodiscard]] bool is_valid(const Player& player);

} // namespace places
