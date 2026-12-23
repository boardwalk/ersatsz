#include "places/places.h"

#include "dungeon/made.h"
#include "world/pieces.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace places {

namespace {

// The ids of a site's groups: its number, and which of them.
constexpr std::uint64_t id_of(std::uint32_t number, std::size_t which) {
    return (std::uint64_t{number} << 16U) | which;
}

// Whether two squares overlap, seen from above: each from `low`, the far
// side not in it.
bool overlap(world::Cell a_low, world::Cell a_high, world::Cell b_low, world::Cell b_high) {
    return a_low.x < b_high.x && b_low.x < a_high.x && a_low.z < b_high.z && b_low.z < a_high.z;
}

bool overlap(const world::Box& box, world::Cell low, world::Cell high) {
    return overlap(box.low, box.low + box.size, low, high);
}

// The cells a piece takes up, seen from above: from its lowest corner to
// the one past its highest.
world::Box cells_of(const world::Piece& piece) {
    const world::Bounds over = bounds(piece);
    const world::Cell low = cell_of(over.low);
    const world::Cell high = cell_of(moved(over.low, over.size)) + world::Cell(1, 0, 1);
    return {.low = {low.x, 0, low.z}, .size = {high.x - low.x, 0, high.z - low.z}};
}

world::Box joined(const world::Box& a, const world::Box& b) {
    const world::Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const world::Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                              std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

} // namespace

namespace {

// A site with its dungeon, which is all of it or its outside: the hole
// over its cutting, how far it reaches, and its pieces in groups.
PlacedSite placed_with(std::uint32_t number, const Placement& placement, world::Level dungeon,
                       bool whole) {
    const Site& site = placement.site;
    PlacedSite placed;
    placed.number = number;
    placed.placement = placement;
    placed.whole = whole;
    placed.dungeon = std::move(dungeon);
    placed.hole = cutting_air(site.envelope, site.cutting);
    placed.extent = site_extent(site);
    for (auto& [chunk, pieces] : by_chunk(placed.dungeon.pieces)) {
        world::Box over = cells_of(pieces.front());
        for (const world::Piece& piece : pieces) {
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

std::vector<world::Sector> columns_over(const Site& site) {
    const world::Box extent = site_extent(site);
    const world::Cell high = extent.low + extent.size;
    std::vector<world::Sector> columns;
    for (std::int32_t south = world::floor_divide(extent.low.z, world::kSectorCells);
         south <= world::floor_divide(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::floor_divide(extent.low.x, world::kSectorCells);
             east <= world::floor_divide(high.x - 1, world::kSectorCells); ++east) {
            columns.emplace_back(east, 0, south);
        }
    }
    std::ranges::sort(columns);
    return columns;
}

const PlacedSite& Places::add(const Placement& placement) {
    return put(next_, placement);
}

const PlacedSite& Places::put(std::uint32_t number, const Placement& placement) {
    PlacedSite made = placed(number, placement);
    next_ = std::max(next_, number + 1);
    static_cast<void>(remove(number));
    for (const world::Sector column : columns_over(placement.site)) {
        over_[column].push_back(number);
    }
    return sites_.insert_or_assign(number, std::move(made)).first->second;
}

bool Places::remove(std::uint32_t number) {
    const auto found = sites_.find(number);
    if (found == sites_.end()) {
        return false;
    }
    for (const world::Sector column : columns_over(found->second.placement.site)) {
        std::erase(over_[column], number);
    }
    sites_.erase(found);
    return true;
}

const PlacedSite* Places::find_kept(std::uint32_t number) {
    if (const PlacedSite* here = find(number)) {
        return here;
    }
    if (keeper_ == nullptr || unmade_.contains(number)) {
        return nullptr;
    }
    const std::optional<Placement> kept = keeper_->kept(number);
    if (!kept) {
        return nullptr;
    }
    try {
        return &put(number, *kept);
    } catch (const std::exception&) {
        // A site its dungeon cannot be made in, as a newer rule has it: it
        // is as if it were not there.
        unmade_.insert(number);
        return nullptr;
    }
}

bool Places::look(world::Cell low, world::Cell high) {
    if (keeper_ == nullptr) {
        return false;
    }
    bool any = false;
    for (std::int32_t south = world::floor_divide(low.z, world::kSectorCells);
         south <= world::floor_divide(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::floor_divide(low.x, world::kSectorCells);
             east <= world::floor_divide(high.x - 1, world::kSectorCells); ++east) {
            const world::Sector column(east, 0, south);
            if (!looked_.insert(column).second) {
                continue;
            }
            for (const std::uint32_t number : keeper_->over(column)) {
                any = (find(number) == nullptr && find_kept(number) != nullptr) || any;
            }
        }
    }
    return any;
}

std::vector<const PlacedSite*> Places::over(world::Cell low, world::Cell high) const {
    std::vector<std::uint32_t> numbers;
    for (std::int32_t south = world::floor_divide(low.z, world::kSectorCells);
         south <= world::floor_divide(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::floor_divide(low.x, world::kSectorCells);
             east <= world::floor_divide(high.x - 1, world::kSectorCells); ++east) {
            if (const auto found = over_.find({east, 0, south}); found != over_.end()) {
                numbers.insert(numbers.end(), found->second.begin(), found->second.end());
            }
        }
    }
    std::ranges::sort(numbers);
    const auto twice = std::ranges::unique(numbers);
    numbers.erase(twice.begin(), twice.end());
    std::vector<const PlacedSite*> found;
    for (const std::uint32_t number : numbers) {
        const PlacedSite& site = sites_.at(number);
        if (overlap(site.extent, low, high)) {
            found.push_back(&site);
        }
    }
    return found;
}

PlacedNear Places::near(world::Cell low, world::Cell high) const {
    PlacedNear nearby;
    for (const PlacedSite* site : over(low, high)) {
        for (const PlacedSite::Group& group : site->groups) {
            if (overlap(group.over, low, high)) {
                nearby.groups.push_back(&group);
            }
        }
        for (const world::Portal& portal : site->dungeon.portals) {
            if (overlap(portal_reach(portal), low, high)) {
                nearby.portals.push_back(portal);
            }
        }
    }
    return nearby;
}

std::vector<world::Box> Places::extents(world::Cell low, world::Cell high) {
    static_cast<void>(look(low, high));
    std::vector<world::Box> extents;
    for (const PlacedSite* site : over(low, high)) {
        extents.push_back(site->extent);
    }
    return extents;
}

std::vector<world::Box> Places::marks(world::Cell low, world::Cell high) {
    static_cast<void>(look(low, high));
    std::vector<world::Box> marks;
    for (const PlacedSite* site : over(low, high)) {
        for (const world::Box& mark : site_marks(site->placement.site)) {
            marks.push_back(mark);
        }
    }
    return marks;
}

namespace {

bool has(const std::vector<std::uint32_t>& sites, std::uint32_t site) {
    return std::ranges::find(sites, site) != sites.end();
}

} // namespace

bool went_in(Player& player, std::uint32_t site) {
    if (has(player.sites_entered, site)) {
        return false;
    }
    player.sites_entered.push_back(site);
    return true;
}

bool came_out(Player& player, std::uint32_t site) {
    // Gone through it, so gone into it, whether or not that was seen.
    static_cast<void>(went_in(player, site));
    if (has(player.sites_finished, site)) {
        return false;
    }
    player.sites_finished.push_back(site);
    return true;
}

bool sound(const Player& player) {
    return !has(player.sites_entered, 0) &&
           std::ranges::all_of(
               player.sites_finished,
               [&](std::uint32_t site) { return has(player.sites_entered, site); }) &&
           std::ranges::all_of(player.trail.stays, [&](const Stay& stay) {
               return stay.arrival_seconds + std::uint64_t{stay.seconds} <=
                      player.trail.seconds_played;
           });
}

} // namespace places
