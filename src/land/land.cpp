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

// Somewhere in the land, from its centre: cells east and cells south.
struct Spot {
    std::int32_t east;
    std::int32_t south;
};

// The mounds: where their middles are, how far each reaches and how high it
// is, in cells and steps. The second is in the next sector east and south.
constexpr std::array kMounds = {
    Spot{.east = 60, .south = 0},
    Spot{.east = 300, .south = 80},
};
constexpr std::int32_t kMoundReach = 48;
// The arches: the first near the first mound, the second on the line between
// two sectors, a little south of the centre.
constexpr std::array kArches = {
    Spot{.east = -50, .south = 0},
    Spot{.east = 0, .south = 48},
};
constexpr std::int64_t kMoundHeight = std::int64_t{10} * world::kStepsPerMetre;

// A number that looks random for each crossing of a lattice, and is the same
// every time: at least 0 and less than 65,536.
std::int64_t scrambled(std::uint32_t x, std::uint32_t z, std::uint32_t which) {
    return chance::scrambled32(x, z, which) & 0xFFFFU;
}

// How far a change has got when it is `at` of `whole` of the way through,
// starting and ending gently: as a part of whole * whole * whole.
std::int64_t eased(std::int64_t at, std::int64_t whole) {
    return at * at * ((3 * whole) - (2 * at));
}

// Two to the power of `bits`.
constexpr std::int64_t two_to(unsigned bits) {
    return static_cast<std::int64_t>(std::uint64_t{1} << bits);
}

// Ground that rolls: a random height at every crossing of a lattice
// `two_to(bits)` cells apart, and smoothly between them. From nothing up to
// `height` steps.
std::int64_t rolling(std::int32_t x, std::int32_t z, unsigned bits, std::int64_t height,
                     std::uint32_t which) {
    // Counted from the furthest west and north, so that it goes round the
    // world without a seam.
    const auto round = static_cast<std::uint32_t>(kWorldCells);
    const std::uint32_t east = static_cast<std::uint32_t>(x) & (round - 1U);
    const std::uint32_t south = static_cast<std::uint32_t>(z) & (round - 1U);
    const std::uint32_t crossings = round >> bits;
    const std::uint32_t within = (std::uint32_t{1} << bits) - 1U;
    const std::int64_t apart = two_to(bits);
    const std::uint32_t i = east >> bits;
    const std::uint32_t j = south >> bits;
    // Everything from here on is in parts of this, which is as fine as the
    // sums below have room for.
    constexpr unsigned kFine = 30;
    const std::int64_t whole = two_to(kFine);
    const auto share = [&](std::uint32_t at) {
        const std::int64_t cubed = eased(at, apart);
        return 3 * bits >= kFine ? cubed / two_to((3 * bits) - kFine)
                                 : cubed * two_to(kFine - (3 * bits));
    };
    const std::int64_t across = share(east & within);
    const std::int64_t down = share(south & within);
    const auto at = [&](std::uint32_t di, std::uint32_t dj) {
        return scrambled((i + di) & (crossings - 1U), (j + dj) & (crossings - 1U), which) *
               two_to(kFine - 16U);
    };
    const std::int64_t north = at(0, 0) + (((at(1, 0) - at(0, 0)) * across) / whole);
    const std::int64_t further = at(0, 1) + (((at(1, 1) - at(0, 1)) * across) / whole);
    const std::int64_t value = north + (((further - north) * down) / whole);
    return (value * height) / whole;
}

// How many cells it is from one place to another along one axis, the short
// way round the world.
std::int64_t short_way(std::int32_t from, std::int32_t to) {
    const std::uint32_t round = kWorldCells;
    const std::uint32_t east =
        (static_cast<std::uint32_t>(to) - static_cast<std::uint32_t>(from) + (round / 2)) &
        (round - 1);
    return std::int64_t{east} - (round / 2);
}

// The mounds, on top of the rolling ground.
std::int64_t mounds(world::Cell centre, std::int32_t x, std::int32_t z) {
    const std::int64_t reach = kMoundReach;
    const std::int64_t whole = reach * reach * reach;
    std::int64_t height = 0;
    for (const Spot& spot : kMounds) {
        const std::int64_t east =
            std::max<std::int64_t>(0, reach - std::abs(short_way(centre.x + spot.east, x)));
        const std::int64_t south =
            std::max<std::int64_t>(0, reach - std::abs(short_way(centre.z + spot.south, z)));
        height += (kMoundHeight * eased(east, reach) * eased(south, reach)) / (whole * whole);
    }
    return height;
}

// The rise and fall of the land, biggest first: how far apart the crossings
// of its lattice are, as a power of two of cells, and how high it goes, in
// metres. Highlands 128 km across and mountains 16 km across, down to bumps
// 8 m across.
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

// The cave of a mound: a passage into it from its western foot, level with
// the ground there, 4 m wide and 3 m high. It lies along the lines that
// blocks of 4 m meet on, so that blocks of any size that goes into 4 m can
// leave it hollow.
world::Box cave_of(world::Cell centre, Spot mound) {
    const std::int32_t mouth = centre.x + mound.east - 44;
    const std::int32_t north = centre.z + mound.south;
    const std::int32_t floor =
        world::divide_down(land_height(centre, mouth, north + 4, 1), world::kStepsPerCell);
    return {.low = {mouth, floor, north}, .size = {48, 6, 8}};
}

// An arch: two pillars and a span across them that rises to its middle.
// Placed pieces, standing in the ground.
void add_arch(std::vector<world::Piece>& pieces, world::Cell centre, Spot arch) {
    const std::int32_t x = centre.x + arch.east;
    const std::int32_t z = centre.z + arch.south;
    const auto cell_at = [centre](std::int32_t at_x, std::int32_t at_z) {
        return world::divide_down(land_height(centre, at_x, at_z, 1), world::kStepsPerCell);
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

// Things that are on no grid: a slab, a boulder and a ramp, each put where
// it happens to be and turned as it happens to lie, a little way north of
// the centre. They are here to be looked at, walked on and bumped into.
void add_loose(std::vector<world::Piece>& pieces, world::Cell centre) {
    // On the ground at a place so far east and south of the centre, sunk
    // into it by `sunk` metres.
    const auto on_ground = [centre](float east, float south, float sunk) {
        const world::Cell cell(
            centre.x + static_cast<std::int32_t>(std::floor(east * world::kCellsPerMetre)), 0,
            centre.z + static_cast<std::int32_t>(std::floor(south * world::kCellsPerMetre)));
        const float ground = static_cast<float>(land_height(centre, cell.x, cell.z, 1)) /
                             static_cast<float>(world::kStepsPerMetre);
        return add_offset(make_position(cell), {0.3F, ground - sunk, 0.17F});
    };
    // A slab turned a little under 37 degrees about the upright.
    pieces.push_back({
        .shape = world::Shape::Box,
        .surface = world::Surface::Stone,
        .high_side = world::Side::East,
        .position = on_ground(-7.0F, -9.0F, 0.4F),
        .rotation = {.x = 0, .y = 1, .z = 0, .w = 3},
        .size = {5.0F, 1.2F, 2.5F},
        .corner_heights = {},
    });
    // A boulder tipped over on to one corner.
    pieces.push_back({
        .shape = world::Shape::Box,
        .surface = world::Surface::Stone,
        .high_side = world::Side::East,
        .position = on_ground(1.0F, -8.0F, 0.9F),
        .rotation = {.x = 2, .y = 1, .z = 3, .w = 7},
        .size = {2.2F, 1.8F, 2.6F},
        .corner_heights = {},
    });
    // A ramp turned the other way about the upright, up to a little over a
    // metre.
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

// How far the first size of block of a land that is drawn in several has to
// reach, in cells, to reach at least `reach`: a whole number of steps, and
// no fewer than four. Each size's square is put a step at a time, so it can
// lie up to a step off what it is drawn round, and reach that much further
// one way: with four steps or more, that is still short of where the next
// size begins to turn into its far form, which it must have done by the
// time this size ends. See kLandTile.
std::int32_t whole_steps(std::int32_t reach, std::int32_t block) {
    const std::int32_t step = kLevelStep * block;
    return std::max(4, (reach + step - 1) / step) * step;
}

// A piece for a layer of a column, from `bottom`, in cells, if the layer
// goes deeper than that.
world::Piece piece_of(const Column& column, const Layer& layer, std::int32_t bottom) {
    const std::int32_t from = std::max(layer.bottom, bottom);
    std::array<std::uint16_t, 4> tops{};
    std::int32_t highest = 1;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const std::int32_t above = layer.tops.at(corner) - (from * world::kStepsPerCell);
        tops.at(corner) = static_cast<std::uint16_t>(std::clamp(above, 0, 65535));
        highest = std::max(highest, above);
    }
    return make_ground_piece(
        {
            .low = {column.x, from, column.z},
            .size =
                {
                    column.across,
                    (highest + world::kStepsPerCell - 1) / world::kStepsPerCell,
                    column.across,
                },
        },
        tops, layer.surface);
}

// The column of a map's land on a square, from the ground at each corner:
// one slope, whatever walls cross the square.
Column mapped_column(std::int32_t x, std::int32_t z, std::int32_t block,
                     const std::array<MapLand::Ground, 4>& corners) {
    std::array<std::int32_t, 4> tops{};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        // The sea is level, and the land comes down to it.
        tops.at(corner) = std::max(corners.at(corner).top, 0);
    }
    Column column{.x = x, .z = z, .across = block, .layers = {}};
    column.layers.push_back({
        .bottom = kDeep,
        .tops = tops,
        .lid = Layer::kHigh,
        .surface = ground_surface(tops, block),
    });
    return column;
}

// How far below the lowest place in it a stretch of ground goes, in cells:
// four metres.
constexpr std::int32_t kGroundDeep = 8;

// How high a square of ground that is all one slope is at its corners, in
// steps above the sea.
std::array<std::int32_t, 4> slope_tops(const LandSquare& square) {
    std::array<std::int32_t, 4> tops{};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        tops.at(corner) = std::max(square.corners.at(corner)->top, 0);
    }
    return tops;
}

// Puts together the surface of a stretch of a map's ground, a square at a
// time: the same triangles that are drawn of it, see client/map_mesh.cpp.
class Facer {
public:
    Facer(LandFaces& faces, const MapLand& map) : faces_(faces), map_(map) {}

    // A square whose north-west corner is so many steps east and south of
    // where the faces are measured from.
    void add(const LandSquare& square, std::int64_t east, std::int64_t south) {
        east_ = east;
        south_ = south;
        if (!may_be_cut(square, true)) {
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
    // A place on the square: steps east and south of its corner, and so
    // many steps above the sea.
    [[nodiscard]] world::Vec3 point(std::int64_t x, std::int64_t z, float height) const {
        const auto metres = static_cast<float>(world::kStepsPerMetre);
        return {
            static_cast<float>(east_ + x) / metres,
            (height - static_cast<float>(faces_.from.y * world::kStepsPerCell)) / metres,
            static_cast<float>(south_ + z) / metres,
        };
    }

    // A triangle, unless it covers nothing.
    void add_triangle(world::Vec3 a, world::Vec3 b, world::Vec3 c) {
        if (a == b || b == c || c == a) {
            return;
        }
        faces_.triangles.push_back({a, b, c});
    }

    // A square that is all one slope: four triangles round its middle, which
    // is as high as the diagonal that makes a ridge of it is there.
    void add_slope(const LandSquare& square) {
        const std::array<std::int32_t, 4> tops = slope_tops(square);
        const std::int64_t far = std::int64_t{square.block} * world::kStepsPerCell;
        const std::array<world::Vec3, 4> corners = {
            point(0, 0, static_cast<float>(tops[0])),
            point(far, 0, static_cast<float>(tops[1])),
            point(0, far, static_cast<float>(tops[2])),
            point(far, far, static_cast<float>(tops[3])),
        };
        const bool ridge_nw_se = tops[0] + tops[3] >= tops[1] + tops[2];
        const world::Vec3 middle =
            point(far / 2, far / 2,
                  static_cast<float>(ridge_nw_se ? tops[0] + tops[3] : tops[1] + tops[2]) * 0.5F);
        // Counter-clockwise seen from above, with south down the page.
        add_triangle(corners[0], middle, corners[1]);
        add_triangle(corners[1], middle, corners[3]);
        add_triangle(corners[3], middle, corners[2]);
        add_triangle(corners[2], middle, corners[0]);
    }

    // A part of a cut square: its ground, and the floor and the roof of the
    // hollow under it if there is one. Each is the triangles from its first
    // corner to each pair of corners after it.
    void add_part(const CutPart& part) {
        for (std::size_t next = 2; next < part.nodes.size(); ++next) {
            const std::array<const CutNode*, 3> nodes = {
                &part.nodes.front(),
                &part.nodes[next - 1],
                &part.nodes[next],
            };
            const auto at = [&](std::size_t which, std::int32_t height) {
                return point(nodes.at(which)->x, nodes.at(which)->z, static_cast<float>(height));
            };
            add_triangle(at(0, nodes[0]->top), at(1, nodes[1]->top), at(2, nodes[2]->top));
            if (part.hollow) {
                add_triangle(at(0, nodes[0]->floor), at(1, nodes[1]->floor),
                             at(2, nodes[2]->floor));
                // The roof is seen from below.
                add_triangle(at(0, nodes[0]->roof), at(2, nodes[2]->roof), at(1, nodes[1]->roof));
            }
        }
    }

    // The wall of a bed, or the back of a hollow: upright on the line from
    // its first end to its second, facing the way it says. Its corners go
    // round it from the bottom of its first end; where it is divided at an
    // end, that place is one of them, and its triangles are from there.
    void add_wall(const CutWall& wall) {
        const auto at = [&](std::size_t end, std::int32_t height) {
            return point(wall.x.at(end), wall.z.at(end), static_cast<float>(height));
        };
        std::vector<world::Vec3> round = {at(0, wall.low[0]), at(1, wall.low[1])};
        std::size_t from = 0;
        if (wall.divided[1] != wall.low[1]) {
            from = round.size();
            round.push_back(at(1, wall.divided[1]));
        }
        round.push_back(at(1, wall.high[1]));
        round.push_back(at(0, wall.high[0]));
        if (wall.divided[0] != wall.low[0]) {
            from = round.size();
            round.push_back(at(0, wall.divided[0]));
        }
        // It would face to the right of the line from its first end to its
        // second, seen from above with south down the page: if that is not
        // the way it faces, the other way round.
        const auto along_x = static_cast<float>(wall.x[1] - wall.x[0]);
        const auto along_z = static_cast<float>(wall.z[1] - wall.z[0]);
        if ((-along_z * wall.out_x) + (along_x * wall.out_z) < 0.0F) {
            std::ranges::reverse(round);
            from = round.size() - 1 - from;
        }
        for (std::size_t next = 1; next + 1 < round.size(); ++next) {
            add_triangle(round[from], round[(from + next) % round.size()],
                         round[(from + next + 1) % round.size()]);
        }
    }

    LandFaces& faces_;
    const MapLand& map_;
    std::int64_t east_ = 0;
    std::int64_t south_ = 0;
};

// The ground of a map's land over a place on one of its squares, as blocks
// of a size have it: the square, cut if a wall crosses it, and where on it
// the place is, in steps east and south of its north-west corner.
struct Over {
    LandSquares squares;
    LandSquare square;
    bool cut = false;
    float x = 0.0F;
    float z = 0.0F;

    Over(const MapLand& map, world::Cell corner, std::int32_t block, bool hollows,
         world::Vec3 within)
        : squares(map, corner.x, corner.z, 1, 1, block), square(squares.square(0, 0, hollows)),
          cut(may_be_cut(square, hollows)), x(within.x * static_cast<float>(world::kStepsPerMetre)),
          z(within.z * static_cast<float>(world::kStepsPerMetre)) {}

    // How high the square is there if it is all one slope, in steps.
    [[nodiscard]] float slope() const {
        const std::array<std::int32_t, 4> steps = slope_tops(square);
        std::array<float, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = static_cast<float>(steps.at(corner));
        }
        const auto across = static_cast<float>(square.block * world::kStepsPerCell);
        return world::interpolate_top(tops, x / across, z / across);
    }
};

// Whether a place is in the solid ground of a map's land, as blocks of a
// size have it, with or without what is hollowed out. `within` is where the
// place is from the corner of the square it is on, at the height of the sea.
bool in_mapped_ground(const world::Land& land, world::Cell corner, std::int32_t block, bool hollows,
                      world::Vec3 within) {
    const Over over(*land.map, corner, block, hollows, within);
    const float height = within.y * static_cast<float>(world::kStepsPerMetre);
    if (!over.cut) {
        return height < over.slope();
    }
    const CutSquare cut = cut_square(*land.map, over.square, hollows);
    return std::ranges::any_of(cut.parts, [&](const CutPart& part) {
        const std::optional<CutHeights> at = heights_at(part, over.x, over.z);
        if (!at) {
            return false;
        }
        return part.hollow ? height < at->floor || (height >= at->roof && height < at->top)
                           : height < at->top;
    });
}

} // namespace

std::int32_t land_height(const world::Land& land, std::int32_t x, std::int32_t z,
                         std::int32_t block) {
    return land.map != nullptr ? land.map->height(x, z, block)
                               : land_height(land.center, x, z, block);
}

Column land_column(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t block) {
    if (land.map == nullptr) {
        return land_column(land.center, x, z, block);
    }
    return mapped_column(x, z, block,
                         {
                             land.map->ground(x, z, block),
                             land.map->ground(x + block, z, block),
                             land.map->ground(x, z + block, block),
                             land.map->ground(x + block, z + block, block),
                         });
}

LandSheet land_sheet(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t across_x,
                     std::int32_t across_z, std::int32_t block, bool hollows) {
    const std::int32_t wide = across_x / block;
    const std::int32_t deep = across_z / block;
    const std::size_t corners =
        static_cast<std::size_t>(wide + 1) * static_cast<std::size_t>(deep + 1);
    const auto corner = [deep](std::int32_t i, std::int32_t j) {
        return (static_cast<std::size_t>(i) * static_cast<std::size_t>(deep + 1)) +
               static_cast<std::size_t>(j);
    };
    LandSheet sheet;
    sheet.tops.resize(corners);
    sheet.columns.reserve(static_cast<std::size_t>(wide) * static_cast<std::size_t>(deep));
    if (land.map == nullptr) {
        for (std::int32_t i = 0; i <= wide; ++i) {
            for (std::int32_t j = 0; j <= deep; ++j) {
                sheet.tops[corner(i, j)] =
                    land_height(land.center, x + (i * block), z + (j * block), block);
            }
        }
        for (std::int32_t i = 0; i < wide; ++i) {
            for (std::int32_t j = 0; j < deep; ++j) {
                sheet.columns.push_back(
                    land_column(land.center, x + (i * block), z + (j * block), block, hollows));
            }
        }
        return sheet;
    }
    sheet = land_corners(*land.map, x, z, across_x, across_z, block);
    const std::vector<MapLand::Ground>& grounds = sheet.grounds;
    sheet.columns.reserve(static_cast<std::size_t>(wide) * static_cast<std::size_t>(deep));
    for (std::int32_t i = 0; i < wide; ++i) {
        for (std::int32_t j = 0; j < deep; ++j) {
            sheet.columns.push_back(mapped_column(x + (i * block), z + (j * block), block,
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

LandSheet land_corners(const MapLand& map, std::int32_t x, std::int32_t z, std::int32_t across_x,
                       std::int32_t across_z, std::int32_t block) {
    const std::int32_t wide = across_x / block;
    const std::int32_t deep = across_z / block;
    LandSheet sheet;
    sheet.tops.reserve(static_cast<std::size_t>(wide + 1) * static_cast<std::size_t>(deep + 1));
    sheet.grounds.reserve(sheet.tops.capacity());
    // The ground at every corner, once.
    for (std::int32_t i = 0; i <= wide; ++i) {
        for (std::int32_t j = 0; j <= deep; ++j) {
            sheet.grounds.push_back(map.ground(x + (i * block), z + (j * block), block));
            // The sea is level, and the land comes down to it.
            sheet.tops.push_back(std::max(sheet.grounds.back().top, 0));
        }
    }
    return sheet;
}

std::vector<Column> land_columns(const world::Land& land, std::int32_t x, std::int32_t z,
                                 std::int32_t across_x, std::int32_t across_z, std::int32_t block) {
    return land_sheet(land, x, z, across_x, across_z, block, true).columns;
}

std::int32_t land_height(world::Cell centre, std::int32_t x, std::int32_t z, std::int32_t block) {
    std::int64_t steps = std::int64_t{centre.y} * world::kStepsPerCell;
    std::uint32_t which = 1;
    for (const Swell& swell : kSwells) {
        const std::int64_t height = swell.height * world::kStepsPerMetre;
        steps += two_to(swell.bits) >= 2 * std::int64_t{block}
                     ? rolling(x, z, swell.bits, height, which)
                     : height / 2;
        which += 1;
    }
    if (kMoundReach >= 2 * block) {
        steps += mounds(centre, x, z);
    }
    return static_cast<std::int32_t>(steps);
}

Column land_column(world::Cell centre, std::int32_t x, std::int32_t z, std::int32_t block,
                   bool hollows) {
    Column column{.x = x, .z = z, .across = block, .layers = {}};
    const std::array<std::int32_t, 4> ground = {
        land_height(centre, x, z, block),
        land_height(centre, x + block, z, block),
        land_height(centre, x, z + block, block),
        land_height(centre, x + block, z + block, block),
    };
    // The cave that the whole of the column is in, if any.
    world::Box cave;
    bool hollow = false;
    for (const Spot& mound : kMounds) {
        const world::Box box = cave_of(centre, mound);
        if (hollows && block <= 8 && x >= box.low.x && x + block <= box.low.x + box.size.x &&
            z >= box.low.z && z + block <= box.low.z + box.size.z) {
            cave = box;
            hollow = true;
        }
    }
    if (!hollow) {
        column.layers.push_back({
            .bottom = kDeep,
            .tops = ground,
            .lid = Layer::kHigh,
            .surface = world::Surface::Grass,
        });
        return column;
    }
    // Under the cave, up to its floor; and over it, from its roof, wherever
    // the ground is higher than that.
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
    if (*std::ranges::max_element(ground) > roof) {
        column.layers.push_back(over);
    }
    return column;
}

LandLevel land_level(const world::Land& land, std::int32_t level, world::Cell round) {
    const auto scale = static_cast<std::int32_t>(two_to(static_cast<unsigned>(level)));
    const std::int32_t block = land.block_size * scale;
    const std::int32_t reach = land.reach * scale;
    // A stretch of land on its own stays where it is: round the land's
    // centre, where its pieces are.
    const bool alone = land.levels == 1;
    const auto snapped = [block, alone](std::int32_t cell) {
        return alone ? cell : world::divide_down(cell, kLevelStep * block) * kLevelStep * block;
    };
    const world::Cell middle = alone ? land.center : round;
    return {
        .x = snapped(middle.x) - reach,
        .z = snapped(middle.z) - reach,
        .blocks = (2 * reach) / block,
        .block = block,
    };
}

bool in_hole(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t across) {
    return std::ranges::any_of(land.holes, [&](const world::Box& hole) {
        return x >= hole.low.x && z >= hole.low.z && x + across <= hole.low.x + hole.size.x &&
               z + across <= hole.low.z + hole.size.z;
    });
}

LandFaces land_faces(const world::Land& land, std::int32_t x, std::int32_t z, std::int32_t across_x,
                     std::int32_t across_z) {
    LandFaces faces{.from = {x, 0, z}, .triangles = {}};
    if (land.map == nullptr) {
        return faces;
    }
    const std::int32_t wide = across_x / land.block_size;
    const std::int32_t deep = across_z / land.block_size;
    const LandSquares squares(*land.map, x, z, wide, deep, land.block_size);
    std::int32_t lowest = std::max(squares.ground(0, 0).top, 0);
    for (std::int32_t i = 0; i <= wide; ++i) {
        for (std::int32_t j = 0; j <= deep; ++j) {
            lowest = std::min(lowest, std::max(squares.ground(i, j).top, 0));
        }
    }
    faces.from.y = world::divide_down(lowest, world::kStepsPerCell) - kGroundDeep;
    Facer facer(faces, *land.map);
    const std::int64_t across = std::int64_t{land.block_size} * world::kStepsPerCell;
    for (std::int32_t i = 0; i < wide; ++i) {
        for (std::int32_t j = 0; j < deep; ++j) {
            if (!in_hole(land, x + (i * land.block_size), z + (j * land.block_size),
                         land.block_size)) {
                facer.add(squares.square(i, j, true), i * across, j * across);
            }
        }
    }
    return faces;
}

std::vector<world::Piece> land_ground(const world::Land& land, std::int32_t x, std::int32_t z,
                                      std::int32_t across_x, std::int32_t across_z) {
    if (land.map != nullptr) {
        return {};
    }
    const std::vector<Column> columns =
        land_columns(land, x, z, across_x, across_z, land.block_size);
    std::int32_t lowest = columns.front().layers.front().tops.front();
    for (const Column& column : columns) {
        lowest = std::min(lowest, *std::ranges::min_element(column.layers.front().tops));
    }
    const std::int32_t bottom = world::divide_down(lowest, world::kStepsPerCell) - kGroundDeep;
    std::vector<world::Piece> pieces;
    for (const Column& column : columns) {
        for (const Layer& layer : column.layers) {
            pieces.push_back(piece_of(column, layer, bottom));
        }
    }
    return pieces;
}

world::Level trial_land(world::Cell centre, std::int32_t reach, std::int32_t block,
                        std::int32_t levels) {
    world::Level land;
    const bool alone = std::clamp(levels, 1, kMostLandLevels) == 1;
    land.land = world::Land{
        .center = centre,
        .reach = alone ? reach : whole_steps(reach, block),
        .block_size = block,
        .levels = std::clamp(levels, 1, kMostLandLevels),
        .holes = {},
    };
    // As far as anything is ever seen from: two thousand kilometres.
    constexpr std::int32_t kFar = 4'194'304;
    if (alone) {
        // A stretch of land with nothing round it. The open air is all there
        // is from its bottom up.
        land.pieces =
            land_ground(*land.land, centre.x - reach, centre.z - reach, 2 * reach, 2 * reach);
        land.land->ground_piece_count = land.pieces.size();
        land.land->bottom = get_cell(land.pieces.front().position).y;
        land.sky.boxes.push_back(world::get_air_above({
            .low = {centre.x - reach, land.land->bottom, centre.z - reach},
            .size = {2 * reach, 0, 2 * reach},
        }));
    } else {
        land.sky.boxes.push_back({
            .low = {centre.x - kFar, centre.y - kFar, centre.z - kFar},
            .size = {2 * kFar, 2 * kFar, 2 * kFar},
        });
        land.sky.is_everywhere = true;
    }
    // The open air over rolling ground is not a few boxes, as it is over a
    // level field: so it is declared as everything, solid or not. A camera
    // in the ground is in the place it looks into, and what it sees from
    // there is for whoever draws the ground to say.

    // What is in the land: the caves, as spaces, and the arches. A stretch
    // of land on its own has only those that are on it.
    const auto there = [&](std::int32_t x, std::int32_t z) {
        return !alone ||
               (std::abs(x - centre.x) < reach - 16 && std::abs(z - centre.z) < reach - 16);
    };
    for (const Spot& mound : kMounds) {
        const world::Box cave = cave_of(centre, mound);
        if (there(cave.low.x, cave.low.z) && there(cave.low.x + cave.size.x, cave.low.z)) {
            land.spaces.push_back({.boxes = {cave}});
        }
    }
    for (const Spot& arch : kArches) {
        if (there(centre.x + arch.east, centre.z + arch.south)) {
            add_arch(land.pieces, centre, arch);
        }
    }
    if (!alone) {
        add_loose(land.pieces, centre);
    }
    land.start = world::make_position(
        {centre.x,
         world::divide_down(land_height(centre, centre.x, centre.z, 1), world::kStepsPerCell) + 1,
         centre.z});
    return land;
}

world::Level mapped_land(const MapLand& map, world::Cell start, std::int32_t reach,
                         std::int32_t block, std::int32_t levels) {
    world::Level land;
    land.land = world::Land{
        .center = {start.x, 0, start.z},
        .map = &map,
        .reach = whole_steps(reach, block),
        .block_size = block,
        // Always more than one size of block: the land of a map has no edge
        // to stop at, so its ground is made where it is wanted.
        .levels = std::clamp(levels, 2, kMostLandLevels),
        .holes = {},
    };
    // The open air is everything, as it is over the made-up land: as far as
    // anything is ever seen from, two thousand kilometres.
    constexpr std::int32_t kFar = 4'194'304;
    land.sky.boxes.push_back({
        .low = {start.x - kFar, -kFar, start.z - kFar},
        .size = {2 * kFar, 2 * kFar, 2 * kFar},
    });
    // And further: the land goes all the way round the world.
    land.sky.is_everywhere = true;
    const std::int32_t ground = land_top(*land.land, world::make_position({start.x, 0, start.z}));
    land.start = world::make_position(
        {start.x, world::divide_down(ground, world::kStepsPerCell) + 1, start.z});
    return land;
}

bool in_ground(const world::Land& land, world::Cell round, const world::Position& point) {
    const world::Cell cell = get_cell(point);
    // A level that is drawn at one size of block is all the land there is,
    // and it has a bottom.
    if (land.levels == 1 && cell.y < land.bottom) {
        return false;
    }
    // The size of block the ground is drawn in here: the finest that reaches
    // this far. At the very edge of each size the drawn ground takes the
    // heights of the next, which this leaves out: it can be wrong there by
    // what the two sizes differ by, within one block of the edge.
    std::int32_t block = 0;
    bool nearest = false;
    for (std::int32_t level = 0; level < land.levels && block == 0; ++level) {
        const LandLevel drawn = land_level(land, level, round);
        const std::int32_t across = drawn.blocks * drawn.block;
        if (cell.x >= drawn.x && cell.x < drawn.x + across && cell.z >= drawn.z &&
            cell.z < drawn.z + across) {
            block = drawn.block;
            nearest = level == 0;
        }
    }
    if (block == 0) {
        return false;
    }
    const world::Cell corner(world::divide_down(cell.x, block) * block, 0,
                             world::divide_down(cell.z, block) * block);
    if (in_hole(land, corner.x, corner.z, block)) {
        return false;
    }
    const world::Vec3 within = get_offset(make_position(corner), point);
    if (land.map != nullptr) {
        // The hollows of a map's land are drawn only in the nearest blocks.
        return in_mapped_ground(land, corner, block, nearest, within);
    }
    const Column column = land_column(land, corner.x, corner.z, block);
    const float across = static_cast<float>(block) * world::kCellSize;
    return std::ranges::any_of(column.layers, [&](const Layer& layer) {
        if (layer.bottom != kDeep &&
            within.y < static_cast<float>(layer.bottom) * world::kCellSize) {
            return false;
        }
        // The layer's own heights, which can be far apart in a big block.
        std::array<float, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = static_cast<float>(layer.tops.at(corner)) /
                              static_cast<float>(world::kStepsPerMetre);
        }
        return within.y < world::interpolate_top(tops, within.x / across, within.z / across);
    });
}

std::int32_t land_top(const world::Land& land, const world::Position& point) {
    const world::Cell cell = get_cell(point);
    const std::int32_t block = land.block_size;
    const world::Cell corner(world::divide_down(cell.x, block) * block, 0,
                             world::divide_down(cell.z, block) * block);
    const world::Vec3 within = get_offset(make_position(corner), point);
    if (land.map == nullptr) {
        // The top of the highest of the column's layers.
        const Column column = land_column(land, corner.x, corner.z, block);
        std::array<float, 4> tops{};
        for (std::size_t at = 0; at < 4; ++at) {
            tops.at(at) = static_cast<float>(column.layers.back().tops.at(at));
        }
        const float across = static_cast<float>(block) * world::kCellSize;
        return static_cast<std::int32_t>(
            std::ceil(world::interpolate_top(tops, within.x / across, within.z / across)));
    }
    // At a corner of the blocks the ground is as high as it is there, cut or
    // not: that is one height to work out, and not the sixteen of a square.
    if (within.x == 0.0F && within.z == 0.0F) {
        return std::max(land.map->height(corner.x, corner.z, block), 0);
    }
    const Over over(*land.map, corner, block, true, within);
    float top = over.slope();
    if (over.cut) {
        bool found = false;
        for (const CutPart& part : cut_square(*land.map, over.square, true).parts) {
            const std::optional<CutHeights> at = heights_at(part, over.x, over.z);
            if (at && (!found || at->top > top)) {
                top = at->top;
                found = true;
            }
        }
    }
    return static_cast<std::int32_t>(std::ceil(top));
}

} // namespace land
