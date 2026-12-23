#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace world {

namespace {

// Multiply by the rows first and then divide, so that quarter turns are exact.
struct RotationMatrix {
    std::array<std::array<float, 3>, 3> rows{};
    float divisor = 1.0F;
};

RotationMatrix make_matrix(Rotation rotation) {
    const std::int64_t x = rotation.x;
    const std::int64_t y = rotation.y;
    const std::int64_t z = rotation.z;
    const std::int64_t w = rotation.w;
    const std::int64_t length = (x * x) + (y * y) + (z * z) + (w * w);
    if (length == 0) {
        return {
            .rows = {{{1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}}},
            .divisor = 1.0F,
        };
    }
    const auto as_float = [](std::int64_t value) { return static_cast<float>(value); };
    RotationMatrix matrix;
    matrix.rows[0] = {
        as_float((w * w) + (x * x) - (y * y) - (z * z)),
        as_float(2 * ((x * y) - (w * z))),
        as_float(2 * ((x * z) + (w * y))),
    };
    matrix.rows[1] = {
        as_float(2 * ((x * y) + (w * z))),
        as_float((w * w) - (x * x) + (y * y) - (z * z)),
        as_float(2 * ((y * z) - (w * x))),
    };
    matrix.rows[2] = {
        as_float(2 * ((x * z) - (w * y))),
        as_float(2 * ((y * z) + (w * x))),
        as_float((w * w) - (x * x) - (y * y) + (z * z)),
    };
    matrix.divisor = as_float(length);
    return matrix;
}

// North-west, north-east, south-west, south-east.
std::array<Vec3, 4> get_base_corners(const Piece& piece) {
    return {
        Vec3(0.0F, 0.0F, 0.0F),
        Vec3(piece.size.x, 0.0F, 0.0F),
        Vec3(0.0F, 0.0F, piece.size.z),
        Vec3(piece.size.x, 0.0F, piece.size.z),
    };
}

} // namespace

Vec3 rotate(Rotation rotation, Vec3 point) {
    if (rotation == Rotation{}) {
        return point;
    }
    const RotationMatrix matrix = make_matrix(rotation);
    const auto multiply_row = [&](std::size_t row) {
        return ((matrix.rows.at(row)[0] * point.x) + (matrix.rows.at(row)[1] * point.y) +
                (matrix.rows.at(row)[2] * point.z)) /
               matrix.divisor;
    };
    return {multiply_row(0), multiply_row(1), multiply_row(2)};
}

Vec3 rotate_back(Rotation rotation, Vec3 point) {
    return rotate({.x = -rotation.x, .y = -rotation.y, .z = -rotation.z, .w = rotation.w}, point);
}

Piece make_grid_piece(Shape shape, const Box& cells, Surface surface, Side high_side) {
    return {
        .shape = shape,
        .surface = surface,
        .high_side = high_side,
        .position = make_position(cells.low),
        .rotation = {},
        .size = convert_to_metres(cells.size),
        .corner_heights = {},
    };
}

Piece make_ground_piece(const Box& cells, const std::array<std::uint16_t, 4>& heights,
                        Surface surface) {
    Piece piece = make_grid_piece(Shape::Ground, cells, surface);
    for (std::size_t corner = 0; corner < 4; ++corner) {
        piece.corner_heights.at(corner) =
            static_cast<float>(heights.at(corner)) / static_cast<float>(kStepsPerMetre);
    }
    return piece;
}

float interpolate_top(const std::array<float, 4>& corners, float u, float v) {
    const float nw = corners[0];
    const float ne = corners[1];
    const float sw = corners[2];
    const float se = corners[3];
    // Each expression is the plane of one triangle. Along a ridge, the lower
    // one is the surface.
    if (nw + se >= ne + sw) {
        return std::min(nw + ((ne - nw) * u) + ((se - ne) * v),
                        nw + ((sw - nw) * v) + ((se - sw) * u));
    }
    return std::min(nw + ((ne - nw) * u) + ((sw - nw) * v),
                    se + ((sw - se) * (1.0F - u)) + ((ne - se) * (1.0F - v)));
}

float get_top_height(const Piece& piece, float x, float z) {
    const Vec3 size = piece.size;
    if (piece.shape == Shape::Box) {
        return size.y;
    }

    if (piece.shape == Shape::Ground) {
        return interpolate_top(piece.corner_heights, x / size.x, z / size.z);
    }
    switch (piece.high_side) {
    case Side::East:
        return size.y * (x / size.x);
    case Side::West:
        return size.y * (1.0F - (x / size.x));
    case Side::South:
        return size.y * (z / size.z);
    case Side::North:
        break;
    }
    return size.y * (1.0F - (z / size.z));
}

std::vector<Vec3> get_corners(const Piece& piece) {
    const Vec3 size = piece.size;
    std::vector<Vec3> points;
    for (const float z : {0.0F, size.z}) {
        for (const float x : {0.0F, size.x}) {
            points.emplace_back(x, 0.0F, z);
            const float top = get_top_height(piece, x, z);
            if (top > 0.0F) {
                points.emplace_back(x, top, z);
            }
        }
    }
    return points;
}

std::vector<Face> get_faces(const Piece& piece) {
    const std::array<Vec3, 4> bottom = get_base_corners(piece);
    std::array<Vec3, 4> top = bottom;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        top.at(corner).y = get_top_height(piece, bottom.at(corner).x, bottom.at(corner).z);
    }
    std::vector<Face> faces;
    faces.push_back(
        {.corners = {bottom[0], bottom[1], bottom[3], bottom[2]}, .normal = {0.0F, -1.0F, 0.0F}});
    // West, east, north, south. Corners with no height are left out, and so
    // are sides without an area.
    const std::array<std::array<std::size_t, 2>, 4> sides = {{{0, 2}, {1, 3}, {0, 1}, {2, 3}}};
    const std::array normals = {
        Vec3(-1.0F, 0.0F, 0.0F),
        Vec3(1.0F, 0.0F, 0.0F),
        Vec3(0.0F, 0.0F, -1.0F),
        Vec3(0.0F, 0.0F, 1.0F),
    };
    for (std::size_t side = 0; side < sides.size(); ++side) {
        const std::size_t first = sides.at(side)[0];
        const std::size_t second = sides.at(side)[1];
        Face face{.corners = {bottom.at(first), bottom.at(second)}, .normal = normals.at(side)};
        if (top.at(second).y > 0.0F) {
            face.corners.push_back(top.at(second));
        }
        if (top.at(first).y > 0.0F) {
            face.corners.push_back(top.at(first));
        }
        if (face.corners.size() > 2) {
            faces.push_back(std::move(face));
        }
    }
    const Vec3 up(0.0F, 1.0F, 0.0F);
    if (piece.shape != Shape::Ground) {
        faces.push_back(
            {.corners = {top[0], top[2], top[3], top[1]}, .normal = up, .is_top = true});
        return faces;
    }
    // Must split the same way as interpolate_top().
    const bool ridge_nw_se = piece.corner_heights[0] + piece.corner_heights[3] >=
                             piece.corner_heights[1] + piece.corner_heights[2];
    const std::array<std::array<std::size_t, 3>, 2> triangles =
        ridge_nw_se ? std::array<std::array<std::size_t, 3>, 2>{{{0, 2, 3}, {0, 3, 1}}}
                    : std::array<std::array<std::size_t, 3>, 2>{{{0, 2, 1}, {1, 2, 3}}};
    for (const std::array<std::size_t, 3>& triangle : triangles) {
        faces.push_back({
            .corners = {top.at(triangle[0]), top.at(triangle[1]), top.at(triangle[2])},
            .normal = up,
            .is_top = true,
        });
    }
    return faces;
}

Bounds get_bounds(const Piece& piece) {
    if (piece.rotation == Rotation{}) {
        return {.low = piece.position, .size = piece.size};
    }
    Vec3 low;
    Vec3 high;
    for (const float x : {0.0F, piece.size.x}) {
        for (const float y : {0.0F, piece.size.y}) {
            for (const float z : {0.0F, piece.size.z}) {
                const Vec3 corner = rotate(piece.rotation, {x, y, z});
                low = {std::min(low.x, corner.x), std::min(low.y, corner.y),
                       std::min(low.z, corner.z)};
                high = {std::max(high.x, corner.x), std::max(high.y, corner.y),
                        std::max(high.z, corner.z)};
            }
        }
    }
    return {.low = add_offset(piece.position, low), .size = high - low};
}

bool is_inside(const Piece& piece, const Position& point) {
    const Vec3 local = rotate_back(piece.rotation, get_offset(piece.position, point));
    return local.x >= 0.0F && local.x < piece.size.x && local.z >= 0.0F && local.z < piece.size.z &&
           local.y >= 0.0F && local.y < get_top_height(piece, local.x, local.z);
}

bool is_overlapping(const Piece& a, const Piece& b) {
    const Bounds a_bounds = get_bounds(a);
    const Bounds b_bounds = get_bounds(b);
    const Vec3 offset = get_offset(a_bounds.low, b_bounds.low);
    return offset.x < a_bounds.size.x && -offset.x < b_bounds.size.x &&
           offset.y < a_bounds.size.y && -offset.y < b_bounds.size.y &&
           offset.z < a_bounds.size.z && -offset.z < b_bounds.size.z;
}

std::map<Cell, std::vector<Piece>> split_by_chunk(const std::vector<Piece>& pieces) {
    std::map<Cell, std::vector<Piece>> chunks;
    for (const Piece& piece : pieces) {
        chunks[get_chunk(get_cell(get_bounds(piece).low))].push_back(piece);
    }
    return chunks;
}

} // namespace world
