#include "places/journey.h"

#include "places/site.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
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
