#include "client/piece_mesh.h"

#include "world/faces.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace client {

namespace {

constexpr render::Color kStoneLight{0.36F, 0.38F, 0.42F};
constexpr render::Color kStoneDark{0.30F, 0.32F, 0.36F};
constexpr render::Color kStoneSide{0.44F, 0.38F, 0.32F};
constexpr render::Color kGold{0.95F, 0.66F, 0.10F};
constexpr render::Color kGrassLight{0.19F, 0.37F, 0.13F};
constexpr render::Color kGrassDark{0.16F, 0.33F, 0.11F};

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

// The lowest and highest the pieces reach, in cells, to shade the ground by
// height.
struct Heights {
    std::int32_t low = 0;
    std::int32_t high = 1;
};

Heights heights_of(const std::vector<world::Piece>& pieces) {
    Heights heights{
        .low = std::numeric_limits<std::int32_t>::max(),
        .high = std::numeric_limits<std::int32_t>::min(),
    };
    for (const world::Piece& piece : pieces) {
        heights.low = std::min(heights.low, piece.low.y);
        heights.high = std::max(heights.high, piece.low.y + piece.size.y);
    }
    return heights;
}

// The colour of a piece's top where it is `height` of the way from the lowest
// ground to the highest. `light` picks one of the two shades of the
// checkerboard that lets distances be read off the ground. Lower ground is
// darker and bluer, so that a drop shows from above.
render::Color top_color(world::Surface surface, bool light, float height) {
    if (surface == world::Surface::Gold) {
        return kGold;
    }
    if (surface == world::Surface::Grass) {
        return light ? kGrassLight : kGrassDark;
    }
    const render::Color stone = light ? kStoneLight : kStoneDark;
    const float shade = 0.5F + (0.75F * height);
    return {stone.r * shade * (0.8F + (0.3F * height)), stone.g * shade,
            stone.b * shade * (1.15F - (0.3F * height))};
}

render::Color side_color(world::Surface surface) {
    return surface == world::Surface::Gold ? kGold : kStoneSide;
}

// Which of the checkerboard's two shades the metre square at a cell has.
bool light_square(std::int32_t x, std::int32_t z) {
    return (world::floor_divide(x, world::kCellsPerMetre) +
            world::floor_divide(z, world::kCellsPerMetre)) %
               2 ==
           0;
}

// A flat face with these corners in order round its edge, either way round,
// seen from the side that `out` points to. It is made of triangles that all
// have the first corner.
void add_face(render::MeshData& mesh, std::vector<render::Vec3> corners, render::Vec3 out,
              render::Color color) {
    if (corners.size() < 3) {
        return;
    }
    render::Vec3 normal = render::normalize(
        render::cross(corners.at(1) - corners.at(0), corners.at(2) - corners.at(0)));
    if (render::dot(normal, out) < 0.0F) {
        std::reverse(corners.begin() + 1, corners.end());
        normal = normal * -1.0F;
    }
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    for (const render::Vec3 corner : corners) {
        mesh.vertices.push_back({.position = corner, .normal = normal, .color = color});
    }
    for (std::uint32_t i = 2; i < corners.size(); ++i) {
        mesh.indices.insert(mesh.indices.end(), {first, first + i - 1, first + i});
    }
}

// Where faces are divided: along every whole metre, which is where the
// squares of the checkerboard meet, and along every plane in which some piece
// begins or ends. One list of places for each axis.
using Lines = std::array<std::vector<std::int32_t>, 3>;

Lines lines_of(const std::vector<world::Piece>& pieces) {
    Lines lines;
    for (const world::Piece& piece : pieces) {
        const world::Cell end = piece.low + piece.size;
        lines[0].insert(lines[0].end(), {piece.low.x, end.x});
        lines[1].insert(lines[1].end(), {piece.low.y, end.y});
        lines[2].insert(lines[2].end(), {piece.low.z, end.z});
    }
    for (std::vector<std::int32_t>& line : lines) {
        std::ranges::sort(line);
        const auto repeats = std::ranges::unique(line);
        line.erase(repeats.begin(), repeats.end());
    }
    return lines;
}

// Where to divide a run of cells: its two ends, and between them every whole
// metre and every one of `lines`.
std::vector<std::int32_t> cuts(std::int32_t low, std::int32_t high,
                               const std::vector<std::int32_t>& lines) {
    std::vector<std::int32_t> at = {low};
    auto line = std::ranges::upper_bound(lines, low);
    for (std::int32_t cell = low + 1; cell < high; ++cell) {
        while (line != lines.end() && *line < cell) {
            ++line;
        }
        if (cell % world::kCellsPerMetre == 0 || (line != lines.end() && *line == cell)) {
            at.push_back(cell);
        }
    }
    at.push_back(high);
    return at;
}

// Adds the faces of pieces to a mesh, all measured from one cell.
class Mesher {
public:
    Mesher(render::MeshData& mesh, world::Cell origin, Heights heights, const Lines& lines)
        : mesh_(mesh), origin_(origin), heights_(heights), lines_(lines) {}

    // A flat face of a piece, divided along the lines.
    void add_flat(world::Surface surface, const world::Flat& flat) {
        const bool top = flat.axis == 1 && flat.forward;
        const std::size_t u_axis = flat.axis == 0 ? 2 : 0;
        const std::size_t v_axis = flat.axis == 1 ? 2 : 1;
        const std::vector<std::int32_t> us = cuts(flat.rect.u0, flat.rect.u1, lines_.at(u_axis));
        const std::vector<std::int32_t> vs = cuts(flat.rect.v0, flat.rect.v1, lines_.at(v_axis));
        const float up = height(static_cast<float>(flat.at - heights_.low) * world::kCellSize);
        for (std::size_t i = 0; i + 1 < us.size(); ++i) {
            for (std::size_t j = 0; j + 1 < vs.size(); ++j) {
                // On a top, u is x and v is z.
                const render::Color color =
                    top ? top_color(surface, light_square(us[i], vs[j]), up) : side_color(surface);
                const render::Vec3 a = point(world::corner(flat, us[i], vs[j]));
                const render::Vec3 b = point(world::corner(flat, us[i + 1], vs[j]));
                const render::Vec3 c = point(world::corner(flat, us[i + 1], vs[j + 1]));
                const render::Vec3 d = point(world::corner(flat, us[i], vs[j + 1]));
                add_face(mesh_, {a, b, c, d}, way_out(flat), color);
            }
        }
    }

    // The sloping top of a ramp and the two triangular sides under it. Its
    // bottom and its high side are flat faces.
    void add_slope(const world::Piece& piece) {
        const world::Cell end = piece.low + piece.size;
        const std::vector<std::int32_t> xs = cuts(piece.low.x, end.x, lines_[0]);
        const std::vector<std::int32_t> zs = cuts(piece.low.z, end.z, lines_[2]);
        const float base = static_cast<float>(piece.low.y - heights_.low) * world::kCellSize;
        for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
            for (std::size_t j = 0; j + 1 < zs.size(); ++j) {
                const render::Vec3 a = slope_top(piece, xs[i], zs[j]);
                const render::Vec3 c = slope_top(piece, xs[i + 1], zs[j + 1]);
                const float middle = ((a.y + c.y) * 0.5F) - point(piece.low).y;
                add_face(
                    mesh_,
                    {a, slope_top(piece, xs[i + 1], zs[j]), c, slope_top(piece, xs[i], zs[j + 1])},
                    {0.0F, 1.0F, 0.0F},
                    top_color(piece.surface, light_square(xs[i], zs[j]), height(base + middle)));
            }
        }
        const bool along_x = piece.high == world::Side::East || piece.high == world::Side::West;
        add_slope_sides(piece, along_x, along_x ? xs : zs);
    }

private:
    // One of the two lines along the bottom of a ramp's sides: the cells
    // along it, at a height.
    struct Lane {
        bool along_x;
        std::int32_t at;

        [[nodiscard]] world::Cell cell(std::int32_t along, std::int32_t y) const {
            return along_x ? world::Cell(along, y, at) : world::Cell(at, y, along);
        }
    };

    // The top of a ramp over a corner of the grid.
    [[nodiscard]] render::Vec3 slope_top(const world::Piece& piece, std::int32_t x,
                                         std::int32_t z) const {
        const world::Vec3 in = world::to_metres(world::Cell(x, 0, z) - piece.low);
        return point({x, piece.low.y, z}) +
               render::Vec3(0.0F, world::top_at(piece, in.x, in.z), 0.0F);
    }

    // The two sides of a ramp. Each is strips from the bottom up to the
    // slope, between the same lines as the top, which `run` lists. The strip
    // at the high end takes its upright edge in the same steps as the high
    // side next to it.
    void add_slope_sides(const world::Piece& piece, bool along_x,
                         const std::vector<std::int32_t>& run) {
        const world::Cell end = piece.low + piece.size;
        const std::vector<std::int32_t> steps = cuts(piece.low.y, end.y, lines_[1]);
        const std::vector<std::int32_t> one_step = {piece.low.y, end.y};
        const bool rises = piece.high == world::Side::East || piece.high == world::Side::South;
        for (const bool far : {false, true}) {
            const world::Cell from = far ? end : piece.low;
            const Lane lane{.along_x = along_x, .at = along_x ? from.z : from.x};
            const float way = far ? 1.0F : -1.0F;
            const render::Vec3 out =
                along_x ? render::Vec3(0.0F, 0.0F, way) : render::Vec3(way, 0.0F, 0.0F);
            for (std::size_t i = 0; i + 1 < run.size(); ++i) {
                // From the lower end of the strip to its higher end.
                const std::int32_t lower = rises ? run[i] : run[i + 1];
                const std::int32_t higher = rises ? run[i + 1] : run[i];
                const bool last = higher == (rises ? run.back() : run.front());
                add_face(mesh_, side_strip(piece, lane, lower, higher, last ? steps : one_step),
                         out, side_color(piece.surface));
            }
        }
    }

    // One strip of a ramp's side: along the bottom from `lower` to `higher`,
    // up the higher end by these steps, and back along the slope.
    [[nodiscard]] std::vector<render::Vec3>
    side_strip(const world::Piece& piece, const Lane& lane, std::int32_t lower, std::int32_t higher,
               const std::vector<std::int32_t>& steps) const {
        const auto on_slope = [&](std::int32_t along) {
            const world::Cell cell = lane.cell(along, piece.low.y);
            return slope_top(piece, cell.x, cell.z);
        };
        std::vector<render::Vec3> corners = {point(lane.cell(lower, piece.low.y))};
        for (std::size_t k = 0; k + 1 < steps.size(); ++k) {
            corners.push_back(point(lane.cell(higher, steps[k])));
        }
        corners.push_back(on_slope(higher));
        if (on_slope(lower).y > corners.front().y) {
            corners.push_back(on_slope(lower));
        }
        return corners;
    }

    // Where a cell's corner is in the mesh.
    [[nodiscard]] render::Vec3 point(world::Cell cell) const {
        return to_render(world::to_metres(cell - origin_));
    }

    // How far up from the lowest ground to the highest something is.
    [[nodiscard]] float height(float metres_above_low) const {
        return metres_above_low /
               (static_cast<float>(heights_.high - heights_.low) * world::kCellSize);
    }

    // The way a face looks.
    [[nodiscard]] static render::Vec3 way_out(const world::Flat& flat) {
        const float way = flat.forward ? 1.0F : -1.0F;
        if (flat.axis == 0) {
            return {way, 0.0F, 0.0F};
        }
        return flat.axis == 1 ? render::Vec3(0.0F, way, 0.0F) : render::Vec3(0.0F, 0.0F, way);
    }

    render::MeshData& mesh_;
    world::Cell origin_;
    Heights heights_;
    const Lines& lines_;
};

} // namespace

render::MeshData pieces_mesh(const std::vector<world::Piece>& pieces, world::Cell origin) {
    render::MeshData mesh;
    const Lines lines = lines_of(pieces);
    Mesher mesher(mesh, origin, heights_of(pieces), lines);
    for (const world::Piece& piece : pieces) {
        if (piece.shape == world::Shape::Ramp) {
            mesher.add_slope(piece);
        }
        for (const world::Flat& flat : world::flats_of(piece)) {
            mesher.add_flat(piece.surface, flat);
        }
    }
    return mesh;
}

} // namespace client
