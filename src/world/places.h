#pragma once

#include "world/dungeon.h"
#include "world/position.h"
#include "world/site.h"
#include "world/trail.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What has been placed in the world as players came to it.
//
// The land is made from the map, the same for everyone. Sites are put down
// on it as players come near, and stay where they were put, for whoever
// comes after: each is numbered in the order it was placed. What is kept of
// a site is where it is and its dungeon's seed; its dungeon is made again
// from those whenever the places are read back, inside the envelope that was
// kept, so a dungeon made by a newer rule still fits where the site is.
//
// So the world depends on the order in which things were placed, and not
// only on the map: whatever is played again has to be given them in the
// same order.
namespace world {

// What is kept of a site that has been placed.
struct Placement {
    Site site;
    std::uint64_t seed = 0;
};

// A site that has been placed, as made.
struct PlacedSite {
    // From one, in the order the sites were placed.
    std::uint32_t number = 0;
    Placement placement;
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
// a piece over it, every portal whose air is over it, and every lock whose
// door or key is.
struct PlacedNear {
    std::vector<const PlacedSite::Group*> groups;
    std::vector<Portal> portals;
    std::vector<Lock> locks;
};

class Places {
public:
    // Places a site and makes it. What is given back stays where it is for
    // as long as the places do.
    const PlacedSite& add(const Placement& placement);

    // Every site, in the order placed. Site n is at n - 1.
    [[nodiscard]] const std::deque<PlacedSite>& sites() const {
        return sites_;
    }
    [[nodiscard]] const PlacedSite& site(std::uint32_t number) const {
        return sites_.at(number - 1);
    }

    [[nodiscard]] PlacedNear near(Cell low, Cell high) const;

    // All that every site takes up, and what of each stands over the
    // ground: see site_extent and site_marks.
    [[nodiscard]] std::vector<Box> extents() const;
    [[nodiscard]] std::vector<Box> marks() const;

    // The places as text, to be kept; and read back. Nothing if the text is
    // not places as written here.
    [[nodiscard]] std::string written() const;
    [[nodiscard]] static std::optional<Places> read(std::string_view text);

private:
    std::deque<PlacedSite> sites_;
};

// A player: where they came into the world, and their way through it so
// far, which is the simplest there can be: one site after another, each
// placed ahead of them as they go, from the way out of the one before.
struct Player {
    std::uint64_t number = 0;
    Position start;
    // The numbers of the sites of their way, in order; how many of them
    // they have gone into, and how many they have been through and out of.
    std::vector<std::uint32_t> sites;
    std::size_t entered = 0;
    std::size_t done = 0;
    // Where they have been.
    Trail trail;
    // Where they were when last kept, and the keys they held, by the ids of
    // their locks.
    std::optional<Position> feet;
    std::vector<std::uint64_t> keys;
};

// A player as text, to be kept; and read back. Nothing if the text is not a
// player as written here. A player written before trails were kept reads
// back with none, as having gone into what they had been through; and the
// doors that one written while doors were a player's own had opened are
// not read: doors are the world's.
[[nodiscard]] std::string written(const Player& player);
[[nodiscard]] std::optional<Player> read_player(std::string_view text);

// What has been done to the locks of the world: the keys that have been
// taken from where they lay, and the doors that have been opened, by the
// ids of their locks, lowest first. They are the world's and not a
// player's: a door that is open is open to everyone, and a key that has
// been taken lies there for no one.
struct Unlocked {
    std::vector<std::uint64_t> taken;
    std::vector<std::uint64_t> opened;
};

// What has been unlocked as text, to be kept; and read back. Nothing if the
// text is not that as written here.
[[nodiscard]] std::string written(const Unlocked& unlocked);
[[nodiscard]] std::optional<Unlocked> read_unlocked(std::string_view text);

} // namespace world
