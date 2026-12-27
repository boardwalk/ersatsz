#include "places/site.h"

#include "chance/chance.h"
#include "land/cut.h"
#include "land/land.h"
#include "land/map.h"
#include "land/walk.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace places {

namespace {

// Sizes are in cells, and heights of the ground in steps. Sites are aligned so
// that the hole for the cutting is made of whole blocks.
constexpr std::int32_t kAlign = dungeon::kCuttingStep;
constexpr std::int32_t kCuttingHalfWidth = 4;
constexpr std::int32_t kCuttingWall = 4;
// The walls of the cutting are this much higher than the ground beside them.
constexpr std::int32_t kKerb = 2;
// The least ground above the envelope.
constexpr std::int32_t kCover = 6;
// The entrance is this far below the top of the envelope.
constexpr std::int32_t kEntranceBelowTop = 24;
constexpr std::int32_t kMaxCuttingLength = 128;
constexpr std::int32_t kMaxUnevenness = 2048;
constexpr std::int32_t kMaxEntranceUnevenness = 256;
constexpr std::int32_t kBaseWidth = 20;
constexpr std::int32_t kShaftWidth = 12;
constexpr std::int32_t kCapWidth = 16;
constexpr std::int32_t kBaseHeight = 8;
constexpr std::int32_t kShaftHeight = 72;
constexpr std::int32_t kCapHeight = 4;
static_assert(kBaseHeight + kShaftHeight + kCapHeight == kTowerHeight);
constexpr std::int32_t kTowerOffset = kCuttingHalfWidth + kCuttingWall + 8 + (kBaseWidth / 2);
// The way out leads to the ground beside the west end of the cutting.
constexpr std::int32_t kExitOffsetEast = 8;
constexpr std::int32_t kExitOffsetSouth = kCuttingHalfWidth + kCuttingWall + 8;
constexpr std::int32_t kApproachDistance = 6;
// The distance that paths keep from obstacles.
constexpr std::int32_t kPathMargin = 2;
// Paths stay within this distance of their two ends.
constexpr std::int32_t kMaxDetour = 300;

constexpr std::int32_t align_up(std::int32_t value, std::int32_t step) {
    return world::divide_down(value + step - 1, step) * step;
}

std::int32_t get_ground_height(const world::Land& land, std::int32_t x, std::int32_t z) {
    return land::get_ground_height(land, world::make_position({x, 0, z}));
}

struct HeightRange {
    std::int32_t low = std::numeric_limits<std::int32_t>::max();
    std::int32_t high = std::numeric_limits<std::int32_t>::min();

    void add(std::int32_t height) {
        low = std::min(low, height);
        high = std::max(high, height);
    }
};

// Measures every `step` cells, and at the far edges.
HeightRange measure_ground(const world::Land& land, world::Cell low, world::Cell high,
                           std::int32_t step) {
    HeightRange range;
    for (std::int32_t x = low.x; x <= high.x;
         x = x == high.x ? x + 1 : std::min(x + step, high.x)) {
        for (std::int32_t z = low.z; z <= high.z;
             z = z == high.z ? z + 1 : std::min(z + step, high.z)) {
            range.add(get_ground_height(land, x, z));
        }
    }
    return range;
}

// Measures the exact triangles that are stood on, hollows included, over whole
// blocks.
HeightRange measure_surface(const world::Land& land, world::Cell low, world::Cell high) {
    const std::int32_t x = world::divide_down(low.x, land.block_size) * land.block_size;
    const std::int32_t z = world::divide_down(low.z, land.block_size) * land.block_size;
    const land::LandFaces faces = land::make_ground_faces(
        land, x, z, align_up(high.x - x, land.block_size), align_up(high.z - z, land.block_size));
    HeightRange range;
    const auto steps_per_metre = static_cast<float>(world::kStepsPerMetre);
    for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
        for (const world::Vec3 corner : triangle) {
            const float height = (corner.y * steps_per_metre) +
                                 static_cast<float>(faces.from.y * world::kStepsPerCell);
            range.add(static_cast<std::int32_t>(std::floor(height)));
            range.add(static_cast<std::int32_t>(std::ceil(height)));
        }
    }
    return range;
}

bool has_wall(const world::Land& land, world::Cell low, world::Cell high) {
    const std::int32_t x = world::divide_down(low.x, land.block_size) * land.block_size;
    const std::int32_t z = world::divide_down(low.z, land.block_size) * land.block_size;
    const std::int32_t columns = align_up(high.x - x, land.block_size) / land.block_size;
    const std::int32_t rows = align_up(high.z - z, land.block_size) / land.block_size;
    const land::LandSquares squares(*land.map, x, z, columns, rows, land.block_size);
    for (std::int32_t i = 0; i < columns; ++i) {
        for (std::int32_t j = 0; j < rows; ++j) {
            if (should_cut(squares.make_square(i, j, true), true)) {
                return true;
            }
        }
    }
    return false;
}

constexpr std::int32_t get_cell_below(std::int32_t steps) {
    return world::divide_down(steps, world::kStepsPerCell);
}

constexpr std::int32_t get_cell_above(std::int32_t steps) {
    return world::divide_down(steps + world::kStepsPerCell - 1, world::kStepsPerCell);
}

struct CuttingSize {
    std::int32_t length = 0;
    std::int32_t ramp_top = 0;
};

// A longer cutting starts on different ground, which may need another length,
// so this repeats until it fits.
template <typename Ground>
std::optional<CuttingSize> find_cutting_size(world::Cell entrance, const Ground& measure_west_end) {
    std::int32_t length = 2 * kEntranceBelowTop;
    for (int round = 0; round < 8; ++round) {
        const HeightRange west_end = measure_west_end(entrance.x - length);
        const std::int32_t ramp_top = get_cell_above(west_end.high);
        const std::int32_t needed = align_up(2 * (ramp_top - entrance.y), kAlign);
        if (needed > kMaxCuttingLength || ramp_top <= entrance.y ||
            west_end.high - west_end.low > kMaxEntranceUnevenness) {
            return std::nullopt;
        }
        if (needed <= length) {
            return CuttingSize{.length = length, .ramp_top = ramp_top};
        }
        length = needed;
    }
    return std::nullopt;
}

std::vector<world::Box> make_tower(const world::Land& land, world::Cell entrance,
                                   std::int32_t length) {
    const world::Cell middle = {entrance.x - (length / 2), 0, entrance.z - kTowerOffset};
    const HeightRange ground =
        measure_ground(land, middle - world::Cell(kBaseWidth / 2, 0, kBaseWidth / 2),
                       middle + world::Cell(kBaseWidth / 2, 0, kBaseWidth / 2), 4);
    const std::int32_t foot = get_cell_below(ground.low) - 4;
    const std::int32_t base = get_cell_above(ground.high) + kBaseHeight;
    const auto make_block = [&middle](std::int32_t width, std::int32_t bottom, std::int32_t top) {
        return world::Box{
            .low = {middle.x - (width / 2), bottom, middle.z - (width / 2)},
            .size = {width, top - bottom, width},
        };
    };
    return {
        make_block(kBaseWidth, foot, base),
        make_block(kShaftWidth, base, base + kShaftHeight),
        make_block(kCapWidth, base + kShaftHeight, base + kShaftHeight + kCapHeight),
    };
}

world::Cell get_entrance(const Site& site) {
    return get_cell(dungeon::get_entrance(site.envelope));
}

world::Box join(const world::Box& a, const world::Box& b) {
    const world::Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const world::Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                              std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

world::Box add_margin(const world::Box& box, std::int32_t margin) {
    return {
        .low = box.low - world::Cell(margin, 0, margin),
        .size = box.size + world::Cell(2 * margin, 0, 2 * margin),
    };
}

} // namespace

bool is_valid(const Site& site) {
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    constexpr std::int32_t kHighest = 1'048'576;
    constexpr std::int32_t kWidest = 4096;
    constexpr std::size_t kMostTower = 16;
    const auto is_in_world = [](world::Cell cell) {
        return std::abs(cell.x) <= kHalfWorld && std::abs(cell.z) <= kHalfWorld &&
               std::abs(cell.y) <= kHighest;
    };
    const auto is_height_valid = [](std::int32_t cell) { return std::abs(cell) <= kHighest; };
    const world::Cell size = site.envelope.size;
    const dungeon::Cutting& cutting = site.cutting;
    const bool is_envelope_valid =
        is_in_world(site.envelope.low) && size.x > 0 && size.y > 0 && size.z > 0 &&
        size.x <= (dungeon::kMaxEnvelopeColumns + 1) * dungeon::kColumnCells &&
        size.z <= (dungeon::kMaxEnvelopeColumns + 1) * dungeon::kColumnCells &&
        size.y <= (dungeon::kMaxEnvelopeFloors + 1) * dungeon::kFloorCells;
    const bool is_cutting_valid =
        cutting.length > 0 && cutting.length <= kWidest &&
        cutting.wall_tops.size() <= static_cast<std::size_t>(kWidest / dungeon::kCuttingStep) &&
        is_height_valid(cutting.ramp_top) && is_height_valid(cutting.back_top) &&
        is_in_world(cutting.exit) && std::ranges::all_of(cutting.wall_tops, is_height_valid);
    const bool is_tower_valid =
        site.tower.size() <= kMostTower &&
        std::ranges::all_of(site.tower, [&](const world::Box& box) {
            return is_in_world(box.low) && box.size.x > 0 && box.size.y > 0 && box.size.z > 0 &&
                   box.size.x <= kWidest && box.size.y <= kWidest && box.size.z <= kWidest;
        });
    return is_envelope_valid && is_cutting_valid && is_tower_valid;
}

std::vector<world::Box> get_site_obstacles(const Site& site) {
    const world::Cell entrance = get_entrance(site);
    const std::int32_t half_width = kCuttingHalfWidth + kCuttingWall;
    std::vector<world::Box> obstacles = {
        {
            .low = {entrance.x - site.cutting.length, 0, entrance.z - half_width},
            .size = {site.cutting.length + kCuttingWall, 0, 2 * half_width},
        },
    };
    if (!site.tower.empty()) {
        obstacles.push_back(site.tower.front());
    }
    for (world::Box& obstacle : obstacles) {
        obstacle.low.y = 0;
        obstacle.size.y = 0;
    }
    return obstacles;
}

// North of the cutting, because the way out is to the south. The tower is
// further along.
world::Cell get_free_corner(const Site& site) {
    constexpr std::int32_t kBeside = 4;
    const world::Cell entrance = get_entrance(site);
    return {entrance.x - site.cutting.length, 0,
            entrance.z - kCuttingHalfWidth - kCuttingWall - kBeside};
}

world::Box get_site_area(const Site& site) {
    world::Box area = site.envelope;
    for (const world::Box& obstacle : get_site_obstacles(site)) {
        area = join(area, obstacle);
    }
    const world::Cell exit = site.cutting.exit;
    const world::Box exit_area = {
        .low = exit - world::Cell(kCuttingHalfWidth, 0, kCuttingHalfWidth),
        .size = {2 * kCuttingHalfWidth, 0, 2 * kCuttingHalfWidth},
    };
    area = join(area, exit_area);
    area.low.y = 0;
    area.size.y = 0;
    return area;
}

world::Cell get_site_room_size(const script::SharedScripts& scripts, std::string_view kind) {
    const world::Cell usual_size = dungeon::make_envelope(scripts, kind, {}).size;
    return {usual_size.x + kMaxCuttingLength, 0, usual_size.z};
}

std::optional<Site> make_site(const script::SharedScripts& scripts, const world::Land& land,
                              const Room& room, std::string_view kind) {
    if (land.map == nullptr) {
        return std::nullopt;
    }
    const auto align = [](std::int32_t at) { return world::divide_down(at, kAlign) * kAlign; };
    const world::Box usual_envelope = dungeon::make_envelope(scripts, kind, {});
    // The envelope is at the east end of the room. It is the cutting that must
    // be aligned, not the envelope.
    const std::int32_t cutting_offset =
        get_cell(dungeon::get_entrance(usual_envelope)).z - kCuttingHalfWidth;
    const world::Cell corner = {align(room.area.low.x + room.area.size.x - usual_envelope.size.x),
                                0, align(room.area.low.z + cutting_offset) - cutting_offset};
    const HeightRange envelope_ground = measure_surface(
        land, corner,
        corner + world::Cell(usual_envelope.size.x + kCuttingWall, 0, usual_envelope.size.z));
    Site site;
    site.kind = kind;
    site.envelope = {
        .low =
            {
                corner.x,
                get_cell_below(envelope_ground.low) - kCover - usual_envelope.size.y,
                corner.z,
            },
        .size = usual_envelope.size,
    };
    const world::Cell entrance = get_cell(dungeon::get_entrance(site.envelope));
    const std::int32_t north = entrance.z - kCuttingHalfWidth - kCuttingWall;
    const std::int32_t south = entrance.z + kCuttingHalfWidth + kCuttingWall;
    const auto cutting_size = find_cutting_size(entrance, [&](std::int32_t west) {
        return measure_surface(land, {west, 0, entrance.z - kCuttingHalfWidth},
                               {west + land.block_size, 0, entrance.z + kCuttingHalfWidth});
    });
    if (!cutting_size) {
        return std::nullopt;
    }
    const auto [length, ramp_top] = *cutting_size;
    const std::int32_t west = entrance.x - length;
    const HeightRange cutting_ground =
        measure_ground(land, {west, 0, north}, {entrance.x, 0, south}, dungeon::kCuttingStep);
    if (cutting_ground.high - cutting_ground.low > kMaxUnevenness ||
        has_wall(land, {west, 0, north}, {entrance.x + kCuttingWall, 0, south})) {
        return std::nullopt;
    }
    site.cutting.length = length;
    site.cutting.ramp_top = ramp_top;
    for (std::int32_t east = west; east < entrance.x; east += dungeon::kCuttingStep) {
        const HeightRange ground =
            measure_surface(land, {east, 0, north}, {east + dungeon::kCuttingStep, 0, south});
        const std::int32_t ramp = ramp_top - (((ramp_top - entrance.y) * (east - west)) / length);
        site.cutting.wall_tops.push_back(std::max(get_cell_above(ground.high), ramp) + kKerb);
    }
    const HeightRange back_ground =
        measure_surface(land, {entrance.x, 0, north}, {entrance.x + kCuttingWall, 0, south});
    site.cutting.back_top = get_cell_above(back_ground.high) + kKerb;
    const world::Cell exit = {west + kExitOffsetEast, 0, entrance.z + kExitOffsetSouth};
    const HeightRange exit_ground =
        measure_ground(land, exit - world::Cell(2, 0, 2), exit + world::Cell(2, 0, 2), 2);
    site.cutting.exit = {exit.x, get_cell_above(exit_ground.high), exit.z};
    const world::Cell approach = {west - kApproachDistance, 0, entrance.z};
    const float approach_height =
        static_cast<float>(get_ground_height(land, approach.x, approach.z)) /
        static_cast<float>(world::kStepsPerMetre);
    site.cutting.approach = add_offset(make_position(approach), {0.0F, approach_height, 0.0F});
    site.tower = make_tower(land, entrance, length);
    return site;
}

std::optional<std::vector<world::Position>>
find_way_to_site(const world::Land& land, world::Cell from, const Site& site,
                 const std::vector<world::Box>& obstacles) {
    std::vector<world::Box> blocked;
    blocked.reserve(obstacles.size() + 2);
    for (const world::Box& obstacle : obstacles) {
        blocked.push_back(add_margin(obstacle, kPathMargin));
    }
    for (const world::Box& obstacle : get_site_obstacles(site)) {
        blocked.push_back(add_margin(obstacle, kPathMargin));
    }
    const world::Cell approach = get_cell(site.cutting.approach);
    std::optional<std::vector<world::Position>> path =
        land::find_path(land, from, {approach.x, 0, approach.z}, blocked, kMaxDetour);
    if (!path) {
        return std::nullopt;
    }
    if (!path->empty()) {
        // The path ends at the corner of a block, which could be below a wall
        // from the cutting.
        const world::Vec3 last = get_offset(path->back(), site.cutting.approach);
        if (last.y > (land::kMaxSlope * std::hypot(last.x, last.z)) + land::kMaxStep) {
            return std::nullopt;
        }
    }
    path->push_back(site.cutting.approach);
    return path;
}

dungeon::GeneratedDungeon make_site_dungeon(const script::SharedScripts& scripts, const Site& site,
                                            std::uint64_t seed, std::uint32_t first_attempt) {
    dungeon::GeneratedDungeon result =
        generate_dungeon(scripts, site.kind, seed, site.envelope, site.cutting, first_attempt);
    for (const world::Box& box : site.tower) {
        result.level.pieces.push_back(make_grid_piece(world::Shape::Box, box));
    }
    return result;
}

world::Level make_site_exterior(const Site& site) {
    world::Level exterior = make_exterior(site.envelope, site.cutting);
    for (const world::Box& box : site.tower) {
        exterior.pieces.push_back(make_grid_piece(world::Shape::Box, box));
    }
    return exterior;
}

std::uint64_t make_site_seed(const Site& site) {
    const auto x = static_cast<std::uint32_t>(site.envelope.low.x);
    const auto z = static_cast<std::uint32_t>(site.envelope.low.z);
    return chance::scramble((std::uint64_t{x} << 32U) | z);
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

} // namespace places
