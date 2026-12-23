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

// What has been placed in the world as players came to it.
//
// The land is made from the map, the same for everyone. Sites are put down
// on it as players come near, for whoever comes after: each has a number,
// which no other site ever has, and is made from that and how it was
// placed, by itself, whatever else there is. What is kept of a site is
// where it is and its dungeon's seed (see world/kept.h); its dungeon is
// made again from those whenever it is read back, inside the envelope that
// was kept, so a dungeon made by a newer rule still fits where the site
// is.
//
// What has been placed can be changed, which makes it again under the same
// number from how it is now placed, and taken away. So the world depends
// on what has been done to it, and not only on the map: whatever is
// played again has to be given the same.
//
// Where a world is kept, the sites that are here are those that have been
// wanted since it was opened: a site is found by the columns of sectors it
// is over, or by its number, read from where it is kept and made then.
// Opening a world reads none.
namespace places {

// What is kept of a site that has been placed.
struct Placement {
    Site site;
    std::uint64_t seed = 0;

    bool operator==(const Placement&) const = default;
};

// A site that has been placed, as made: whole, or only what is seen of it
// from outside.
struct PlacedSite {
    // From one, in the order the sites were placed.
    std::uint32_t number = 0;
    Placement placement;
    // Whether all of it is here. If not, its dungeon is only its cutting,
    // the block its way out leads to and its tower, with no way out and
    // nothing in it.
    bool whole = true;
    // Its dungeon, tower and all.
    world::Level dungeon;
    // The air of its cutting, which the land's surface is taken away over.
    world::Box hole;
    // All that it takes up, seen from above.
    world::Box extent;
    // Its pieces in groups, by the chunk each piece's lowest corner is in,
    // each with an id no other group of any site has, and how far its
    // pieces reach, seen from above.
    struct Group {
        std::uint64_t id = 0;
        world::Box over;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
};

// What of the sites that have been placed is over a square of the grid,
// seen from above, from `low` to `high`, `high` not in it: every group with
// a piece over it, and every portal whose air is over it.
struct PlacedNear {
    std::vector<const PlacedSite::Group*> groups;
    std::vector<world::Portal> portals;
};

// A site as it is made from its number and how it was placed. Throws if
// its dungeon cannot be made in it, as a newer rule might have it.
[[nodiscard]] PlacedSite placed(std::uint32_t number, const Placement& placement);

// The same site with only what is seen of it from outside, which is what
// the whole site has there. Throws if its cutting is not one a dungeon is
// come into by.
[[nodiscard]] PlacedSite placed_outside(std::uint32_t number, const Placement& placement);

// The columns of sectors that all a site takes up is over, seen from
// above, lowest first.
[[nodiscard]] std::vector<world::Sector> columns_over(const Site& site);

// What keeps the sites that are not here, where a world is kept.
class SitesKept {
public:
    SitesKept() = default;
    virtual ~SitesKept() = default;
    SitesKept(const SitesKept&) = delete;
    SitesKept& operator=(const SitesKept&) = delete;
    SitesKept(SitesKept&&) = delete;
    SitesKept& operator=(SitesKept&&) = delete;

    // The numbers of the sites that are kept as being over a column of
    // sectors; and a site as it is kept, if one of that number is.
    [[nodiscard]] virtual std::vector<std::uint32_t> over(world::Sector column) = 0;
    [[nodiscard]] virtual std::optional<Placement> kept(std::uint32_t number) = 0;
};

class Places {
public:
    // Has the sites that are not here be read from where they are kept,
    // which must outlive this.
    void kept_by(SitesKept& keeper) {
        keeper_ = &keeper;
    }

    // Places a site newly found, under the next number, and makes it. What
    // is given back stays where it is until that site is changed or taken
    // away. Throws if its dungeon cannot be made in it.
    const PlacedSite& add(const Placement& placement);
    // Has the site of a number be as it is placed here: one that was kept
    // or told, or one there is, changed. Throws as add does, and then
    // whatever was there is as it was.
    const PlacedSite& put(std::uint32_t number, const Placement& placement);
    // Takes a site away. False if there was none of that number.
    bool remove(std::uint32_t number);

    // The sites that are here, by number; one of them, if it is here; and
    // the number the next new one gets, which whoever keeps the places
    // keeps with them.
    [[nodiscard]] const std::map<std::uint32_t, PlacedSite>& sites() const {
        return sites_;
    }
    [[nodiscard]] const PlacedSite* find(std::uint32_t number) const {
        const auto found = sites_.find(number);
        return found == sites_.end() ? nullptr : &found->second;
    }
    [[nodiscard]] std::uint32_t next() const {
        return next_;
    }
    void next_is(std::uint32_t next) {
        next_ = std::max(next_, next);
    }

    // A site, read from where the sites are kept if it is not here:
    // nothing if there is none of that number, or it cannot be made.
    [[nodiscard]] const PlacedSite* find_kept(std::uint32_t number);

    // Has every site that is over a square of the grid be here, from `low`
    // to `high`, `high` not in it: those of each column of sectors there
    // are read once. Whether any came.
    bool look(world::Cell low, world::Cell high);

    // The sites here that are over a square, lowest number first; and of
    // those, what is over it.
    [[nodiscard]] std::vector<const PlacedSite*> over(world::Cell low, world::Cell high) const;
    [[nodiscard]] PlacedNear near(world::Cell low, world::Cell high) const;

    // All that each site over a square takes up, and what of each stands
    // over the ground: see site_extent and site_marks. Those that are kept
    // are read first.
    [[nodiscard]] std::vector<world::Box> extents(world::Cell low, world::Cell high);
    [[nodiscard]] std::vector<world::Box> marks(world::Cell low, world::Cell high);

private:
    std::map<std::uint32_t, PlacedSite> sites_;
    // The sites here over each column of sectors; the columns whose sites
    // have all been read; and the sites kept that could not be made.
    std::map<world::Sector, std::vector<std::uint32_t>> over_;
    std::set<world::Sector> looked_;
    std::set<std::uint32_t> unmade_;
    SitesKept* keeper_ = nullptr;
    std::uint32_t next_ = 1;
};

// A player: where they came into the world, and what they have done in it.
// What is placed is there for everyone, and this says which of it each has
// been to, whoever it was placed for and in whatever order.
struct Player {
    std::uint64_t number = 0;
    // What the character is called, where characters have names.
    std::string name;
    world::Position start;
    // The numbers of the sites whose dungeons they have gone into, and of
    // those they have been through and out of, each once, in the order
    // they first did.
    std::vector<std::uint32_t> sites_entered;
    std::vector<std::uint32_t> sites_finished;
    // Where they have been.
    Trail trail;
    // Where they were when last kept.
    std::optional<world::Position> feet;
};

// To be told that a player has gone into the dungeon of a site, and that
// they have come out of its way out. Whether they had not before.
bool went_in(Player& player, std::uint32_t site);
bool came_out(Player& player, std::uint32_t site);

// Whether a player that has been read back is one a player can be: with
// nothing been through that they have not gone into, and a trail that keeps
// within how long they have played.
[[nodiscard]] bool sound(const Player& player);

} // namespace places
