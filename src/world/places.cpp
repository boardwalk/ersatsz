#include "world/places.h"

#include "world/made_dungeon.h"
#include "world/pieces.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace world {

namespace {

// The ids of a site's locks and groups: its number, and which of them.
constexpr std::uint64_t id_of(std::uint32_t number, std::size_t which) {
    return (std::uint64_t{number} << 16U) | which;
}

// Whether two squares overlap, seen from above: each from `low`, the far
// side not in it.
bool overlap(Cell a_low, Cell a_high, Cell b_low, Cell b_high) {
    return a_low.x < b_high.x && b_low.x < a_high.x && a_low.z < b_high.z && b_low.z < a_high.z;
}

bool overlap(const Box& box, Cell low, Cell high) {
    return overlap(box.low, box.low + box.size, low, high);
}

// The cells a piece takes up, seen from above: from its lowest corner to
// the one past its highest.
Box cells_of(const Piece& piece) {
    const Bounds over = bounds(piece);
    const Cell low = cell_of(over.low);
    const Cell high = cell_of(moved(over.low, over.size)) + Cell(1, 0, 1);
    return {.low = {low.x, 0, low.z}, .size = {high.x - low.x, 0, high.z - low.z}};
}

Box joined(const Box& a, const Box& b) {
    const Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                       std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

} // namespace

namespace {

// A site with its dungeon, which is all of it or its outside: the hole
// over its cutting, how far it reaches, and its pieces in groups.
PlacedSite placed_with(std::uint32_t number, const Placement& placement, Dungeon dungeon,
                       bool whole) {
    const Site& site = placement.site;
    PlacedSite placed;
    placed.number = number;
    placed.placement = placement;
    placed.whole = whole;
    placed.dungeon = std::move(dungeon);
    for (std::size_t lock = 0; lock < placed.dungeon.locks.size(); ++lock) {
        placed.dungeon.locks.at(lock).id = id_of(number, lock);
    }
    placed.hole = cutting_air(site.envelope, site.cutting);
    placed.extent = site_extent(site);
    for (auto& [chunk, pieces] : by_chunk(placed.dungeon.pieces)) {
        Box over = cells_of(pieces.front());
        for (const Piece& piece : pieces) {
            over = joined(over, cells_of(piece));
        }
        placed.groups.push_back({
            .id = id_of(number, placed.groups.size()),
            .over = over,
            .pieces = std::move(pieces),
        });
    }
    return placed;
}

void check_sound(const Site& site) {
    if (!sound(site)) {
        throw std::invalid_argument("a site is not one that could have been placed");
    }
}

} // namespace

PlacedSite placed(std::uint32_t number, const Placement& placement) {
    check_sound(placement.site);
    return placed_with(number, placement, made_site(placement.site, placement.seed).dungeon, true);
}

PlacedSite placed_outside(std::uint32_t number, const Placement& placement) {
    check_sound(placement.site);
    return placed_with(number, placement, site_outside(placement.site), false);
}

const PlacedSite& Places::add(const Placement& placement) {
    return put(next_, placement);
}

const PlacedSite& Places::put(std::uint32_t number, const Placement& placement) {
    PlacedSite made = placed(number, placement);
    next_ = std::max(next_, number + 1);
    return sites_.insert_or_assign(number, std::move(made)).first->second;
}

bool Places::remove(std::uint32_t number) {
    return sites_.erase(number) > 0;
}

PlacedNear Places::near(Cell low, Cell high) const {
    PlacedNear nearby;
    for (const auto& [number, site] : sites_) {
        if (!overlap(site.extent, low, high)) {
            continue;
        }
        for (const PlacedSite::Group& group : site.groups) {
            if (overlap(group.over, low, high)) {
                nearby.groups.push_back(&group);
            }
        }
        for (const Portal& portal : site.dungeon.portals) {
            if (overlap(portal_reach(portal), low, high)) {
                nearby.portals.push_back(portal);
            }
        }
    }
    return nearby;
}

std::vector<Box> Places::extents() const {
    std::vector<Box> extents;
    extents.reserve(sites_.size());
    for (const auto& [number, site] : sites_) {
        extents.push_back(site.extent);
    }
    return extents;
}

std::vector<Box> Places::marks() const {
    std::vector<Box> marks;
    for (const auto& [number, site] : sites_) {
        for (const Box& mark : site_marks(site.placement.site)) {
            marks.push_back(mark);
        }
    }
    return marks;
}

bool sound(const Player& player) {
    return player.done <= player.entered && player.entered <= player.sites.size() &&
           std::ranges::none_of(player.sites, [](std::uint32_t site) { return site == 0; }) &&
           std::ranges::all_of(player.trail.stays, [&](const Stay& stay) {
               return stay.since + std::uint64_t{stay.seconds} <= player.trail.played;
           });
}

} // namespace world
