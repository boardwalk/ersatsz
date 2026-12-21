#pragma once

#include "world/dungeon.h"
#include "world/position.h"
#include "world/site.h"
#include "world/trail.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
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
namespace world {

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
    // no locks.
    bool whole = true;
    // Its dungeon, tower and all, with locks numbered for the world: no two
    // locks of any sites have the same id.
    Dungeon dungeon;
    // The air of its cutting, which the land's surface is taken away over.
    Box hole;
    // All that it takes up, seen from above.
    Box extent;
    // Its pieces in groups, by the chunk each piece's lowest corner is in,
    // each with an id no other group of any site has, and how far its
    // pieces reach, seen from above.
    struct Group {
        std::uint64_t id = 0;
        Box over;
        std::vector<Piece> pieces;
    };
    std::vector<Group> groups;
};

// What of the sites that have been placed is over a square of the grid,
// seen from above, from `low` to `high`, `high` not in it: every group with
// a piece over it, and every portal whose air is over it.
struct PlacedNear {
    std::vector<const PlacedSite::Group*> groups;
    std::vector<Portal> portals;
};

// A site as it is made from its number and how it was placed. Throws if
// its dungeon cannot be made in it, as a newer rule might have it.
[[nodiscard]] PlacedSite placed(std::uint32_t number, const Placement& placement);

// The same site with only what is seen of it from outside, which is what
// the whole site has there. Throws if its cutting is not one a dungeon is
// come into by.
[[nodiscard]] PlacedSite placed_outside(std::uint32_t number, const Placement& placement);

class Places {
public:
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

    // Every site there is, by its number; one of them, which throws if
    // there is none, or is nothing; and the number the next new one gets,
    // which whoever keeps the places keeps with them.
    [[nodiscard]] const std::map<std::uint32_t, PlacedSite>& sites() const {
        return sites_;
    }
    [[nodiscard]] const PlacedSite& site(std::uint32_t number) const {
        return sites_.at(number);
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

    [[nodiscard]] PlacedNear near(Cell low, Cell high) const;

    // All that every site takes up, and what of each stands over the
    // ground: see site_extent and site_marks.
    [[nodiscard]] std::vector<Box> extents() const;
    [[nodiscard]] std::vector<Box> marks() const;

private:
    std::map<std::uint32_t, PlacedSite> sites_;
    std::uint32_t next_ = 1;
};

// A player: where they came into the world, and their way through it so
// far, which is the simplest there can be: one site after another, each
// placed ahead of them as they go, from the way out of the one before.
struct Player {
    std::uint64_t number = 0;
    // What the character is called, where characters have names.
    std::string name;
    Position start;
    // The numbers of the sites of their way, in order; how many of them
    // they have gone into, and how many they have been through and out of.
    std::vector<std::uint32_t> sites;
    std::size_t entered = 0;
    std::size_t done = 0;
    // Where they have been.
    Trail trail;
    // Where they were when last kept.
    std::optional<Position> feet;
};

// Whether a player that has been read back is one a player can be: with
// no more sites done than gone into, nor gone into than there are, and a
// trail that keeps within how long they have played.
[[nodiscard]] bool sound(const Player& player);

} // namespace world
