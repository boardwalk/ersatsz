#include "world/pieces.h"

namespace world {

float top_at(const Piece& piece, float x, float z) {
    const Vec3 size = to_metres(piece.size);
    if (piece.shape == Shape::Box) {
        return size.y;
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
