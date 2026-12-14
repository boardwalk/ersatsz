#include "client/piece_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace client {

namespace {

constexpr render::Color kStoneLight{0.36F, 0.38F, 0.42F};
constexpr render::Color kStoneDark{0.30F, 0.32F, 0.36F};
constexpr render::Color kStoneSide{0.44F, 0.38F, 0.32F};
constexpr render::Color kGold{0.95F, 0.66F, 0.10F};
constexpr render::Color kGrassLight{0.19F, 0.37F, 0.13F};
constexpr render::Color kGrassDark{0.16F, 0.33F, 0.11F};
constexpr render::Color kWater{0.10F, 0.22F, 0.42F};
constexpr render::Color kSnowLight{0.86F, 0.88F, 0.90F};
constexpr render::Color kSnowDark{0.80F, 0.82F, 0.85F};

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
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
    if (surface == world::Surface::Water) {
        return kWater;
    }
    if (surface == world::Surface::Snow) {
        return light ? kSnowLight : kSnowDark;
    }
    const render::Color stone = light ? kStoneLight : kStoneDark;
    const float shade = 0.5F + (0.75F * height);
    return {stone.r * shade * (0.8F + (0.3F * height)), stone.g * shade,
            stone.b * shade * (1.15F - (0.3F * height))};
}

render::Color side_color(world::Surface surface) {
    if (surface == world::Surface::Water) {
        return kWater;
    }
    return surface == world::Surface::Gold ? kGold : kStoneSide;
}

// A flat face with these corners in order round its edge, either way round,
// seen from the side that `out` points to. It is made of triangles that all
// have the first corner.
void add_face(render::MeshData& mesh, std::vector<render::Vec3> corners, render::Vec3 out,
              render::Color color) {
    if (corners.size() < 3) {
        return;
    }
    // The way the face looks, from all of its corners: any three of them
    // may be nearly in a line.
    render::Vec3 across;
    for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
        across = across +
                 render::cross(corners.at(i) - corners.at(0), corners.at(i + 1) - corners.at(0));
    }
    if (render::dot(across, across) <= 0.0F) {
        return;
    }
    render::Vec3 normal = render::normalize(across);
    if (render::dot(normal, out) < 0.0F) {
        std::reverse(corners.begin() + 1, corners.end());
        normal = normal * -1.0F;
    }
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    for (const render::Vec3 corner : corners) {
        mesh.vertices.push_back({
            .position = corner,
            .normal = normal,
            .color = color,
            .far_height = 0.0F,
            .far_normal = {},
            .far_color = {},
        });
    }
    for (std::uint32_t i = 2; i < corners.size(); ++i) {
        mesh.indices.insert(mesh.indices.end(), {first, first + i - 1, first + i});
    }
}

// Gives each of these vertices the one way up that all of them at the same
// place share between them.
void smooth(render::MeshData& mesh, const std::vector<std::size_t>& vertices) {
    const auto place = [&mesh](std::size_t vertex) {
        const render::Vec3 at = mesh.vertices[vertex].position;
        const auto steps = static_cast<float>(world::kStepsPerMetre);
        return std::array<std::int64_t, 3>{
            std::llround(at.x * steps),
            std::llround(at.y * steps),
            std::llround(at.z * steps),
        };
    };
    std::map<std::array<std::int64_t, 3>, render::Vec3> ways_up;
    for (const std::size_t vertex : vertices) {
        render::Vec3& sum = ways_up[place(vertex)];
        sum = sum + mesh.vertices[vertex].normal;
    }
    for (const std::size_t vertex : vertices) {
        mesh.vertices[vertex].normal = render::normalize(ways_up[place(vertex)]);
    }
}

// Faces are divided along the planes of a lattice in the world, this far
// apart each way: half the side of a square of the checkerboard. A face is
// divided the same way whatever piece it belongs to, so the faces of pieces
// that are built on the grid meet corner to corner with those of their
// neighbours, with no gap for anything to show through, and nothing has to
// know what is next to what. Pieces put anywhere are closed all round each
// by itself, which is all that anything that draws them needs.
constexpr float kLattice = 0.5F;
// A corner this near a plane of the lattice is on it: a piece turned a
// quarter of the way round has its corners on the lattice to within what a
// float can hold, and no nearer.
constexpr float kOnLattice = 1.0e-4F;

using Polygon = std::vector<render::Vec3>;

float along(render::Vec3 point, int axis) {
    if (axis == 0) {
        return point.x;
    }
    return axis == 1 ? point.y : point.z;
}

float on_lattice(float value) {
    const float nearest = std::round(value / kLattice) * kLattice;
    return std::abs(value - nearest) < kOnLattice ? nearest : value;
}

// Where the edge between two corners crosses a plane. The same edge gives
// the same point whichever way round it is taken, so that two faces that
// share an edge are divided at the same places along it.
render::Vec3 crossing(render::Vec3 a, render::Vec3 b, int axis, float at) {
    const auto first = [](render::Vec3 p, render::Vec3 q) {
        return std::array{p.x, p.y, p.z} < std::array{q.x, q.y, q.z};
    };
    if (first(b, a)) {
        std::swap(a, b);
    }
    const float share = (at - along(a, axis)) / (along(b, axis) - along(a, axis));
    // On the plane exactly, and on any other plane of the lattice that it
    // comes within a hair of: otherwise the next plane cuts a sliver off.
    const render::Vec3 point = a + ((b - a) * share);
    return {
        axis == 0 ? at : on_lattice(point.x),
        axis == 1 ? at : on_lattice(point.y),
        axis == 2 ? at : on_lattice(point.z),
    };
}

// Divides a flat face along the planes of the lattice that cross one axis.
std::vector<Polygon> divided(const Polygon& face, int axis) {
    float low = along(face.front(), axis);
    float high = low;
    for (const render::Vec3 corner : face) {
        low = std::min(low, along(corner, axis));
        high = std::max(high, along(corner, axis));
    }
    std::vector<Polygon> parts;
    Polygon rest = face;
    const auto first = static_cast<std::int64_t>(std::floor(low / kLattice)) + 1;
    for (std::int64_t plane = first; static_cast<float>(plane) * kLattice < high; ++plane) {
        const float at = static_cast<float>(plane) * kLattice;
        Polygon below;
        Polygon above;
        for (std::size_t i = 0; i < rest.size(); ++i) {
            const render::Vec3 here = rest[i];
            const render::Vec3 next = rest[(i + 1) % rest.size()];
            const float from = along(here, axis) - at;
            const float to = along(next, axis) - at;
            if (from <= 0.0F) {
                below.push_back(here);
            }
            if (from >= 0.0F) {
                above.push_back(here);
            }
            if ((from < 0.0F && to > 0.0F) || (from > 0.0F && to < 0.0F)) {
                const render::Vec3 cut = crossing(here, next, axis, at);
                below.push_back(cut);
                above.push_back(cut);
            }
        }
        if (below.size() > 2) {
            parts.push_back(std::move(below));
        }
        rest = std::move(above);
    }
    if (rest.size() > 2) {
        parts.push_back(std::move(rest));
    }
    return parts;
}

std::vector<Polygon> divided(const std::vector<Polygon>& faces, int axis) {
    std::vector<Polygon> parts;
    for (const Polygon& face : faces) {
        std::vector<Polygon> of_face = divided(face, axis);
        parts.insert(parts.end(), std::make_move_iterator(of_face.begin()),
                     std::make_move_iterator(of_face.end()));
    }
    return parts;
}

render::Vec3 middle_of(const Polygon& face) {
    render::Vec3 sum;
    for (const render::Vec3 corner : face) {
        sum = sum + corner;
    }
    return sum * (1.0F / static_cast<float>(face.size()));
}

// Adds the faces of pieces to a mesh, all measured from one cell.
class Mesher {
public:
    Mesher(render::MeshData& mesh, world::Cell origin, const std::vector<world::Piece>& pieces)
        : mesh_(mesh), origin_(origin), from_(world::position_of(origin)) {
        // The lowest and highest the pieces reach, to shade their tops by
        // height.
        low_ = std::numeric_limits<float>::max();
        high_ = std::numeric_limits<float>::lowest();
        for (const world::Piece& piece : pieces) {
            const world::Bounds bounds = world::bounds(piece);
            const float bottom = world::from_to(from_, bounds.low).y;
            low_ = std::min(low_, bottom);
            high_ = std::max(high_, bottom + bounds.size.y);
        }
    }

    void add(const world::Piece& piece) {
        const world::Vec3 at = world::from_to(from_, piece.at);
        for (const world::Face& face : world::faces(piece)) {
            Polygon corners;
            for (const world::Vec3 corner : face.corners) {
                const world::Vec3 point = at + world::placed(piece, corner);
                corners.emplace_back(on_lattice(point.x), on_lattice(point.y), on_lattice(point.z));
            }
            const render::Vec3 out = to_render(world::turned(piece.turn, face.out));
            if (piece.shape == world::Shape::Ground) {
                add_ground_face(piece, face.top, std::move(corners), out, at.y - low_);
            } else {
                add_divided(piece.surface, face.top, corners, out);
            }
        }
    }

    // Shades the tops of the blocks of ground as one surface.
    void smooth() {
        client::smooth(mesh_, smoothed_);
    }

private:
    // A face of a box or a ramp, divided along the lattice. A top takes the
    // shades of the checkerboard, a square of it at a time, and is lighter
    // the higher it is.
    void add_divided(world::Surface surface, bool top, const Polygon& face, render::Vec3 out) {
        // East and south first: that is how the squares of a top lie, and
        // one square of a sloping top is one colour however many planes
        // cross it on the way up.
        for (const Polygon& square : divided(divided(face, 0), 2)) {
            const render::Vec3 middle = middle_of(square);
            const render::Color color =
                top ? top_color(surface, light_square(middle), height(middle.y - low_))
                    : side_color(surface);
            for (Polygon& part : divided(square, 1)) {
                add_face(mesh_, std::move(part), out, color);
            }
        }
    }

    // A face of a block of ground. Its top is shaded as part of one smooth
    // surface with the blocks around it, see smooth(), and is one shade of
    // the checkerboard all over: a block is a square of its own.
    void add_ground_face(const world::Piece& piece, bool top, Polygon face, render::Vec3 out,
                         float base) {
        if (!top) {
            add_face(mesh_, std::move(face), out, side_color(piece.surface));
            return;
        }
        const auto cells = [](float metres) {
            return std::max(1, static_cast<int>(std::lround(metres / world::kCellSize)));
        };
        const world::Cell cell = world::cell_of(piece.at);
        const bool light = (world::floor_divide(cell.x, cells(piece.size.x)) +
                            world::floor_divide(cell.z, cells(piece.size.z))) %
                               2 ==
                           0;
        const std::size_t before = mesh_.vertices.size();
        add_face(mesh_, std::move(face), out, top_color(piece.surface, light, height(base)));
        for (std::size_t i = before; i < mesh_.vertices.size(); ++i) {
            smoothed_.push_back(i);
        }
    }

    // Which of the checkerboard's two shades the metre square of the world
    // that a point of the mesh is over has.
    [[nodiscard]] bool light_square(render::Vec3 point) const {
        const auto cell = [](std::int32_t origin, float metres) {
            return origin + static_cast<std::int32_t>(std::floor(metres / world::kCellSize));
        };
        return (world::floor_divide(cell(origin_.x, point.x), world::kCellsPerMetre) +
                world::floor_divide(cell(origin_.z, point.z), world::kCellsPerMetre)) %
                   2 ==
               0;
    }

    // How far up from the lowest ground to the highest something is.
    [[nodiscard]] float height(float metres_above_low) const {
        return metres_above_low / (high_ - low_);
    }

    render::MeshData& mesh_;
    world::Cell origin_;
    world::Position from_;
    float low_ = 0.0F;
    float high_ = 1.0F;
    // The vertices of the tops of blocks of ground.
    std::vector<std::size_t> smoothed_;
};

} // namespace

void add_mesh_face(render::MeshData& mesh, std::vector<render::Vec3> corners, render::Vec3 out,
                   render::Color color) {
    add_face(mesh, std::move(corners), out, color);
}

render::Color ground_color(world::Surface surface, bool light) {
    return top_color(surface, light, 0.5F);
}

render::Color wall_color(world::Surface surface) {
    return side_color(surface);
}

void smooth_normals(render::MeshData& mesh, const std::vector<std::size_t>& vertices) {
    smooth(mesh, vertices);
}

render::MeshData pieces_mesh(const std::vector<world::Piece>& pieces, world::Cell origin) {
    render::MeshData mesh;
    Mesher mesher(mesh, origin, pieces);
    for (const world::Piece& piece : pieces) {
        mesher.add(piece);
    }
    mesher.smooth();
    return mesh;
}

} // namespace client
