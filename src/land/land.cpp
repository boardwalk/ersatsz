#include "land/land.h"

#include "land/cut.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace land {

namespace {

// At least four steps: an area can lie a step off centre, and must still stop
// short of where the next one begins to change into its far form.
std::int32_t compute_first_reach(std::int32_t reach, std::int32_t block) {
    const std::int32_t step = kLevelStep * block;
    return std::max(4, (reach + step - 1) / step) * step;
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

// Builds the same triangles that src/view/land_mesh.cpp draws.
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

    void add_wall(const CutWall& wall) {
        const WallOutline outline = make_wall_outline(wall);
        std::vector<world::Vec3> corners;
        corners.reserve(outline.corners.size());
        for (const WallCorner& corner : outline.corners) {
            corners.push_back(get_point(wall.x.at(corner.end), wall.z.at(corner.end),
                                        static_cast<float>(corner.height)));
        }
        const std::size_t from = outline.from;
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

LandLevel get_level_area(const world::Land& land, std::int32_t level, world::Cell center) {
    const auto scale = static_cast<std::int32_t>(1U << static_cast<unsigned>(level));
    const std::int32_t block = land.block_size * scale;
    const std::int32_t reach = land.reach * scale;
    const auto snap = [block](std::int32_t cell) {
        return world::divide_down(cell, kLevelStep * block) * kLevelStep * block;
    };
    return {
        .x = snap(center.x) - reach,
        .z = snap(center.z) - reach,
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
    // Hollows are drawn only in the nearest blocks.
    return is_in_map_ground(land, corner, block, is_nearest, within);
}

std::int32_t get_ground_height(const world::Land& land, const world::Position& point) {
    const world::Cell cell = get_cell(point);
    const std::int32_t block = land.block_size;
    const world::Cell corner(world::divide_down(cell.x, block) * block, 0,
                             world::divide_down(cell.z, block) * block);
    const world::Vec3 within = get_offset(make_position(corner), point);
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
