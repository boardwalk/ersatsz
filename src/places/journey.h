#pragma once

#include "places/places.h"
#include "places/site.h"
#include "places/trail.h"
#include "world/level.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// A player's way through the world, as it is placed ahead of them.
//
// So far it is the simplest way there can be: one dungeon after another.
// The first is a few hundred metres from where the player came into the
// world, and each one after a few hundred metres from the way out of the
// one before; each can be walked to from there, and its tower is seen from
// there if any such site could be found. Two are kept placed ahead that
// the player has not gone into, the one they are going to and the one
// after: when they go into one, the next is placed while they are under
// the ground, where it cannot be seen being put down, and a site further
// on than the one they will go to next, where they have not been near.
// Sites are put first where no player would notice they had not been
// there, by their trails, and above all not in sight of the player. What is placed is placed for
// good, in the world that everyone shares.
namespace places {

// A site found for a player's way, and the way there on foot from where it
// was looked for.
struct SiteAndWay {
    Site site;
    std::vector<world::Position> way;
    // How much its tower would be noticed: see noticed.
    float noticed = 0.0F;
};

// No site is looked for further off than this, in cells: 550 m.
constexpr std::int32_t kSitesWithin = 1100;

class Journey {
public:
    // How many sites are kept placed ahead of the player that they have not
    // gone into.
    static constexpr std::size_t kAhead = 2;

    // Sites are looked for on the land of the map that `land` is part of,
    // where neither the player nor anybody with one of the `others` trails
    // would notice, as far as can be. The places and the player must
    // outlive the journey.
    Journey(world::Land land, Places& places, Player& player, std::vector<Trail> others = {});

    // Places sites ahead of the player until there are kAhead they have not
    // gone into, out of sight of `now`, where the player is, if they are in
    // the world yet. Gives the numbers of those it placed, in order: fewer
    // than were wanted, if no site could be found.
    std::vector<std::uint32_t>
    place_ahead(const std::optional<world::Position>& now = std::nullopt);

    // The same a site at a time, with the looking done wherever the caller
    // likes, since it takes a while: what to look for the next site with,
    // if one is wanted, which is all that looking needs; and placing what
    // was found. Once nothing was found, no more is wanted.
    struct Search {
        world::Land land;
        world::Cell from;
        std::vector<world::Box> taken;
        std::vector<world::Box> marks;
        Remembered remembered;

        // One whose tower would hardly be noticed, by what players
        // remember, and can be seen from where it is looked for, if there
        // is one; or else one that would hardly be noticed; or else the one
        // that would be noticed least. Nothing if there is room for none
        // that can be walked to.
        [[nodiscard]] std::optional<SiteAndWay> look() const;
    };
    // `others` is where the other players who are in the world are now: a
    // site is to be out of their sight as it is to be out of the player's.
    [[nodiscard]] std::optional<Search>
    wanted(const std::optional<world::Position>& now,
           const std::vector<world::Position>& others = {}) const;
    // The number of the site placed, if one was found.
    std::optional<std::uint32_t> place(const std::optional<SiteAndWay>& found);

    // The site the player is going to, if there is one.
    [[nodiscard]] std::optional<std::uint32_t> going_to() const;

    // To be told that the player has gone into the dungeon of a site: if
    // that is the site they were to go into next, they have, and the next
    // site is wanted. Whether it was.
    bool went_in(std::uint32_t site);

    // To be told that the player has come out of the way out of a site: if
    // that is the site they were going to, it is done, and they go on to
    // the next. Whether it was.
    bool came_out(std::uint32_t site);

    // To be told that a site has been taken away: one of their way that is
    // no longer there is as good as gone through.
    void pass_over();

    // Places for a bot to walk to: from where the player is, the way to
    // each site ahead and round it, in order. It grows as sites are placed.
    [[nodiscard]] const std::vector<world::Position>& circuit() const {
        return circuit_;
    }

    // How much the tower of the last site placed would be noticed: see
    // noticed.
    [[nodiscard]] float noticed() const {
        return noticed_;
    }

private:
    // Where the next site to be placed is placed from: the way out of the
    // last of the player's sites, or where the player came into the world.
    [[nodiscard]] world::Cell placed_from() const;

    world::Land land_;
    Places& places_;
    Player& player_;
    std::vector<Trail> others_;
    float noticed_ = 0.0F;
    std::vector<world::Position> circuit_;
    bool stuck_ = false;
};

} // namespace places
