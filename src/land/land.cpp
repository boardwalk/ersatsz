#include "land/land.h"

#include "chance/chance.h"
#include "land/cut.h"
#include "world/pieces.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <optional>

namespace land {

namespace {

constexpr std::int32_t kWorldCells = world::kWorldSectors * world::kSectorCells;

// In cells from the land's centre.
struct Spot {
    std::int32_t east;
    std::int32_t south;
};

constexpr std::array kMounds = {
    Spot{.east = 60, .south = 0},
    Spot{.east = 300, .south = 80},
};
// In cells.
constexpr std::int32_t kMoundReach = 48;
constexpr std::array kArches = {
    Spot{.east = -50, .south = 0},
    Spot{.east = 0, .south = 48},
};
constexpr std::int64_t kMoundHeight = std::int64_t{10} * world::kStepsPerMetre;

// Below 65,536, and always the same for the same crossing.
std::int64_t get_lattice_value(std::uint32_t x, std::uint32_t z, std::uint32_t which) {
    const std::uint64_t crossing = (std::uint64_t{z} << 32U) | x;
    return static_cast<std::int64_t>(chance::scramble(which ^ chance::scramble(crossing)) &
                                     0xFFFFU);
}

// As a part of whole cubed.
std::int64_t ease_in_out(std::int64_t at, std::int64_t whole) {
    return at * at * ((3 * whole) - (2 * at));
}

constexpr std::int64_t get_power_of_two(unsigned bits) {
    return static_cast<std::int64_t>(std::uint64_t{1} << bits);
}

// A random height at each crossing of a lattice, smooth between them.
std::int64_t compute_rolling(std::int32_t x, std::int32_t z, unsigned bits, std::int64_t height,
                             std::uint32_t which) {
    // Counted from the far north-west, so that it wraps without a seam.
    const auto round = static_cast<std::uint32_t>(kWorldCells);
    const std::uint32_t east = static_cast<std::uint32_t>(x) & (round - 1U);
    const std::uint32_t south = static_cast<std::uint32_t>(z) & (round - 1U);
    const std::uint32_t crossings = round >> bits;
    const std::uint32_t within = (std::uint32_t{1} << bits) - 1U;
    const std::int64_t apart = get_power_of_two(bits);
    const std::uint32_t i = east >> bits;
    const std::uint32_t j = south >> bits;
    // As fine as the sums below have room for.
    constexpr unsigned kFine = 30;
    const std::int64_t whole = get_power_of_two(kFine);
    const auto share = [&](std::uint32_t at) {
        const std::int64_t cubed = ease_in_out(at, apart);
        return 3 * bits >= kFine ? cubed / get_power_of_two((3 * bits) - kFine)
                                 : cubed * get_power_of_two(kFine - (3 * bits));
    };
    const std::int64_t across = share(east & within);
    const std::int64_t down = share(south & within);
    const auto at = [&](std::uint32_t di, std::uint32_t dj) {
        return get_lattice_value((i + di) & (crossings - 1U), (j + dj) & (crossings - 1U), which) *
               get_power_of_two(kFine - 16U);
    };
    const std::int64_t north = at(0, 0) + (((at(1, 0) - at(0, 0)) * across) / whole);
    const std::int64_t further = at(0, 1) + (((at(1, 1) - at(0, 1)) * across) / whole);
    const std::int64_t value = north + (((further - north) * down) / whole);
    return (value * height) / whole;
}

std::int64_t get_shortest_distance(std::int32_t from, std::int32_t to) {
    const std::uint32_t round = kWorldCells;
    const std::uint32_t east =
        (static_cast<std::uint32_t>(to) - static_cast<std::uint32_t>(from) + (round / 2)) &
        (round - 1);
    return std::int64_t{east} - (round / 2);
}

std::int64_t compute_mounds(world::Cell center, std::int32_t x, std::int32_t z) {
    const std::int64_t reach = kMoundReach;
    const std::int64_t whole = reach * reach * reach;
    std::int64_t height = 0;
    for (const Spot& spot : kMounds) {
        const std::int64_t east = std::max<std::int64_t>(
            0, reach - std::abs(get_shortest_distance(center.x + spot.east, x)));
        const std::int64_t south = std::max<std::int64_t>(
            0, reach - std::abs(get_shortest_distance(center.z + spot.south, z)));
        height +=
            (kMoundHeight * ease_in_out(east, reach) * ease_in_out(south, reach)) / (whole * whole);
    }
    return height;
}

// `bits` is the lattice's spacing as a power of two of cells, `height` is in
// metres.
struct Swell {
    unsigned bits;
    std::int64_t height;
};
constexpr std::array kSwells = {
    Swell{.bits = 18, .height = 5000}, Swell{.bits = 15, .height = 3000},
    Swell{.bits = 13, .height = 1200}, Swell{.bits = 11, .height = 150},
    Swell{.bits = 8, .height = 14},    Swell{.bits = 6, .height = 4},
    Swell{.bits = 4, .height = 1},
};

// Lies on the lines between blocks of 4 m, so that any smaller block can leave
// it hollow.
world::Box get_cave(world::Cell center, Spot mound) {
    const std::int32_t mouth = center.x + mound.east - 44;
    const std::int32_t north = center.z + mound.south;
    const std::int32_t floor =
        world::divide_down(get_trial_height(center, mouth, north + 4, 1), world::kStepsPerCell);
    return {.low = {mouth, floor, north}, .size = {48, 6, 8}};
}

// Two pillars, and a span that rises to its middle.
void add_arch(std::vector<world::Piece>& pieces, world::Cell center, Spot arch) {
    const std::int32_t x = center.x + arch.east;
    const std::int32_t z = center.z + arch.south;
    const auto cell_at = [center](std::int32_t at_x, std::int32_t at_z) {
        return world::divide_down(get_trial_height(center, at_x, at_z, 1), world::kStepsPerCell);
    };
    const std::int32_t top = cell_at(x, z) + 10;
    for (const std::int32_t pillar : {x - 14, x + 10}) {
        const std::int32_t bottom = std::min(cell_at(pillar, z), cell_at(pillar + 4, z)) - 6;
        pieces.push_back(make_grid_piece(
            world::Shape::Box, {.low = {pillar, bottom, z - 2}, .size = {4, top - bottom, 4}}));
    }
    const auto span = [&](std::int32_t from, std::int32_t length, std::uint16_t west,
                          std::uint16_t east) {
        pieces.push_back(make_ground_piece({.low = {x + from, top, z - 2}, .size = {length, 3, 4}},
                                           {west, east, west, east}, world::Surface::Stone));
    };
    span(-16, 10, 64, 192);
    span(-6, 12, 192, 192);
    span(6, 10, 192, 64);
}

// Objects off the grid, turned any way, to look at, walk on and bump into.
void add_loose_objects(std::vector<world::Piece>& pieces, world::Cell center) {
    // Sinks the object into the ground by `sunk` metres.
    const auto on_ground = [center](float east, float south, float sunk) {
        const world::Cell cell(
            center.x + static_cast<std::int32_t>(std::floor(east * world::kCellsPerMetre)), 0,
            center.z + static_cast<std::int32_t>(std::floor(south * world::kCellsPerMetre)));
        const float ground = static_cast<float>(get_trial_height(center, cell.x, cell.z, 1)) /
                             static_cast<float>(world::kStepsPerMetre);
        return add_offset(make_position(cell), {0.3F, ground - sunk, 0.17F});
    };
    pieces.push_back({
        .shape = world::Shape::Box,
        .surface = world::Surface::Stone,
        .high_side = world::Side::East,
        .position = on_ground(-7.0F, -9.0F, 0.4F),
        .rotation = {.x = 0, .y = 1, .z = 0, .w = 3},
        .size = {5.0F, 1.2F, 2.5F},
        .corner_heights = {},
    });
    pieces.push_back({
        .shape = world::Shape::Box,
        .surface = world::Surface::Stone,
        .high_side = world::Side::East,
        .position = on_ground(1.0F, -8.0F, 0.9F),
        .rotation = {.x = 2, .y = 1, .z = 3, .w = 7},
        .size = {2.2F, 1.8F, 2.6F},
        .corner_heights = {},
    });
    pieces.push_back({
        .shape = world::Shape::Ramp,
        .surface = world::Surface::Gold,
        .high_side = world::Side::East,
        .position = on_ground(5.0F, -4.0F, 0.3F),
        .rotation = {.x = 0, .y = -2, .z = 0, .w = 5},
        .size = {4.0F, 1.6F, 2.0F},
        .corner_heights = {},
    });
}

// At least four steps: an area can lie a step off centre, and must still stop
// short of where the next one begins to change into its far form.
std::int32_t compute_first_reach(std::int32_t reach, std::int32_t block) {
    const std::int32_t step = kLevelStep * block;
    return std::max(4, (reach + step - 1) / step) * step;
}

world::Piece make_piece(const Column& column, const Layer& layer, std::int32_t bottom) {
    const std::int32_t start = std::max(layer.bottom, bottom);
    std::array<std::uint16_t, 4> tops{};
    std::int32_t highest = 1;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const std::int32_t above = layer.tops.at(corner) - (start * world::kStepsPerCell);
        tops.at(corner) = static_cast<std::uint16_t>(std::clamp(above, 0, 65535));
        highest = std::max(highest, above);
    }
    return make_ground_piece(
        {
            .low = {column.x, start, column.z},
            .size =
                {
                    column.size,
                    (highest + world::kStepsPerCell - 1) / world::kStepsPerCell,
                    column.size,
                },
        },
        tops, layer.surface);
}

Column make_map_column(std::int32_t x, std::int32_t z, std::int32_t block,
                       const std::array<MapLand::Ground, 4>& corners) {
    std::array<std::int32_t, 4> tops{};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        tops.at(corner) = std::max(corners.at(corner).top, 0);
    }
    Column column{.x = x, .z = z, .size = block, .layers = {}};
    column.layers.push_back({
        .bottom = kDeep,
        .tops = tops,
        .lid = Layer::kHigh,
        .surface = choose_surface(tops, block),
    });
    return column;
}

// In cells below the lowest place in a stretch of ground.
constexpr std::int32_t kGroundDepth = 8;

std::array<std::int32_t, 4> get_slope_tops(const LandSquare& square) {
    std::array<std::int32_t, 4> tops{};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        tops.at(corner) = std::max(square.corners.at(corner)->top, 0);
    }
    return tops;
}

// Builds the same triangles that src/view/map_mesh.cpp draws.
class FaceBuilder {
public:
    FaceBuilder(LandFaces& faces, const MapLand& map) : faces_(faces), map_(map) {}

    // `east` and `south` are the square's corner, in steps.
    void add_square(const LandSquare& square, std::int64_t east, std::int64_t south) {
        east_ = east;
        south_ = south;
        if (!should_cut(square, true)) {
            add_slope(square);
            return;
        }
        const CutSquare cut = cut_square(map_, square, true);
        for (const CutPart& part : cut.parts) {
            add_part(part);
        }
        for (const CutWall& wall : cut.walls) {
            add_wall(wall);
        }
    }

private:
    [[nodiscard]] world::Vec3 get_point(std::int64_t x, std::int64_t z, float height) const {
        const auto metres = static_cast<float>(world::kStepsPerMetre);
        return {
            static_cast<float>(east_ + x) / metres,
            (height - static_cast<float>(faces_.from.y * world::kStepsPerCell)) / metres,
            static_cast<float>(south_ + z) / metres,
        };
    }

    void add_triangle(world::Vec3 a, world::Vec3 b, world::Vec3 c) {
        if (a == b || b == c || c == a) {
            return;
        }
        faces_.triangles.push_back({a, b, c});
    }

    // The middle is on whichever diagonal makes a ridge.
    void add_slope(const LandSquare& square) {
        const std::array<std::int32_t, 4> tops = get_slope_tops(square);
        const std::int64_t far = std::int64_t{square.block_size} * world::kStepsPerCell;
        const std::array<world::Vec3, 4> corners = {
            get_point(0, 0, static_cast<float>(tops[0])),
            get_point(far, 0, static_cast<float>(tops[1])),
            get_point(0, far, static_cast<float>(tops[2])),
            get_point(far, far, static_cast<float>(tops[3])),
        };
        const bool ridge_nw_se = tops[0] + tops[3] >= tops[1] + tops[2];
        const world::Vec3 middle = get_point(
            far / 2, far / 2,
            static_cast<float>(ridge_nw_se ? tops[0] + tops[3] : tops[1] + tops[2]) * 0.5F);
        add_triangle(corners[0], middle, corners[1]);
        add_triangle(corners[1], middle, corners[3]);
        add_triangle(corners[3], middle, corners[2]);
        add_triangle(corners[2], middle, corners[0]);
    }

    void add_part(const CutPart& part) {
        for (std::size_t next = 2; next < part.nodes.size(); ++next) {
            const std::array<const CutNode*, 3> nodes = {
                &part.nodes.front(),
                &part.nodes[next - 1],
                &part.nodes[next],
            };
            const auto at = [&](std::size_t which, std::int32_t height) {
                return get_point(nodes.at(which)->x, nodes.at(which)->z,
                                 static_cast<float>(height));
            };
            add_triangle(at(0, nodes[0]->top), at(1, nodes[1]->top), at(2, nodes[2]->top));
            if (part.has_hollow) {
                add_triangle(at(0, nodes[0]->floor), at(1, nodes[1]->floor),
                             at(2, nodes[2]->floor));
                // The roof is seen from below.
                add_triangle(at(0, nodes[0]->roof), at(2, nodes[2]->roof), at(1, nodes[1]->roof));
            }
        }
    }

    // If the wall is split at an end, its triangles fan out from there.
    void add_wall(const CutWall& wall) {
        const auto at = [&](std::size_t end, std::int32_t height) {
            return get_point(wall.x.at(end), wall.z.at(end), static_cast<float>(height));
        };
        std::vector<world::Vec3> corners = {at(0, wall.low[0]), at(1, wall.low[1])};
        std::size_t from = 0;
        if (wall.split[1] != wall.low[1]) {
            from = corners.size();
            corners.push_back(at(1, wall.split[1]));
        }
        corners.push_back(at(1, wall.high[1]));
        corners.push_back(at(0, wall.high[0]));
        if (wall.split[0] != wall.low[0]) {
            from = corners.size();
            corners.push_back(at(0, wall.split[0]));
        }
        const auto along_x = static_cast<float>(wall.x[1] - wall.x[0]);
        const auto along_z = static_cast<float>(wall.z[1] - wall.z[0]);
        // As built it faces right of the line from its first end to its
        // second.
        if ((-along_z * wall.out_x) + (along_x * wall.out_z) < 0.0F) {
            std::ranges::reverse(corners);
            from = corners.size() - 1 - from;
        }
        for (std::size_t next = 1; next + 1 < corners.size(); ++next) {
            add_triangle(corners[from], corners[(from + next) % corners.size()],
                         corners[(from + next + 1) % corners.size()]);
        }
    }

    LandFaces& faces_;
    const MapLand& map_;
    std::int64_t east_ = 0;
    std::int64_t south_ = 0;
};

// A place on a square of a map's land, in steps from the square's north-west
// corner.
struct SquarePoint {
    LandSquares squares;
    LandSquare square;
    bool is_cut = false;
    float x = 0.0F;
    float z = 0.0F;

    SquarePoint(const MapLand& map, world::Cell corner, std::int32_t block, bool hollows,
                world::Vec3 within)
        : squares(map, corner.x, corner.z, 1, 1, block), square(squares.make_square(0, 0, hollows)),
          is_cut(should_cut(square, hollows)),
          x(within.x * static_cast<float>(world::kStepsPerMetre)),
          z(within.z * static_cast<float>(world::kStepsPerMetre)) {}

    [[nodiscard]] float get_slope_height() const {
        const std::array<std::int32_t, 4> steps = get_slope_tops(square);
        std::array<float, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = static_cast<float>(steps.at(corner));
        }
        const auto across = static_cast<float>(square.block_size * world::kStepsPerCell);
        return world::interpolate_top(tops, x / across, z / across);
    }
};

// `within` is measured from the corner of the square, at sea level.
bool is_in_map_ground(const world::Land& land, world::Cell corner, std::int32_t block, bool hollows,
                      world::Vec3 within) {
    const SquarePoint point(*land.map, corner, block, hollows, within);
    const float height = within.y * static_cast<float>(world::kStepsPerMetre);
    if (!point.is_cut) {
        return height < point.get_slope_height();
    }
    const CutSquare cut = cut_square(*land.map, point.square, hollows);
    return std::ranges::any_of(cut.parts, [&](const CutPart& part) {
        const std::optional<CutHeights> heights = find_heights(part, point.x, point.z);
        if (!heights) {
            return false;
        }
        return part.has_hollow
                   ? height < heights->floor || (height >= heights->roof && height < heights->top)
                   : height < heights->top;
    });
}

} // namespace

std::int32_t get_height(const world::Land& land, std::int32_t x, std::int32_t z,
                        std::int32_t block) {
    return land.map != nullptr ? land.map->get_height(x, z, block)
                               : get_trial_height(land.center, x, z, block);
}

Column make_column(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t block) {
    if (land.map == nullptr) {
        return make_trial_column(land.center, x, z, block);
    }
    return make_map_column(x, z, block,
                           {
                               land.map->get_ground(x, z, block),
                               land.map->get_ground(x + block, z, block),
                               land.map->get_ground(x, z + block, block),
                               land.map->get_ground(x + block, z + block, block),
                           });
}

LandSheet make_sheet(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t across_x,
                     std::int32_t across_z, std::int32_t block, bool hollows) {
    const std::int32_t columns_x = across_x / block;
    const std::int32_t columns_z = across_z / block;
    const std::size_t corners =
        static_cast<std::size_t>(columns_x + 1) * static_cast<std::size_t>(columns_z + 1);
    const auto corner = [columns_z](std::int32_t i, std::int32_t j) {
        return (static_cast<std::size_t>(i) * static_cast<std::size_t>(columns_z + 1)) +
               static_cast<std::size_t>(j);
    };
    LandSheet sheet;
    sheet.tops.resize(corners);
    sheet.columns.reserve(static_cast<std::size_t>(columns_x) *
                          static_cast<std::size_t>(columns_z));
    if (land.map == nullptr) {
        for (std::int32_t i = 0; i <= columns_x; ++i) {
            for (std::int32_t j = 0; j <= columns_z; ++j) {
                sheet.tops[corner(i, j)] =
                    get_trial_height(land.center, x + (i * block), z + (j * block), block);
            }
        }
        for (std::int32_t i = 0; i < columns_x; ++i) {
            for (std::int32_t j = 0; j < columns_z; ++j) {
                sheet.columns.push_back(make_trial_column(land.center, x + (i * block),
                                                          z + (j * block), block, hollows));
            }
        }
        return sheet;
    }
    sheet = make_corner_sheet(*land.map, x, z, across_x, across_z, block);
    const std::vector<MapLand::Ground>& grounds = sheet.grounds;
    sheet.columns.reserve(static_cast<std::size_t>(columns_x) *
                          static_cast<std::size_t>(columns_z));
    for (std::int32_t i = 0; i < columns_x; ++i) {
        for (std::int32_t j = 0; j < columns_z; ++j) {
            sheet.columns.push_back(make_map_column(x + (i * block), z + (j * block), block,
                                                    {
                                                        grounds[corner(i, j)],
                                                        grounds[corner(i + 1, j)],
                                                        grounds[corner(i, j + 1)],
                                                        grounds[corner(i + 1, j + 1)],
                                                    }));
        }
    }
    return sheet;
}

LandSheet make_corner_sheet(const MapLand& map, std::int32_t x, std::int32_t z,
                            std::int32_t across_x, std::int32_t across_z, std::int32_t block) {
    const std::int32_t columns_x = across_x / block;
    const std::int32_t columns_z = across_z / block;
    LandSheet sheet;
    sheet.tops.reserve(static_cast<std::size_t>(columns_x + 1) *
                       static_cast<std::size_t>(columns_z + 1));
    sheet.grounds.reserve(sheet.tops.capacity());
    for (std::int32_t i = 0; i <= columns_x; ++i) {
        for (std::int32_t j = 0; j <= columns_z; ++j) {
            sheet.grounds.push_back(map.get_ground(x + (i * block), z + (j * block), block));
            sheet.tops.push_back(std::max(sheet.grounds.back().top, 0));
        }
    }
    return sheet;
}

std::vector<Column> make_columns(const world::Land& land, std::int32_t x, std::int32_t z,
                                 std::int32_t across_x, std::int32_t across_z, std::int32_t block) {
    return make_sheet(land, x, z, across_x, across_z, block, true).columns;
}

std::int32_t get_trial_height(world::Cell center, std::int32_t x, std::int32_t z,
                              std::int32_t block) {
    std::int64_t steps = std::int64_t{center.y} * world::kStepsPerCell;
    std::uint32_t which = 1;
    for (const Swell& swell : kSwells) {
        const std::int64_t height = swell.height * world::kStepsPerMetre;
        steps += get_power_of_two(swell.bits) >= 2 * std::int64_t{block}
                     ? compute_rolling(x, z, swell.bits, height, which)
                     : height / 2;
        which += 1;
    }
    if (kMoundReach >= 2 * block) {
        steps += compute_mounds(center, x, z);
    }
    return static_cast<std::int32_t>(steps);
}

Column make_trial_column(world::Cell center, std::int32_t x, std::int32_t z, std::int32_t block,
                         bool hollows) {
    Column column{.x = x, .z = z, .size = block, .layers = {}};
    const std::array<std::int32_t, 4> ground = {
        get_trial_height(center, x, z, block),
        get_trial_height(center, x + block, z, block),
        get_trial_height(center, x, z + block, block),
        get_trial_height(center, x + block, z + block, block),
    };
    world::Box cave;
    bool is_in_cave = false;
    for (const Spot& mound : kMounds) {
        const world::Box box = get_cave(center, mound);
        if (hollows && block <= 8 && x >= box.low.x && x + block <= box.low.x + box.size.x &&
            z >= box.low.z && z + block <= box.low.z + box.size.z) {
            cave = box;
            is_in_cave = true;
        }
    }
    if (!is_in_cave) {
        column.layers.push_back({
            .bottom = kDeep,
            .tops = ground,
            .lid = Layer::kHigh,
            .surface = world::Surface::Grass,
        });
        return column;
    }
    const std::int32_t floor = cave.low.y * world::kStepsPerCell;
    const std::int32_t roof = (cave.low.y + cave.size.y) * world::kStepsPerCell;
    Layer under{.bottom = kDeep, .tops = ground, .lid = floor, .surface = world::Surface::Stone};
    Layer over{
        .bottom = cave.low.y + cave.size.y,
        .tops = ground,
        .lid = Layer::kHigh,
        .surface = world::Surface::Grass,
    };
    for (std::size_t corner = 0; corner < 4; ++corner) {
        under.tops.at(corner) = std::min(ground.at(corner), floor);
        over.tops.at(corner) = std::max(ground.at(corner), roof);
    }
    column.layers.push_back(under);
    // There is a roof only where the ground is above the cave.
    if (*std::ranges::max_element(ground) > roof) {
        column.layers.push_back(over);
    }
    return column;
}

LandLevel get_level_area(const world::Land& land, std::int32_t level, world::Cell center) {
    const auto scale = static_cast<std::int32_t>(get_power_of_two(static_cast<unsigned>(level)));
    const std::int32_t block = land.block_size * scale;
    const std::int32_t reach = land.reach * scale;
    const bool is_alone = land.levels == 1;
    const auto snap = [block, is_alone](std::int32_t cell) {
        return is_alone ? cell : world::divide_down(cell, kLevelStep * block) * kLevelStep * block;
    };
    const world::Cell middle = is_alone ? land.center : center;
    return {
        .x = snap(middle.x) - reach,
        .z = snap(middle.z) - reach,
        .block_count = (2 * reach) / block,
        .block_size = block,
    };
}

bool is_in_hole(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t across) {
    return std::ranges::any_of(land.holes, [&](const world::Area& hole) {
        return x >= hole.low.x && z >= hole.low.z && x + across <= hole.low.x + hole.size.x &&
               z + across <= hole.low.z + hole.size.z;
    });
}

LandFaces make_ground_faces(const world::Land& land, std::int32_t x, std::int32_t z,
                            std::int32_t across_x, std::int32_t across_z) {
    LandFaces faces{.from = {x, 0, z}, .triangles = {}};
    if (land.map == nullptr) {
        return faces;
    }
    const std::int32_t columns_x = across_x / land.block_size;
    const std::int32_t columns_z = across_z / land.block_size;
    const LandSquares squares(*land.map, x, z, columns_x, columns_z, land.block_size);
    std::int32_t lowest = std::max(squares.get_ground(0, 0).top, 0);
    for (std::int32_t i = 0; i <= columns_x; ++i) {
        for (std::int32_t j = 0; j <= columns_z; ++j) {
            lowest = std::min(lowest, std::max(squares.get_ground(i, j).top, 0));
        }
    }
    faces.from.y = world::divide_down(lowest, world::kStepsPerCell) - kGroundDepth;
    FaceBuilder builder(faces, *land.map);
    const std::int64_t across = std::int64_t{land.block_size} * world::kStepsPerCell;
    for (std::int32_t i = 0; i < columns_x; ++i) {
        for (std::int32_t j = 0; j < columns_z; ++j) {
            if (!is_in_hole(land, x + (i * land.block_size), z + (j * land.block_size),
                            land.block_size)) {
                builder.add_square(squares.make_square(i, j, true), i * across, j * across);
            }
        }
    }
    return faces;
}

std::vector<world::Piece> make_ground_pieces(const world::Land& land, std::int32_t x,
                                             std::int32_t z, std::int32_t across_x,
                                             std::int32_t across_z) {
    if (land.map != nullptr) {
        return {};
    }
    const std::vector<Column> columns =
        make_columns(land, x, z, across_x, across_z, land.block_size);
    std::int32_t lowest = columns.front().layers.front().tops.front();
    for (const Column& column : columns) {
        lowest = std::min(lowest, *std::ranges::min_element(column.layers.front().tops));
    }
    const std::int32_t bottom = world::divide_down(lowest, world::kStepsPerCell) - kGroundDepth;
    std::vector<world::Piece> pieces;
    for (const Column& column : columns) {
        for (const Layer& layer : column.layers) {
            pieces.push_back(make_piece(column, layer, bottom));
        }
    }
    return pieces;
}

world::Level make_trial_level(world::Cell center, std::int32_t reach, std::int32_t block,
                              std::int32_t levels) {
    world::Level land;
    const bool is_alone = std::clamp(levels, 1, kMaxLandLevels) == 1;
    land.land = world::Land{
        .center = center,
        .map = nullptr,
        .reach = is_alone ? reach : compute_first_reach(reach, block),
        .block_size = block,
        .levels = std::clamp(levels, 1, kMaxLandLevels),
        .holes = {},
    };
    // Two thousand kilometres: further than anything is seen from.
    constexpr std::int32_t kFar = 4'194'304;
    if (is_alone) {
        land.pieces = make_ground_pieces(*land.land, center.x - reach, center.z - reach, 2 * reach,
                                         2 * reach);
        land.land->ground_piece_count = land.pieces.size();
        land.land->bottom = get_cell(land.pieces.front().position).y;
        land.sky.boxes.push_back(world::get_air_above({
            .low = {center.x - reach, land.land->bottom, center.z - reach},
            .size = {2 * reach, 0, 2 * reach},
        }));
    } else {
        land.sky.boxes.push_back({
            .low = {center.x - kFar, center.y - kFar, center.z - kFar},
            .size = {2 * kFar, 2 * kFar, 2 * kFar},
        });
        land.sky.is_everywhere = true;
    }

    const auto is_on_land = [&](std::int32_t x, std::int32_t z) {
        return !is_alone ||
               (std::abs(x - center.x) < reach - 16 && std::abs(z - center.z) < reach - 16);
    };
    for (const Spot& mound : kMounds) {
        const world::Box cave = get_cave(center, mound);
        if (is_on_land(cave.low.x, cave.low.z) &&
            is_on_land(cave.low.x + cave.size.x, cave.low.z)) {
            land.spaces.push_back({.boxes = {cave}});
        }
    }
    for (const Spot& arch : kArches) {
        if (is_on_land(center.x + arch.east, center.z + arch.south)) {
            add_arch(land.pieces, center, arch);
        }
    }
    if (!is_alone) {
        add_loose_objects(land.pieces, center);
    }
    land.start = world::make_position(
        {center.x,
         world::divide_down(get_trial_height(center, center.x, center.z, 1), world::kStepsPerCell) +
             1,
         center.z});
    return land;
}

world::Level make_map_level(std::shared_ptr<const MapLand> map, world::Cell start,
                            std::int32_t reach, std::int32_t block, std::int32_t levels) {
    world::Level land;
    land.land = world::Land{
        .center = {start.x, 0, start.z},
        .map = std::move(map),
        .reach = compute_first_reach(reach, block),
        .block_size = block,
        .levels = std::clamp(levels, 2, kMaxLandLevels),
        .holes = {},
    };
    constexpr std::int32_t kFar = 4'194'304;
    land.sky.boxes.push_back({
        .low = {start.x - kFar, -kFar, start.z - kFar},
        .size = {2 * kFar, 2 * kFar, 2 * kFar},
    });
    land.sky.is_everywhere = true;
    const std::int32_t ground =
        get_ground_height(*land.land, world::make_position({start.x, 0, start.z}));
    land.start = world::make_position(
        {start.x, world::divide_down(ground, world::kStepsPerCell) + 1, start.z});
    return land;
}

bool is_in_ground(const world::Land& land, world::Cell center, const world::Position& point) {
    const world::Cell cell = get_cell(point);
    // An island has a bottom.
    if (land.levels == 1 && cell.y < land.bottom) {
        return false;
    }
    // The finest size that reaches here. At its very edge the drawn ground
    // takes the next size's heights, which this leaves out.
    std::int32_t block = 0;
    bool is_nearest = false;
    for (std::int32_t level = 0; level < land.levels && block == 0; ++level) {
        const LandLevel area = get_level_area(land, level, center);
        const std::int32_t across = area.block_count * area.block_size;
        if (cell.x >= area.x && cell.x < area.x + across && cell.z >= area.z &&
            cell.z < area.z + across) {
            block = area.block_size;
            is_nearest = level == 0;
        }
    }
    if (block == 0) {
        return false;
    }
    const world::Cell corner(world::divide_down(cell.x, block) * block, 0,
                             world::divide_down(cell.z, block) * block);
    if (is_in_hole(land, corner.x, corner.z, block)) {
        return false;
    }
    const world::Vec3 within = get_offset(make_position(corner), point);
    if (land.map != nullptr) {
        // Hollows are drawn only in the nearest blocks.
        return is_in_map_ground(land, corner, block, is_nearest, within);
    }
    const Column column = make_column(land, corner.x, corner.z, block);
    const float across = static_cast<float>(block) * world::kCellSize;
    return std::ranges::any_of(column.layers, [&](const Layer& layer) {
        if (layer.bottom != kDeep &&
            within.y < static_cast<float>(layer.bottom) * world::kCellSize) {
            return false;
        }
        std::array<float, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = static_cast<float>(layer.tops.at(corner)) /
                              static_cast<float>(world::kStepsPerMetre);
        }
        return within.y < world::interpolate_top(tops, within.x / across, within.z / across);
    });
}

std::int32_t get_ground_height(const world::Land& land, const world::Position& point) {
    const world::Cell cell = get_cell(point);
    const std::int32_t block = land.block_size;
    const world::Cell corner(world::divide_down(cell.x, block) * block, 0,
                             world::divide_down(cell.z, block) * block);
    const world::Vec3 within = get_offset(make_position(corner), point);
    if (land.map == nullptr) {
        const Column column = make_column(land, corner.x, corner.z, block);
        std::array<float, 4> tops{};
        for (std::size_t corner_index = 0; corner_index < 4; ++corner_index) {
            tops.at(corner_index) = static_cast<float>(column.layers.back().tops.at(corner_index));
        }
        const float across = static_cast<float>(block) * world::kCellSize;
        return static_cast<std::int32_t>(
            std::ceil(world::interpolate_top(tops, within.x / across, within.z / across)));
    }
    // At a corner one height is enough, instead of the sixteen of a square.
    if (within.x == 0.0F && within.z == 0.0F) {
        return std::max(land.map->get_height(corner.x, corner.z, block), 0);
    }
    const SquarePoint square_point(*land.map, corner, block, true, within);
    float top = square_point.get_slope_height();
    if (square_point.is_cut) {
        bool is_found = false;
        for (const CutPart& part : cut_square(*land.map, square_point.square, true).parts) {
            const std::optional<CutHeights> heights =
                find_heights(part, square_point.x, square_point.z);
            if (heights && (!is_found || heights->top > top)) {
                top = heights->top;
                is_found = true;
            }
        }
    }
    return static_cast<std::int32_t>(std::ceil(top));
}

} // namespace land
