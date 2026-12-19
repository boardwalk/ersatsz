#include "world/journey.h"

#include "world/site.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace world {

namespace {

// A portal that puts feet within this far of a site's way out, seen from
// above, in metres, is that site's.
constexpr float kAtWayOut = 3.0F;
// Who has been this far from where a site is looked for, in cells, could
// see it.
constexpr std::int32_t kSeenWithin = kSitesWithin + kStandsOutWithin;

// Whether a cell is in a box.
bool inside(const Box& box, Cell cell) {
    return cell.x >= box.low.x && cell.x < box.low.x + box.size.x && cell.y >= box.low.y &&
           cell.y < box.low.y + box.size.y && cell.z >= box.low.z &&
           cell.z < box.low.z + box.size.z;
}

} // namespace

Journey::Journey(Land land, Places& places, Player& player, std::vector<Trail> others)
    : land_(std::move(land)), places_(places), player_(player), others_(std::move(others)) {
    for (std::size_t at = player_.done; at < player_.sites.size(); ++at) {
        const Dungeon& dungeon = places_.site(player_.sites.at(at)).dungeon;
        circuit_.insert(circuit_.end(), dungeon.circuit.begin(), dungeon.circuit.end());
    }
}

Cell Journey::placed_from() const {
    if (player_.sites.empty()) {
        return cell_of(player_.start);
    }
    return places_.site(player_.sites.back()).placement.site.cutting.out;
}

std::vector<std::uint32_t> Journey::place_ahead(const std::optional<Position>& now) {
    std::vector<std::uint32_t> placed;
    for (std::optional<Search> search = wanted(now); search; search = wanted(now)) {
        if (const std::optional<std::uint32_t> number = place(search->look())) {
            placed.push_back(*number);
        }
    }
    return placed;
}

std::optional<Journey::Search> Journey::wanted(const std::optional<Position>& now,
                                               const std::vector<Position>& others) const {
    if (stuck_ || player_.sites.size() - player_.entered >= kAhead) {
        return std::nullopt;
    }
    const Cell from = placed_from();
    Remembered seen;
    remember(seen, player_.trail, from, kSeenWithin);
    for (const Trail& trail : others_) {
        remember(seen, trail, from, kSeenWithin);
    }
    if (now) {
        remember_now(seen, *now);
    }
    for (const Position& other : others) {
        remember_now(seen, other);
    }
    return Search{
        .land = land_,
        .from = from,
        .taken = places_.extents(),
        .marks = places_.marks(),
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

bool Journey::went_in(const Position& feet) {
    if (player_.entered >= player_.sites.size()) {
        return false;
    }
    const PlacedSite& site = places_.site(player_.sites.at(player_.entered));
    if (!inside(site.placement.site.envelope, cell_of(feet))) {
        return false;
    }
    player_.entered += 1;
    return true;
}

bool Journey::came_out(const Position& feet) {
    const std::optional<std::uint32_t> site = going_to();
    if (!site) {
        return false;
    }
    const Cell out = places_.site(*site).placement.site.cutting.out;
    const Vec3 off = from_to(position_of(out), feet);
    if (std::hypot(off.x, off.z) > kAtWayOut) {
        return false;
    }
    player_.done += 1;
    // Gone through it, so gone into it, whether or not that was seen.
    player_.entered = std::max(player_.entered, player_.done);
    return true;
}

} // namespace world
