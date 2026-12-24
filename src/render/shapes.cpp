#include "render/shapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace render {

namespace {

constexpr int kSegments = 32; // around
constexpr int kRings = 16;    // must be even, to have one at the equator

// A sphere, cut at the equator and pulled apart by 2 * half_height.
MeshData make_rounded(float radius, float half_height) {
    MeshData mesh;
    const auto add_row = [&mesh, radius](int ring, float lift) {
        const float polar = std::numbers::pi_v<float> * static_cast<float>(ring) / kRings;
        for (int segment = 0; segment <= kSegments; ++segment) {
            const float around =
                2.0F * std::numbers::pi_v<float> * static_cast<float>(segment) / kSegments;
            const Vec3 out(std::sin(polar) * std::cos(around), std::cos(polar),
                           std::sin(polar) * std::sin(around));
            mesh.vertices.push_back({
                .position = (out * radius) + Vec3(0.0F, lift, 0.0F),
                .normal = out,
                .color = {},
                .far_height = 0.0F,
                .far_normal = {},
                .far_color = {},
            });
        }
    };
    int rows = 0;
    for (int ring = 0; ring <= kRings / 2; ++ring, ++rows) {
        add_row(ring, half_height);
    }
    for (int ring = kRings / 2; ring <= kRings; ++ring, ++rows) {
        add_row(ring, -half_height);
    }

    const auto index = [](int row, int segment) {
        return static_cast<std::uint32_t>((row * (kSegments + 1)) + segment);
    };
    for (int row = 0; row + 1 < rows; ++row) {
        for (int segment = 0; segment < kSegments; ++segment) {
            const std::uint32_t a = index(row, segment);
            const std::uint32_t b = index(row + 1, segment);
            const std::uint32_t c = index(row + 1, segment + 1);
            const std::uint32_t d = index(row, segment + 1);
            mesh.indices.insert(mesh.indices.end(), {a, d, c, a, c, b});
        }
    }
    return mesh;
}

} // namespace

MeshData make_cube() {
    struct Face {
        Vec3 normal;
        Vec3 right; // right x up = normal
        Vec3 up;
    };
    constexpr std::array kFaces = {
        Face{.normal = {1.0F, 0.0F, 0.0F}, .right = {0.0F, 1.0F, 0.0F}, .up = {0.0F, 0.0F, 1.0F}},
        Face{.normal = {-1.0F, 0.0F, 0.0F}, .right = {0.0F, 0.0F, 1.0F}, .up = {0.0F, 1.0F, 0.0F}},
        Face{.normal = {0.0F, 1.0F, 0.0F}, .right = {0.0F, 0.0F, 1.0F}, .up = {1.0F, 0.0F, 0.0F}},
        Face{.normal = {0.0F, -1.0F, 0.0F}, .right = {1.0F, 0.0F, 0.0F}, .up = {0.0F, 0.0F, 1.0F}},
        Face{.normal = {0.0F, 0.0F, 1.0F}, .right = {1.0F, 0.0F, 0.0F}, .up = {0.0F, 1.0F, 0.0F}},
        Face{.normal = {0.0F, 0.0F, -1.0F}, .right = {0.0F, 1.0F, 0.0F}, .up = {1.0F, 0.0F, 0.0F}},
    };
    MeshData mesh;
    for (const Face& face : kFaces) {
        const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({
            .position = face.normal - face.right - face.up,
            .normal = face.normal,
            .color = {},
            .far_height = 0.0F,
            .far_normal = {},
            .far_color = {},
        });
        mesh.vertices.push_back({
            .position = face.normal + face.right - face.up,
            .normal = face.normal,
            .color = {},
            .far_height = 0.0F,
            .far_normal = {},
            .far_color = {},
        });
        mesh.vertices.push_back({
            .position = face.normal + face.right + face.up,
            .normal = face.normal,
            .color = {},
            .far_height = 0.0F,
            .far_normal = {},
            .far_color = {},
        });
        mesh.vertices.push_back({
            .position = face.normal - face.right + face.up,
            .normal = face.normal,
            .color = {},
            .far_height = 0.0F,
            .far_normal = {},
            .far_color = {},
        });
        mesh.indices.insert(mesh.indices.end(),
                            {first, first + 1, first + 2, first, first + 2, first + 3});
    }
    return mesh;
}

MeshData make_sphere() {
    return make_rounded(1.0F, 0.0F);
}

MeshData make_capsule(float radius, float half_height) {
    return make_rounded(radius, half_height);
}

MeshData make_edges(std::span<const Vec3> triangles) {
    // Corners closer than this are the same.
    constexpr float kGrid = 1.0F / 1024.0F;
    using Key = std::array<std::int64_t, 3>;
    const auto get_key = [](Vec3 at) {
        return Key{
            std::llround(at.x / kGrid),
            std::llround(at.y / kGrid),
            std::llround(at.z / kGrid),
        };
    };
    struct Edge {
        Vec3 from;
        Vec3 to;
        Vec3 normal;
        bool is_drawn = true;
    };
    std::map<std::pair<Key, Key>, Edge> edges;
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3) {
        const std::array corners = {triangles[first], triangles[first + 1], triangles[first + 2]};
        const Vec3 across = compute_cross(corners[1] - corners[0], corners[2] - corners[0]);
        if (compute_dot(across, across) <= 0.0F) {
            continue;
        }
        const Vec3 normal = normalize(across);
        for (std::size_t i = 0; i < 3; ++i) {
            const Vec3 from = corners.at(i);
            const Vec3 to = corners.at((i + 1) % 3);
            const auto [found, is_new] =
                edges.try_emplace(std::minmax({get_key(from), get_key(to)}),
                                  Edge{.from = from, .to = to, .normal = normal});
            if (!is_new) {
                constexpr float kFlat = 0.9999F;
                found->second.is_drawn = compute_dot(found->second.normal, normal) < kFlat;
            }
        }
    }
    std::vector<Vec3> ends;
    for (const auto& [key, edge] : edges) {
        if (edge.is_drawn) {
            ends.push_back(edge.from);
            ends.push_back(edge.to);
        }
    }
    return make_lines(ends);
}

MeshData make_lines(std::span<const Vec3> ends) {
    MeshData mesh;
    for (const Vec3 end : ends) {
        mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
        mesh.vertices.push_back({
            .position = end,
            .normal = Vec3(0.0F, 1.0F, 0.0F),
            .color = {},
            .far_height = end.y,
            .far_normal = {},
            .far_color = {},
        });
    }
    return mesh;
}

} // namespace render
