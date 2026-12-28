#include "places/places.h"

#include "chance/chance.h"
#include "dungeon/generator.h"
#include "land/cut.h"
#include "land/land.h"
#include "land/map.h"
#include "places/rooms.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace places {

namespace {

constexpr std::uint64_t make_group_id(sim::ObjectId place, std::size_t index) {
    return (place.value << 16U) | index;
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

// The land around a place, for its script. Holes do not count, since one may be its own.
class LandGround : public dungeon::Ground {
public:
    LandGround(world::Land land, world::Cell origin) : land_(std::move(land)), origin_(origin) {
        land_.holes.clear();
    }

    [[nodiscard]] double get_height(std::int32_t east, std::int32_t south) const override {
        const world::Cell at = {origin_.x + east, 0, origin_.z + south};
        return convert_to_cells(land::get_ground_height(land_, world::make_position(at)));
    }

    // Goes by the exact triangles that are stood on, hollows included.
    [[nodiscard]] std::array<double, 2> measure(world::Cell low, world::Cell high) const override {
        const Blocks blocks = get_blocks(low, high);
        const land::LandFaces faces =
            land::make_ground_faces(land_, blocks.x, blocks.z, blocks.columns * land_.block_size,
                                    blocks.rows * land_.block_size);
        double lowest = std::numeric_limits<double>::max();
        double highest = std::numeric_limits<double>::lowest();
        const auto steps_per_metre = static_cast<float>(world::kStepsPerMetre);
        for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
            for (const world::Vec3 corner : triangle) {
                const float height = (corner.y * steps_per_metre) +
                                     static_cast<float>(faces.from.y * world::kStepsPerCell);
                lowest = std::min(lowest, static_cast<double>(std::floor(height)));
                highest = std::max(highest, static_cast<double>(std::ceil(height)));
            }
        }
        return {convert_to_cells(lowest), convert_to_cells(highest)};
    }

    [[nodiscard]] bool has_wall(world::Cell low, world::Cell high) const override {
        const Blocks blocks = get_blocks(low, high);
        const land::LandSquares squares(*land_.map, blocks.x, blocks.z, blocks.columns, blocks.rows,
                                        land_.block_size);
        for (std::int32_t i = 0; i < blocks.columns; ++i) {
            for (std::int32_t j = 0; j < blocks.rows; ++j) {
                if (should_cut(squares.make_square(i, j, true), true)) {
                    return true;
                }
            }
        }
        return false;
    }

    [[nodiscard]] std::int32_t get_block_size() const override {
        return land_.block_size;
    }

private:
    struct Blocks {
        std::int32_t x = 0;
        std::int32_t z = 0;
        std::int32_t columns = 0;
        std::int32_t rows = 0;
    };

    // The whole blocks that the area touches, in cells of the world.
    [[nodiscard]] Blocks get_blocks(world::Cell low, world::Cell high) const {
        const std::int32_t size = land_.block_size;
        const std::int32_t x = world::divide_down(origin_.x + low.x, size) * size;
        const std::int32_t z = world::divide_down(origin_.z + low.z, size) * size;
        return {
            .x = x,
            .z = z,
            .columns = world::divide_down(origin_.x + high.x - x + size - 1, size),
            .rows = world::divide_down(origin_.z + high.z - z + size - 1, size),
        };
    }

    // From steps of the world to cells above the origin.
    [[nodiscard]] double convert_to_cells(double steps) const {
        return (steps / world::kStepsPerCell) - origin_.y;
    }

    world::Land land_;
    world::Cell origin_;
};

std::optional<dungeon::GeneratedDungeon> make_dungeon(const dungeon::Generator& dungeons,
                                                      const world::Land& land,
                                                      const Placement& placement, bool whole) {
    if (land.map == nullptr || !is_valid(placement)) {
        return std::nullopt;
    }
    const world::Cell origin = get_origin(land, placement.area);
    const LandGround ground(land, origin);
    return dungeons.make(
        {
            .kind = placement.kind,
            .plan = placement.plan,
            .seed = placement.seed,
            .origin = origin,
            .size = placement.area.size,
        },
        ground, whole);
}

Place build_place(sim::ObjectId id, const Placement& placement,
                  std::optional<dungeon::GeneratedDungeon> made, bool is_complete) {
    if (!made) {
        throw std::invalid_argument("the ground does not suit this place");
    }
    Place placed;
    placed.id = id;
    placed.placement = placement;
    placed.is_complete = is_complete;
    placed.dungeon = std::move(made->level);
    placed.outside = std::move(made->outside);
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
           low.x % kAlign == 0 && low.z % kAlign == 0 && size.x > 0 && size.x <= kWidest &&
           size.y == 0 && size.z > 0 && size.z <= kWidest;
}

world::Cell get_origin(const world::Land& land, const world::Box& area) {
    world::Land whole = land;
    whole.holes.clear();
    const std::int32_t ground =
        land::get_ground_height(whole, world::make_position({area.low.x, 0, area.low.z}));
    return {area.low.x, world::divide_down(ground + world::kStepsPerCell - 1, world::kStepsPerCell),
            area.low.z};
}

std::optional<dungeon::Outside> make_outside(const dungeon::Generator& dungeons,
                                             const world::Land& land, const Placement& placement) {
    std::optional<dungeon::GeneratedDungeon> made = make_dungeon(dungeons, land, placement, false);
    return made ? std::optional(std::move(made->outside)) : std::nullopt;
}

Place make_place(const dungeon::Generator& dungeons, const world::Land& land, sim::ObjectId id,
                 const Placement& placement) {
    return build_place(id, placement, make_dungeon(dungeons, land, placement, true), true);
}

Place make_placed_exterior(const dungeon::Generator& dungeons, const world::Land& land,
                           sim::ObjectId id, const Placement& placement) {
    return build_place(id, placement, make_dungeon(dungeons, land, placement, false), false);
}

namespace {

// In metres. A position is tested this far above it, so that lying on a floor is not
// being in it, and what is moved is put this far from the walls.
constexpr float kAboveFloor = 0.25F;
constexpr float kFromWalls = 0.5F;

// The depth of a position under the surface of the land, in metres. Negative above it.
float get_depth(const world::Land& land, const world::Position& at) {
    const world::Cell cell = world::get_cell(at);
    const float height = world::get_offset(world::make_position({cell.x, 0, cell.z}), at).y;
    return (static_cast<float>(land::get_ground_height(land, at)) /
            static_cast<float>(world::kStepsPerMetre)) -
           height;
}

// True inside something solid of the place, and under the land outside its rooms.
bool is_lost(const Place& place, const world::Land& land, const world::Position& at) {
    const world::Position above = world::add_offset(at, {0.0F, kAboveFloor, 0.0F});
    const auto holds = [&above](const auto& each) { return world::is_inside(each, above); };
    return std::ranges::any_of(place.dungeon.pieces, holds) ||
           (get_depth(land, above) > 0.0F && std::ranges::none_of(place.dungeon.spaces, holds));
}

// On the floor of the box, as near to `at` as its walls allow.
world::Position get_nearest_inside(const world::Box& box, const world::Position& at) {
    const world::Position low = world::make_position(box.low);
    const world::Vec3 size = world::convert_to_metres(box.size);
    const world::Vec3 from_low = world::get_offset(low, at);
    const auto keep_inside = [](float value, float length) {
        return length <= 2.0F * kFromWalls ? length / 2.0F
                                           : std::clamp(value, kFromWalls, length - kFromWalls);
    };
    return world::normalize(world::add_offset(
        low, {keep_inside(from_low.x, size.x), 0.0F, keep_inside(from_low.z, size.z)}));
}

// Out of the sides of what stands in the open, such as a tower. Beside the rock of the
// rooms there is only more ground.
void add_ways_out(std::vector<world::Position>& candidates, const Place& place,
                  const world::Position& at) {
    const world::Position above = world::add_offset(at, {0.0F, kAboveFloor, 0.0F});
    const world::Cell in_rooms = world::get_cell(above) - place.outside.inside.low;
    const world::Cell rooms = place.outside.inside.size;
    if (in_rooms.x >= 0 && in_rooms.y >= 0 && in_rooms.z >= 0 && in_rooms.x < rooms.x &&
        in_rooms.y < rooms.y && in_rooms.z < rooms.z) {
        return;
    }
    for (const world::Piece& piece : place.dungeon.pieces) {
        if (!world::is_inside(piece, above)) {
            continue;
        }
        const world::Bounds bounds = world::get_bounds(piece);
        const world::Vec3 in = world::get_offset(bounds.low, at);
        for (const world::Vec3 out : {
                 world::Vec3(-kFromWalls, in.y, in.z),
                 world::Vec3(bounds.size.x + kFromWalls, in.y, in.z),
                 world::Vec3(in.x, in.y, -kFromWalls),
                 world::Vec3(in.x, in.y, bounds.size.z + kFromWalls),
             }) {
            candidates.push_back(world::normalize(world::add_offset(bounds.low, out)));
        }
    }
}

} // namespace

std::optional<world::Position> find_free_position(const Place& place, const world::Land& land,
                                                  const world::Position& at) {
    // A hole in the land's surface is not ground to stand on, but the land goes on under it.
    world::Land whole = land;
    whole.holes.clear();
    const world::Cell cell = world::get_cell(at);
    const world::Box& area = place.placement.area;
    const bool is_over = cell.x >= area.low.x && cell.x < area.low.x + area.size.x &&
                         cell.z >= area.low.z && cell.z < area.low.z + area.size.z;
    if (!is_over || !is_lost(place, whole, at)) {
        return std::nullopt;
    }
    std::vector<world::Position> candidates;
    for (const world::Space& space : place.dungeon.spaces) {
        for (const world::Box& box : space.boxes) {
            candidates.push_back(get_nearest_inside(box, at));
        }
    }
    add_ways_out(candidates, place, at);
    // Straight up to the surface of the land.
    candidates.push_back(
        world::normalize(world::add_offset(at, {0.0F, get_depth(whole, at), 0.0F})));
    std::optional<world::Position> nearest;
    float least = std::numeric_limits<float>::max();
    for (const world::Position& candidate : candidates) {
        const world::Vec3 way = world::get_offset(at, candidate);
        const float distance = (way.x * way.x) + (way.y * way.y) + (way.z * way.z);
        if (distance < least && !is_lost(place, whole, candidate)) {
            nearest = candidate;
            least = distance;
        }
    }
    return nearest.value_or(place.outside.entrance);
}

std::uint64_t make_place_seed(const world::Box& area) {
    const auto x = static_cast<std::uint32_t>(area.low.x);
    const auto z = static_cast<std::uint32_t>(area.low.z);
    // The bits that a double has room for.
    return chance::scramble((std::uint64_t{x} << 32U) | z) >> 11U;
}

void add_spaces(world::Level& level, const world::Level& dungeon) {
    const auto get_first_open = [](const world::Level& source) {
        return source.spaces.cbegin() +
               static_cast<std::ptrdiff_t>(source.spaces.size() - source.open_space_count);
    };
    std::vector<world::Space> spaces(level.spaces.cbegin(), get_first_open(level));
    spaces.insert(spaces.end(), dungeon.spaces.cbegin(), get_first_open(dungeon));
    spaces.insert(spaces.end(), get_first_open(level), level.spaces.cend());
    spaces.insert(spaces.end(), get_first_open(dungeon), dungeon.spaces.cend());
    level.spaces = std::move(spaces);
    level.open_space_count += dungeon.open_space_count;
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
    const sim::ObjectId id = place.id;
    static_cast<void>(remove(id));
    for (const world::Sector column : get_columns(place.placement.area)) {
        ids_by_column_[column].push_back(id);
    }
    places_.emplace(id, std::move(place));
}

void Places::add(sim::ObjectId id, const Placement& placement) {
    insert({.id = id, .placement = placement, .made = nullptr});
}

void Places::put(const std::shared_ptr<const Place>& made) {
    insert({.id = made->id, .placement = made->placement, .made = made});
}

void Places::remove_invalid(sim::ObjectId id) {
    static_cast<void>(remove(id));
    invalid_.insert(id);
}

bool Places::remove(sim::ObjectId id) {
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

const KnownPlace* Places::find_or_load(sim::ObjectId id) {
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
            for (const sim::ObjectId id : storage_->get_ids(column)) {
                found_new = (find(id) == nullptr && find_or_load(id) != nullptr) || found_new;
            }
        }
    }
    return found_new;
}

std::vector<const KnownPlace*> Places::find_in_area(world::Cell low, world::Cell high) const {
    std::vector<sim::ObjectId> ids;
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
    for (const sim::ObjectId id : ids) {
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

bool has_place(const std::vector<sim::ObjectId>& places, sim::ObjectId place) {
    return std::ranges::find(places, place) != places.end();
}

} // namespace

bool add_entered_place(Player& player, sim::ObjectId place) {
    if (has_place(player.places_entered, place)) {
        return false;
    }
    player.places_entered.push_back(place);
    return true;
}

bool add_finished_place(Player& player, sim::ObjectId place) {
    static_cast<void>(add_entered_place(player, place));
    if (has_place(player.places_finished, place)) {
        return false;
    }
    player.places_finished.push_back(place);
    return true;
}

bool is_valid(const Player& player) {
    return !has_place(player.places_entered, {}) &&
           std::ranges::all_of(
               player.places_finished,
               [&](sim::ObjectId place) { return has_place(player.places_entered, place); }) &&
           std::ranges::all_of(player.trail.stays, [&](const Stay& stay) {
               return stay.arrival_seconds + std::uint64_t{stay.seconds} <=
                      player.trail.seconds_played;
           });
}

} // namespace places
