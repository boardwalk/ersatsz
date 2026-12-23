#include "view/piece_mesh.h"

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

namespace view {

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

// A flat face's corners, in order round its edge.
using Polygon = std::vector<render::Vec3>;

// Makes the meshes of pieces, all measured from one cell.
class Mesher {
public:
    Mesher(world::Cell origin, const std::vector<world::Piece>& pieces)
        : from_(world::make_position(origin)) {
        // The lowest and highest the pieces reach, to shade their tops by
        // height.
        low_ = std::numeric_limits<float>::max();
        high_ = std::numeric_limits<float>::lowest();
        for (const world::Piece& piece : pieces) {
            const world::Bounds bounds = world::get_bounds(piece);
            const float bottom = world::get_offset(from_, bounds.low).y;
            low_ = std::min(low_, bottom);
            high_ = std::max(high_, bottom + bounds.size.y);
        }
    }

    [[nodiscard]] render::MeshData mesh_of(const world::Piece& piece) const {
        render::MeshData mesh;
        const world::Vec3 at = world::get_offset(from_, piece.position);
        for (const world::Face& face : world::get_faces(piece)) {
            Polygon corners;
            for (const world::Vec3 corner : face.corners) {
                const world::Vec3 point = at + world::rotate(piece.rotation, corner);
                corners.emplace_back(point.x, point.y, point.z);
            }
            add_whole(mesh, piece.surface, face.is_top, std::move(corners),
                      to_render(world::rotate(piece.rotation, face.normal)));
        }
        return mesh;
    }

private:
    // A face of a piece, whole. A top is checkered, but for gold and water,
    // and is lighter the higher each corner is.
    void add_whole(render::MeshData& mesh, world::Surface surface, bool top, Polygon face,
                   render::Vec3 out) const {
        const std::size_t before = mesh.vertices.size();
        add_face(mesh, std::move(face), out, side_color(surface));
        if (!top) {
            return;
        }
        for (std::size_t i = before; i < mesh.vertices.size(); ++i) {
            render::Vertex& corner = mesh.vertices[i];
            corner.color = top_color(surface, true, height(corner.position.y - low_));
            corner.checkered = surface != world::Surface::Gold && surface != world::Surface::Water;
        }
    }

    // How far up from the lowest ground to the highest something is.
    [[nodiscard]] float height(float metres_above_low) const {
        return metres_above_low / (high_ - low_);
    }

    world::Position from_;
    float low_ = 0.0F;
    float high_ = 1.0F;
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

std::vector<render::MeshData> piece_meshes(const std::vector<world::Piece>& pieces,
                                           world::Cell origin) {
    const Mesher mesher(origin, pieces);
    std::vector<render::MeshData> meshes;
    meshes.reserve(pieces.size());
    for (const world::Piece& piece : pieces) {
        meshes.push_back(mesher.mesh_of(piece));
    }
    return meshes;
}

} // namespace view
