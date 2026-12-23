#include "places/journey.h"

#include "land/land.h"
#include "places/find.h"
#include "places/site.h"
#include "places/trail.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>
#include <vector>

namespace places {

namespace {

// Who has been this far from where a site is looked for, in cells, could
// see it.
constexpr std::int32_t kSeenWithin = kSitesWithin + kStandsOutWithin;
// A site that is this far from where one is looked for, in cells, has
// nothing to do with it: as far as a site is put, and as far again for all
// that either takes up and the way walked between.
constexpr std::int32_t kSitesNear = 2 * kSitesWithin;
// A site is looked for from this far off, in cells: 400 m. That and the
// furthest are about as far as somebody runs in two minutes, with the way
// winding.
constexpr std::int32_t kSitesFrom = 800;
// The ground over all that a site takes up may rise and fall by this much,
// in steps: 40 m. Where its cutting goes is held to less: see site_in.
constexpr std::int32_t kUneven = 40 * world::kStepsPerMetre;
// Something noticed for less than this many seconds, as remembered, is not
// noticed at all.
constexpr float kHardlyNoticed = 10.0F;
// A cutting opens to the west. One that opens away from where it is looked
// for from is as bad as ground this much less level, in steps: 4 m.
constexpr std::int32_t kOpensAway = 4 * world::kStepsPerMetre;

// Room for a site, and how a tower there would do.
struct Choice {
    Room room;
    std::int32_t cost = 0;
    float noticed = 0.0F;
    bool seen = false;
};

// Whether one is to be tried before another: one that would hardly be
// noticed and is seen, then one that would hardly be noticed, then the one
// that would be noticed least.
bool sooner(const Choice& a, const Choice& b) {
    const auto rank = [](const Choice& each) {
        const bool hardly = each.noticed < kHardlyNoticed;
        return std::tuple(!hardly, hardly && !each.seen, hardly ? 0.0F : each.noticed, each.cost);
    };
    return rank(a) < rank(b);
}

} // namespace

Journey::Journey(world::Land land, Places& places, Player& player, std::vector<Trail> others)
    : land_(std::move(land)), places_(places), player_(player), others_(std::move(others)) {
    // A site of their way that has been taken away since is passed over.
    pass_over();
    for (std::size_t at = player_.done; at < player_.sites.size(); ++at) {
        if (const PlacedSite* site = places_.find_kept(player_.sites.at(at))) {
            circuit_.insert(circuit_.end(), site->dungeon.circuit.begin(),
                            site->dungeon.circuit.end());
        }
    }
}

world::Cell Journey::placed_from() const {
    // From the way out of the last site of their way that is still there.
    for (const std::uint32_t number : std::views::reverse(player_.sites)) {
        if (const PlacedSite* site = places_.find_kept(number)) {
            return site->placement.site.cutting.out;
        }
    }
    return cell_of(player_.start);
}

std::vector<std::uint32_t> Journey::place_ahead(const std::optional<world::Position>& now) {
    std::vector<std::uint32_t> placed;
    for (std::optional<Search> search = wanted(now); search; search = wanted(now)) {
        if (const std::optional<std::uint32_t> number = place(search->look())) {
            placed.push_back(*number);
        }
    }
    return placed;
}

std::optional<Journey::Search> Journey::wanted(const std::optional<world::Position>& now,
                                               const std::vector<world::Position>& others) const {
    if (stuck_ || player_.sites.size() - player_.entered >= kAhead) {
        return std::nullopt;
    }
    const world::Cell from = placed_from();
    Remembered seen;
    remember(seen, player_.trail, from, kSeenWithin);
    for (const Trail& trail : others_) {
        remember(seen, trail, from, kSeenWithin);
    }
    if (now) {
        remember_now(seen, *now);
    }
    for (const world::Position& other : others) {
        remember_now(seen, other);
    }
    // The sites there are as far round as one could be found, and a way
    // to it walked.
    const world::Cell round(kSitesNear, 0, kSitesNear);
    return Search{
        .land = land_,
        .from = from,
        .taken = places_.extents(from - round, from + round),
        .marks = places_.marks(from - round, from + round),
        .remembered = std::move(seen),
    };
}

std::optional<SiteAndWay> Journey::Search::look() const {
    const Wanted wanted{
        .from = from,
        .nearest = kSitesFrom,
        .furthest = kSitesWithin,
        .size = room_for_site(),
        .uneven = kUneven,
    };
    const std::int32_t ground = land::land_top(land, world::position_of({from.x, 0, from.z}));
    const float eye =
        (static_cast<float>(ground) / static_cast<float>(world::kStepsPerMetre)) + kEye;
    std::vector<Choice> choices;
    for (const Room& room : find(land, wanted, taken)) {
        const world::Cell top = {
            room.over.low.x + (room.over.size.x / 2),
            world::floor_divide(room.high, world::kStepsPerCell) + kTowerHigh,
            room.over.low.z + (room.over.size.z / 2),
        };
        choices.push_back({
            .room = room,
            .cost = room.high - room.low + (top.x < from.x ? kOpensAway : 0),
            .noticed = places::noticed(land, remembered, top, kTowerHigh),
            .seen = in_sight(land, from, eye, top),
        });
    }
    // Those that would do as well as each other stay as they were found.
    std::ranges::stable_sort(choices, sooner);
    for (const Choice& choice : choices) {
        const std::optional<Site> site = site_in(land, choice.room);
        if (!site) {
            continue;
        }
        if (std::optional<std::vector<world::Position>> way = way_to(land, from, *site, marks)) {
            // As it is noticed where it has come to stand.
            const world::Box& cap = site->tower.back();
            const world::Cell top =
                cap.low + world::Cell(cap.size.x / 2, cap.size.y, cap.size.z / 2);
            return SiteAndWay{
                .site = *site,
                .way = std::move(*way),
                .noticed = places::noticed(land, remembered, top, kTowerHigh),
            };
        }
    }
    return std::nullopt;
}

std::optional<std::uint32_t> Journey::place(const std::optional<SiteAndWay>& found) {
    if (!found) {
        stuck_ = true;
        return std::nullopt;
    }
    noticed_ = found->noticed;
    const PlacedSite& site = places_.add({
        .site = found->site,
        .seed = site_seed(found->site),
    });
    player_.sites.push_back(site.number);
    circuit_.insert(circuit_.end(), found->way.begin(), found->way.end());
    circuit_.insert(circuit_.end(), site.dungeon.circuit.begin(), site.dungeon.circuit.end());
    return site.number;
}

std::optional<std::uint32_t> Journey::going_to() const {
    if (player_.done >= player_.sites.size()) {
        return std::nullopt;
    }
    return player_.sites.at(player_.done);
}

bool Journey::went_in(std::uint32_t site) {
    if (player_.entered >= player_.sites.size() || player_.sites.at(player_.entered) != site) {
        return false;
    }
    player_.entered += 1;
    return true;
}

bool Journey::came_out(std::uint32_t site) {
    if (going_to() != site) {
        return false;
    }
    player_.done += 1;
    // Gone through it, so gone into it, whether or not that was seen.
    player_.entered = std::max(player_.entered, player_.done);
    return true;
}

void Journey::pass_over() {
    const auto gone = [&](std::size_t at) {
        return at < player_.sites.size() && places_.find_kept(player_.sites.at(at)) == nullptr;
    };
    while (gone(player_.done)) {
        player_.done += 1;
    }
    player_.entered = std::max(player_.entered, player_.done);
    while (gone(player_.entered)) {
        player_.entered += 1;
    }
}

} // namespace places
