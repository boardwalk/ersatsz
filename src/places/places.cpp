#include "places/places.h"

#include "dungeon/generator.h"
#include "world/pieces.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace places {

namespace {

constexpr std::uint64_t make_group_id(PlaceId place, std::size_t index) {
    return (place << 16U) | index;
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

Place build_place(PlaceId id, const Placement& placement, Fit fit, world::Level dungeon,
                  bool is_complete) {
    Place placed;
    placed.id = id;
    placed.placement = placement;
    placed.is_complete = is_complete;
    placed.dungeon = std::move(dungeon);
    placed.hole = get_cutting_air(fit.envelope, fit.cutting);
    placed.fit = std::move(fit);
    for (auto& [chunk, pieces] : split_by_chunk(placed.dungeon.pieces)) {
        world::Box area = get_area(pieces.front());
        for (const world::Piece& piece : pieces) {
            area = join(area, get_area(piece));
        }
        placed.groups.push_back({
            .id = make_group_id(id, placed.groups.size()),
            .area = area,
            .pieces = std::move(pieces),
        });
    }
    return placed;
}

} // namespace

bool is_valid(const Placement& placement) {
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    constexpr std::int32_t kWidest = 4096;
    const world::Cell low = placement.area.low;
    const world::Cell size = placement.area.size;
    return std::abs(low.x) <= kHalfWorld && std::abs(low.z) <= kHalfWorld && low.y == 0 &&
           size.x > 0 && size.x <= kWidest && size.y == 0 && size.z > 0 && size.z <= kWidest;
}

std::optional<Fit> make_fit(const dungeon::Generator& dungeons, const world::Land& land,
                            const Placement& placement) {
    const dungeon::Kind* plan = dungeons.find_kind(placement.plan);
    return plan != nullptr && is_valid(placement) ? make_fit(land, placement.area, *plan)
                                                  : std::nullopt;
}

namespace {

Fit make_fit_or_throw(const dungeon::Generator& dungeons, const world::Land& land,
                      const Placement& placement) {
    std::optional<Fit> fit = make_fit(dungeons, land, placement);
    if (!fit) {
        throw std::invalid_argument("a place with this plan does not fit there");
    }
    return *std::move(fit);
}

} // namespace

Place make_place(const dungeon::Generator& dungeons, const world::Land& land, PlaceId id,
                 const Placement& placement) {
    Fit fit = make_fit_or_throw(dungeons, land, placement);
    dungeon::GeneratedDungeon made =
        make_place_dungeon(dungeons, placement.plan, fit, placement.seed);
    return build_place(id, placement, std::move(fit), std::move(made.level), true);
}

Place make_placed_exterior(const dungeon::Generator& dungeons, const world::Land& land, PlaceId id,
                           const Placement& placement) {
    Fit fit = make_fit_or_throw(dungeons, land, placement);
    world::Level exterior = make_place_exterior(fit);
    return build_place(id, placement, std::move(fit), std::move(exterior), false);
}

std::vector<world::Sector> get_columns(const world::Box& area) {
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

void Places::insert(KnownPlace place) {
    const PlaceId id = place.id;
    static_cast<void>(remove(id));
    for (const world::Sector column : get_columns(place.placement.area)) {
        ids_by_column_[column].push_back(id);
    }
    places_.emplace(id, std::move(place));
}

void Places::add(PlaceId id, const Placement& placement) {
    insert({.id = id, .placement = placement, .made = nullptr});
}

void Places::put(const std::shared_ptr<const Place>& made) {
    insert({.id = made->id, .placement = made->placement, .made = made});
}

void Places::remove_invalid(PlaceId id) {
    static_cast<void>(remove(id));
    invalid_.insert(id);
}

bool Places::remove(PlaceId id) {
    const auto found = places_.find(id);
    if (found == places_.end()) {
        return false;
    }
    for (const world::Sector column : get_columns(found->second.placement.area)) {
        std::erase(ids_by_column_[column], id);
    }
    places_.erase(found);
    return true;
}

const KnownPlace* Places::find_or_load(PlaceId id) {
    if (const KnownPlace* loaded = find(id)) {
        return loaded;
    }
    if (storage_ == nullptr || invalid_.contains(id)) {
        return nullptr;
    }
    const std::optional<Placement> placement = storage_->load(id);
    if (!placement || !is_valid(*placement)) {
        invalid_.insert(id);
        return nullptr;
    }
    add(id, *placement);
    return find(id);
}

bool Places::load_area(world::Cell low, world::Cell high) {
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
            for (const PlaceId id : storage_->get_ids(column)) {
                found_new = (find(id) == nullptr && find_or_load(id) != nullptr) || found_new;
            }
        }
    }
    return found_new;
}

std::vector<const KnownPlace*> Places::find_in_area(world::Cell low, world::Cell high) const {
    std::vector<PlaceId> ids;
    for (std::int32_t south = world::divide_down(low.z, world::kSectorCells);
         south <= world::divide_down(high.z - 1, world::kSectorCells); ++south) {
        for (std::int32_t east = world::divide_down(low.x, world::kSectorCells);
             east <= world::divide_down(high.x - 1, world::kSectorCells); ++east) {
            if (const auto places = ids_by_column_.find({east, 0, south});
                places != ids_by_column_.end()) {
                ids.insert(ids.end(), places->second.begin(), places->second.end());
            }
        }
    }
    std::ranges::sort(ids);
    const auto duplicates = std::ranges::unique(ids);
    ids.erase(duplicates.begin(), duplicates.end());
    std::vector<const KnownPlace*> places;
    for (const PlaceId id : ids) {
        const KnownPlace& place = places_.at(id);
        if (is_overlapping(place.placement.area, low, high)) {
            places.push_back(&place);
        }
    }
    return places;
}

std::vector<const Place::Group*> Places::find_groups_in_area(world::Cell low,
                                                             world::Cell high) const {
    std::vector<const Place::Group*> groups;
    for (const KnownPlace* place : find_in_area(low, high)) {
        if (!place->made) {
            continue;
        }
        for (const Place::Group& group : place->made->groups) {
            if (is_overlapping(group.area, low, high)) {
                groups.push_back(&group);
            }
        }
    }
    return groups;
}

std::vector<world::Box> Places::get_areas(world::Cell low, world::Cell high) {
    static_cast<void>(load_area(low, high));
    std::vector<world::Box> areas;
    for (const KnownPlace* place : find_in_area(low, high)) {
        areas.push_back(place->placement.area);
    }
    return areas;
}

namespace {

bool has_place(const std::vector<PlaceId>& places, PlaceId place) {
    return std::ranges::find(places, place) != places.end();
}

} // namespace

bool add_entered_place(Player& player, PlaceId place) {
    if (has_place(player.places_entered, place)) {
        return false;
    }
    player.places_entered.push_back(place);
    return true;
}

bool add_finished_place(Player& player, PlaceId place) {
    static_cast<void>(add_entered_place(player, place));
    if (has_place(player.places_finished, place)) {
        return false;
    }
    player.places_finished.push_back(place);
    return true;
}

bool is_valid(const Player& player) {
    return !has_place(player.places_entered, 0) &&
           std::ranges::all_of(
               player.places_finished,
               [&](PlaceId place) { return has_place(player.places_entered, place); }) &&
           std::ranges::all_of(player.trail.stays, [&](const Stay& stay) {
               return stay.arrival_seconds + std::uint64_t{stay.seconds} <=
                      player.trail.seconds_played;
           });
}

} // namespace places
