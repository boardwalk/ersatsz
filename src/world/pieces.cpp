#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace world {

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
    const Vec3 size = to_metres(piece.size);
    if (piece.shape == Shape::Box) {
        return size.y;
    }
    if (piece.shape == Shape::Ground) {
        std::array<float, 4> corners{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            corners.at(corner) =
                static_cast<float>(piece.tops.at(corner)) / static_cast<float>(kStepsPerMetre);
        }
        return ridged_top(corners, x / size.x, z / size.z);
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
    const Vec3 size = to_metres(piece.size);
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

bool overlap(const Piece& a, const Piece& b) {
    const Cell a_high = a.low + a.size;
    const Cell b_high = b.low + b.size;
    return a.low.x < b_high.x && b.low.x < a_high.x && a.low.y < b_high.y && b.low.y < a_high.y &&
           a.low.z < b_high.z && b.low.z < a_high.z;
}

std::map<Cell, std::vector<Piece>> by_chunk(const std::vector<Piece>& pieces) {
    std::map<Cell, std::vector<Piece>> chunks;
    for (const Piece& piece : pieces) {
        chunks[chunk_of(piece.low)].push_back(piece);
    }
    return chunks;
}

} // namespace world
