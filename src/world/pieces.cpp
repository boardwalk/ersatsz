#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace world {

namespace {

// A turn as the numbers that turn a point: nine to multiply by, and one to
// divide by after.
struct Turning {
    std::array<std::array<float, 3>, 3> by{};
    float over = 1.0F;
};

Turning turning(Turn turn) {
    const std::int64_t x = turn.x;
    const std::int64_t y = turn.y;
    const std::int64_t z = turn.z;
    const std::int64_t w = turn.w;
    const std::int64_t length = (x * x) + (y * y) + (z * z) + (w * w);
    if (length == 0) {
        return {.by = {{{1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}}}, .over = 1.0F};
    }
    const auto as_float = [](std::int64_t value) { return static_cast<float>(value); };
    Turning made;
    made.by[0] = {
        as_float((w * w) + (x * x) - (y * y) - (z * z)),
        as_float(2 * ((x * y) - (w * z))),
        as_float(2 * ((x * z) + (w * y))),
    };
    made.by[1] = {
        as_float(2 * ((x * y) + (w * z))),
        as_float((w * w) - (x * x) + (y * y) - (z * z)),
        as_float(2 * ((y * z) - (w * x))),
    };
    made.by[2] = {
        as_float(2 * ((x * z) - (w * y))),
        as_float(2 * ((y * z) + (w * x))),
        as_float((w * w) - (x * x) - (y * y) + (z * z)),
    };
    made.over = as_float(length);
    return made;
}

// The four corners of a piece's own box, seen from above: north-west,
// north-east, south-west, south-east.
std::array<Vec3, 4> floor_corners(const Piece& piece) {
    return {
        Vec3(0.0F, 0.0F, 0.0F),
        Vec3(piece.size.x, 0.0F, 0.0F),
        Vec3(0.0F, 0.0F, piece.size.z),
        Vec3(piece.size.x, 0.0F, piece.size.z),
    };
}

} // namespace

Vec3 turned(Turn turn, Vec3 point) {
    if (turn == Turn{}) {
        return point;
    }
    const Turning with = turning(turn);
    const auto along = [&](std::size_t row) {
        return ((with.by.at(row)[0] * point.x) + (with.by.at(row)[1] * point.y) +
                (with.by.at(row)[2] * point.z)) /
               with.over;
    };
    return {along(0), along(1), along(2)};
}

Vec3 turned_back(Turn turn, Vec3 point) {
    return turned({.x = -turn.x, .y = -turn.y, .z = -turn.z, .w = turn.w}, point);
}

Piece on_grid(Shape shape, const Box& cells, Surface surface, Side high) {
    return {
        .shape = shape,
        .surface = surface,
        .high = high,
        .at = position_of(cells.low),
        .turn = {},
        .size = to_metres(cells.size),
        .tops = {},
    };
}

Piece ground_on_grid(const Box& cells, const std::array<std::uint16_t, 4>& tops, Surface surface) {
    Piece piece = on_grid(Shape::Ground, cells, surface);
    for (std::size_t corner = 0; corner < 4; ++corner) {
        piece.tops.at(corner) =
            static_cast<float>(tops.at(corner)) / static_cast<float>(kStepsPerMetre);
    }
    return piece;
}

float ridged_top(const std::array<float, 4>& corners, float u, float v) {
    const float nw = corners[0];
    const float ne = corners[1];
    const float sw = corners[2];
    const float se = corners[3];
    // Each triangle's flat carried on over the whole block. Along a ridge,
    // the top is whichever of the two is lower.
    if (nw + se >= ne + sw) {
        return std::min(nw + ((ne - nw) * u) + ((se - ne) * v),
                        nw + ((sw - nw) * v) + ((se - sw) * u));
    }
    return std::min(nw + ((ne - nw) * u) + ((sw - nw) * v),
                    se + ((sw - se) * (1.0F - u)) + ((ne - se) * (1.0F - v)));
}

float top_at(const Piece& piece, float x, float z) {
    const Vec3 size = piece.size;
    if (piece.shape == Shape::Box) {
        return size.y;
    }

    if (piece.shape == Shape::Ground) {
        return ridged_top(piece.tops, x / size.x, z / size.z);
    }
    switch (piece.high) {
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

std::vector<Vec3> corners(const Piece& piece) {
    const Vec3 size = piece.size;
    std::vector<Vec3> points;
    // The four corners of the bottom, and above each the top, where the top
    // is not down at the bottom.
    for (const float z : {0.0F, size.z}) {
        for (const float x : {0.0F, size.x}) {
            points.emplace_back(x, 0.0F, z);
            const float top = top_at(piece, x, z);
            if (top > 0.0F) {
                points.emplace_back(x, top, z);
            }
        }
    }
    return points;
}

std::vector<Face> faces(const Piece& piece) {
    const std::array<Vec3, 4> low = floor_corners(piece);
    std::array<Vec3, 4> high = low;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        high.at(corner).y = top_at(piece, low.at(corner).x, low.at(corner).z);
    }
    std::vector<Face> found;
    found.push_back({.corners = {low[0], low[1], low[3], low[2]}, .out = {0.0F, -1.0F, 0.0F}});
    // West, east, north, south: each from one bottom corner to the next and
    // back along the top, leaving out a top corner that is down at the
    // bottom. A side with no height to it is no face.
    const std::array<std::array<std::size_t, 2>, 4> sides = {{{0, 2}, {1, 3}, {0, 1}, {2, 3}}};
    const std::array out = {
        Vec3(-1.0F, 0.0F, 0.0F),
        Vec3(1.0F, 0.0F, 0.0F),
        Vec3(0.0F, 0.0F, -1.0F),
        Vec3(0.0F, 0.0F, 1.0F),
    };
    for (std::size_t side = 0; side < sides.size(); ++side) {
        const std::size_t a = sides.at(side)[0];
        const std::size_t b = sides.at(side)[1];
        Face face{.corners = {low.at(a), low.at(b)}, .out = out.at(side)};
        if (high.at(b).y > 0.0F) {
            face.corners.push_back(high.at(b));
        }
        if (high.at(a).y > 0.0F) {
            face.corners.push_back(high.at(a));
        }
        if (face.corners.size() > 2) {
            found.push_back(std::move(face));
        }
    }
    const Vec3 up(0.0F, 1.0F, 0.0F);
    if (piece.shape != Shape::Ground) {
        // A box's top and a ramp's are flat.
        found.push_back({.corners = {high[0], high[2], high[3], high[1]}, .out = up, .top = true});
        return found;
    }
    // The top of a block of ground is divided along the diagonal that makes
    // a ridge, as top_at has it.
    const bool ridge_nw_se = piece.tops[0] + piece.tops[3] >= piece.tops[1] + piece.tops[2];
    const std::array<std::array<std::size_t, 3>, 2> triangles =
        ridge_nw_se ? std::array<std::array<std::size_t, 3>, 2>{{{0, 2, 3}, {0, 3, 1}}}
                    : std::array<std::array<std::size_t, 3>, 2>{{{0, 2, 1}, {1, 2, 3}}};
    for (const std::array<std::size_t, 3>& triangle : triangles) {
        found.push_back({
            .corners = {high.at(triangle[0]), high.at(triangle[1]), high.at(triangle[2])},
            .out = up,
            .top = true,
        });
    }
    return found;
}

Bounds bounds(const Piece& piece) {
    if (piece.turn == Turn{}) {
        return {.low = piece.at, .size = piece.size};
    }
    Vec3 low;
    Vec3 high;
    for (const float x : {0.0F, piece.size.x}) {
        for (const float y : {0.0F, piece.size.y}) {
            for (const float z : {0.0F, piece.size.z}) {
                const Vec3 corner = placed(piece, {x, y, z});
                low = {std::min(low.x, corner.x), std::min(low.y, corner.y),
                       std::min(low.z, corner.z)};
                high = {std::max(high.x, corner.x), std::max(high.y, corner.y),
                        std::max(high.z, corner.z)};
            }
        }
    }
    return {.low = moved(piece.at, low), .size = high - low};
}

bool inside(const Piece& piece, const Position& point) {
    const Vec3 own = turned_back(piece.turn, from_to(piece.at, point));
    return own.x >= 0.0F && own.x < piece.size.x && own.z >= 0.0F && own.z < piece.size.z &&
           own.y >= 0.0F && own.y < top_at(piece, own.x, own.z);
}

bool overlap(const Piece& a, const Piece& b) {
    const Bounds first = bounds(a);
    const Bounds second = bounds(b);
    const Vec3 apart = from_to(first.low, second.low);
    return apart.x < first.size.x && -apart.x < second.size.x && apart.y < first.size.y &&
           -apart.y < second.size.y && apart.z < first.size.z && -apart.z < second.size.z;
}

std::map<Cell, std::vector<Piece>> by_chunk(const std::vector<Piece>& pieces) {
    std::map<Cell, std::vector<Piece>> chunks;
    for (const Piece& piece : pieces) {
        chunks[chunk_of(cell_of(bounds(piece).low))].push_back(piece);
    }
    return chunks;
}

} // namespace world
