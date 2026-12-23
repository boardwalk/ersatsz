#include "places/places.h"

#include "dungeon/generator.h"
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

constexpr std::uint64_t make_group_id(std::uint32_t number, std::size_t index) {
    return (std::uint64_t{number} << 16U) | index;
}

bool is_overlapping(world::Cell a_low, world::Cell a_high, world::Cell b_low, world::Cell b_high) {
    return a_low.x < b_high.x && b_low.x < a_high.x && a_low.z < b_high.z && b_low.z < a_high.z;
}

bool is_overlapping(const world::Box& box, world::Cell low, world::Cell high) {
    return is_overlapping(box.low, box.low + box.size, low, high);
}

world::Box get_area(const world::Piece& piece) {
    const world::Bounds bounds = get_bounds(piece);
    const world::Cell low = get_cell(bounds.low);
    const world::Cell high = get_cell(add_offset(bounds.low, bounds.size)) + world::Cell(1, 0, 1);
    return {.low = {low.x, 0, low.z}, .size = {high.x - low.x, 0, high.z - low.z}};
}

world::Box join(const world::Box& a, const world::Box& b) {
    const world::Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const world::Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                              std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

} // namespace

namespace {

PlacedSite build_placed_site(std::uint32_t number, const Placement& placement, world::Level dungeon,
                             bool is_complete) {
    const Site& site = placement.site;
    PlacedSite placed;
    placed.number = number;
    placed.placement = placement;
    placed.is_complete = is_complete;
    placed.dungeon = std::move(dungeon);
    placed.hole = get_cutting_air(site.envelope, site.cutting);
    placed.area = get_site_area(site);
    for (auto& [chunk, pieces] : split_by_chunk(placed.dungeon.pieces)) {
        world::Box area = get_area(pieces.front());
        for (const world::Piece& piece : pieces) {
            area = join(area, get_area(piece));
        }
        placed.groups.push_back({
            .id = make_group_id(number, placed.groups.size()),
            .area = area,
            .pieces = std::move(pieces),
        });
    }
    return placed;
}

void check_site(const Site& site) {
    if (!is_valid(site)) {
        throw std::invalid_argument("a site is not one that could have been placed");
    }
}

} // namespace

PlacedSite make_placed_site(std::uint32_t number, const Placement& placement) {
    check_site(placement.site);
    return build_placed_site(number, placement,
                             make_site_dungeon(placement.site, placement.seed).level, true);
}

PlacedSite make_placed_exterior(std::uint32_t number, const Placement& placement) {
    check_site(placement.site);
    return build_placed_site(number, placement, make_site_exterior(placement.site), false);
}

std::vector<world::Sector> get_site_columns(const Site& site) {
    const world::Box area = get_site_area(site);
    const world::Cell high = area.low + area.size;
    std::vector<world::Sector> columns;
    for (std::int32_t south = world::divide_down(area.low.z, world::kSectorCells);
         south <= world::divide_down(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::divide_down(area.low.x, world::kSectorCells);
             east <= world::divide_down(high.x - 1, world::kSectorCells); ++east) {
            columns.emplace_back(east, 0, south);
        }
    }
    std::ranges::sort(columns);
    return columns;
}

const PlacedSite& PlacedSites::add(const Placement& placement) {
    return put(next_number_, placement);
}

const PlacedSite& PlacedSites::put(std::uint32_t number, const Placement& placement) {
    PlacedSite site = make_placed_site(number, placement);
    next_number_ = std::max(next_number_, number + 1);
    static_cast<void>(remove(number));
    for (const world::Sector column : get_site_columns(placement.site)) {
        numbers_by_column_[column].push_back(number);
    }
    return sites_.insert_or_assign(number, std::move(site)).first->second;
}

bool PlacedSites::remove(std::uint32_t number) {
    const auto found = sites_.find(number);
    if (found == sites_.end()) {
        return false;
    }
    for (const world::Sector column : get_site_columns(found->second.placement.site)) {
        std::erase(numbers_by_column_[column], number);
    }
    sites_.erase(found);
    return true;
}

const PlacedSite* PlacedSites::find_or_load(std::uint32_t number) {
    if (const PlacedSite* loaded = find(number)) {
        return loaded;
    }
    if (storage_ == nullptr || invalid_.contains(number)) {
        return nullptr;
    }
    const std::optional<Placement> placement = storage_->load(number);
    if (!placement) {
        return nullptr;
    }
    try {
        return &put(number, *placement);
    } catch (const std::exception&) {
        invalid_.insert(number);
        return nullptr;
    }
}

bool PlacedSites::load_area(world::Cell low, world::Cell high) {
    if (storage_ == nullptr) {
        return false;
    }
    bool found_new = false;
    for (std::int32_t south = world::divide_down(low.z, world::kSectorCells);
         south <= world::divide_down(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::divide_down(low.x, world::kSectorCells);
             east <= world::divide_down(high.x - 1, world::kSectorCells); ++east) {
            const world::Sector column(east, 0, south);
            if (!loaded_columns_.insert(column).second) {
                continue;
            }
            for (const std::uint32_t number : storage_->get_numbers(column)) {
                found_new =
                    (find(number) == nullptr && find_or_load(number) != nullptr) || found_new;
            }
        }
    }
    return found_new;
}

std::vector<const PlacedSite*> PlacedSites::find_in_area(world::Cell low, world::Cell high) const {
    std::vector<std::uint32_t> numbers;
    for (std::int32_t south = world::divide_down(low.z, world::kSectorCells);
         south <= world::divide_down(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::divide_down(low.x, world::kSectorCells);
             east <= world::divide_down(high.x - 1, world::kSectorCells); ++east) {
            if (const auto sites = numbers_by_column_.find({east, 0, south});
                sites != numbers_by_column_.end()) {
                numbers.insert(numbers.end(), sites->second.begin(), sites->second.end());
            }
        }
    }
    std::ranges::sort(numbers);
    const auto duplicates = std::ranges::unique(numbers);
    numbers.erase(duplicates.begin(), duplicates.end());
    std::vector<const PlacedSite*> sites;
    for (const std::uint32_t number : numbers) {
        const PlacedSite& site = sites_.at(number);
        if (is_overlapping(site.area, low, high)) {
            sites.push_back(&site);
        }
    }
    return sites;
}

NearbyParts PlacedSites::find_parts_in_area(world::Cell low, world::Cell high) const {
    NearbyParts nearby;
    for (const PlacedSite* site : find_in_area(low, high)) {
        for (const PlacedSite::Group& group : site->groups) {
            if (is_overlapping(group.area, low, high)) {
                nearby.groups.push_back(&group);
            }
        }
        for (const world::Portal& portal : site->dungeon.portals) {
            if (is_overlapping(get_portal_bounds(portal), low, high)) {
                nearby.portals.push_back(portal);
            }
        }
    }
    return nearby;
}

std::vector<world::Box> PlacedSites::get_areas(world::Cell low, world::Cell high) {
    static_cast<void>(load_area(low, high));
    std::vector<world::Box> areas;
    for (const PlacedSite* site : find_in_area(low, high)) {
        areas.push_back(site->area);
    }
    return areas;
}

std::vector<world::Box> PlacedSites::get_obstacles(world::Cell low, world::Cell high) {
    static_cast<void>(load_area(low, high));
    std::vector<world::Box> obstacles;
    for (const PlacedSite* site : find_in_area(low, high)) {
        for (const world::Box& obstacle : get_site_obstacles(site->placement.site)) {
            obstacles.push_back(obstacle);
        }
    }
    return obstacles;
}

namespace {

bool has_site(const std::vector<std::uint32_t>& sites, std::uint32_t site) {
    return std::ranges::find(sites, site) != sites.end();
}

} // namespace

bool add_entered_site(Player& player, std::uint32_t site) {
    if (has_site(player.sites_entered, site)) {
        return false;
    }
    player.sites_entered.push_back(site);
    return true;
}

bool add_finished_site(Player& player, std::uint32_t site) {
    static_cast<void>(add_entered_site(player, site));
    if (has_site(player.sites_finished, site)) {
        return false;
    }
    player.sites_finished.push_back(site);
    return true;
}

bool is_valid(const Player& player) {
    return !has_site(player.sites_entered, 0) &&
           std::ranges::all_of(
               player.sites_finished,
               [&](std::uint32_t site) { return has_site(player.sites_entered, site); }) &&
           std::ranges::all_of(player.trail.stays, [&](const Stay& stay) {
               return stay.arrival_seconds + std::uint64_t{stay.seconds} <=
                      player.trail.seconds_played;
           });
}

} // namespace places
