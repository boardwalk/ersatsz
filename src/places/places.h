#pragma once

#include "places/site.h"
#include "places/trail.h"
#include "world/level.h"
#include "world/position.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The sites that have been placed in the world, and the players. docs/world.md
// explains how sites are saved and loaded.
namespace places {

// The part of a site that is saved.
struct Placement {
    Site site;
    std::uint64_t seed = 0;
    // The attempt that makes the dungeon, so that no failed ones are repeated.
    std::uint32_t attempt = 0;

    bool operator==(const Placement&) const = default;
};

struct PlacedSite {
    std::uint32_t number = 0;
    Placement placement;
    // If false, the dungeon has only what can be seen from outside.
    bool is_complete = true;
    world::Level dungeon;
    // The surface of the land is left out here, for the cutting.
    world::Box hole;
    world::Box area;
    struct Group {
        // Unique among the groups of all sites.
        std::uint64_t id = 0;
        world::Box area;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
};

// Both of these throw if the dungeon cannot be made in the site.
[[nodiscard]] PlacedSite make_placed_site(std::uint32_t number, const Placement& placement);

[[nodiscard]] PlacedSite make_placed_exterior(std::uint32_t number, const Placement& placement);

// Returns the columns of sectors that the site touches, sorted.
[[nodiscard]] std::vector<world::Sector> get_site_columns(const Site& site);

class SiteStorage {
public:
    SiteStorage() = default;
    virtual ~SiteStorage() = default;
    SiteStorage(const SiteStorage&) = delete;
    SiteStorage& operator=(const SiteStorage&) = delete;
    SiteStorage(SiteStorage&&) = delete;
    SiteStorage& operator=(SiteStorage&&) = delete;

    // Returns the sites that touch the column.
    [[nodiscard]] virtual std::vector<std::uint32_t> get_numbers(world::Sector column) = 0;
    [[nodiscard]] virtual std::optional<Placement> load(std::uint32_t number) = 0;
};

class PlacedSites {
public:
    // The storage must outlive this object.
    void set_storage(SiteStorage& storage) {
        storage_ = &storage;
    }

    // Uses the next number. The reference is valid until that site changes or
    // is removed.
    const PlacedSite& add(const Placement& placement);
    // Adds or replaces a site. If this throws, nothing has changed.
    const PlacedSite& put(std::uint32_t number, const Placement& placement);
    // Returns false if there was no such site.
    bool remove(std::uint32_t number);

    [[nodiscard]] const std::map<std::uint32_t, PlacedSite>& get_sites() const {
        return sites_;
    }
    [[nodiscard]] const PlacedSite* find(std::uint32_t number) const {
        const auto found = sites_.find(number);
        return found == sites_.end() ? nullptr : &found->second;
    }
    [[nodiscard]] std::uint32_t get_next_number() const {
        return next_number_;
    }
    void raise_next_number(std::uint32_t next) {
        next_number_ = std::max(next_number_, next);
    }

    // Returns null if there is no such site, or if it cannot be made.
    [[nodiscard]] const PlacedSite* find_or_load(std::uint32_t number);

    // Loads the sites that touch the area. `high` is exclusive, here and
    // below. Returns true if there were new ones.
    bool load_area(world::Cell low, world::Cell high);

    // These two return only what is loaded, sorted by number.
    [[nodiscard]] std::vector<const PlacedSite*> find_in_area(world::Cell low,
                                                              world::Cell high) const;
    [[nodiscard]] std::vector<const PlacedSite::Group*> find_groups_in_area(world::Cell low,
                                                                            world::Cell high) const;

    // These two load the area first.
    [[nodiscard]] std::vector<world::Box> get_areas(world::Cell low, world::Cell high);
    [[nodiscard]] std::vector<world::Box> get_obstacles(world::Cell low, world::Cell high);

private:
    std::map<std::uint32_t, PlacedSite> sites_;
    std::map<world::Sector, std::vector<std::uint32_t>> numbers_by_column_;
    std::set<world::Sector> loaded_columns_;
    // Saved sites that cannot be made.
    std::set<std::uint32_t> invalid_;
    SiteStorage* storage_ = nullptr;
    std::uint32_t next_number_ = 1;
};

struct Player {
    std::uint64_t number = 0;
    std::string name;
    world::Position start;
    // Site numbers, each once, in the order of the first visit.
    std::vector<std::uint32_t> sites_entered;
    std::vector<std::uint32_t> sites_finished;
    Trail trail;
};

// These two return false if the site was already there.
bool add_entered_site(Player& player, std::uint32_t site);
bool add_finished_site(Player& player, std::uint32_t site);

// Checks a player that was loaded.
[[nodiscard]] bool is_valid(const Player& player);

} // namespace places
