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

PlacedSite made(std::uint32_t number, const Placement& placement) {
    const Site& site = placement.site;
    PlacedSite placed;
    placed.number = number;
    placed.placement = placement;
    placed.dungeon = made_site(site, placement.seed).dungeon;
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

} // namespace

const PlacedSite& Places::add(const Placement& placement) {
    const auto number = static_cast<std::uint32_t>(sites_.size() + 1);
    return sites_.emplace_back(made(number, placement));
}

PlacedNear Places::near(Cell low, Cell high) const {
    PlacedNear nearby;
    for (const PlacedSite& site : sites_) {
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
        for (const Lock& lock : site.dungeon.locks) {
            const Cell key = cell_of(lock.key);
            if (overlap(lock.door, low, high) || overlap(key, key + Cell(1, 0, 1), low, high)) {
                nearby.locks.push_back(lock);
            }
        }
    }
    return nearby;
}

std::vector<Box> Places::extents() const {
    std::vector<Box> extents;
    extents.reserve(sites_.size());
    for (const PlacedSite& site : sites_) {
        extents.push_back(site.extent);
    }
    return extents;
}

std::vector<Box> Places::marks() const {
    std::vector<Box> marks;
    for (const PlacedSite& site : sites_) {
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
