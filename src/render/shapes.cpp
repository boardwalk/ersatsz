#include "render/shapes.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace render {

namespace {

constexpr int kSegments = 32; // around
constexpr int kRings = 16;    // from pole to pole; even, so one ring is the equator

// Rows of vertices from the top pole to the bottom one, each row a circle.
// Rows above the equator are raised by half_height and rows below lowered by
// it, with the equator in both groups, which leaves a straight wall between.
MeshData rounded(float radius, float half_height) {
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

MeshData cube() {
    struct Face {
        Vec3 normal;
        Vec3 right; // right x up = normal, so the corners below run counter-clockwise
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

MeshData sphere() {
    return rounded(1.0F, 0.0F);
}

MeshData capsule(float radius, float half_height) {
    return rounded(radius, half_height);
}

} // namespace render
