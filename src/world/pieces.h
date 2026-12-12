#pragma once

#include "world/position.h"

#include <cstdint>
#include <map>
#include <vector>

// What the world is built from: pieces placed on the grid.
//
// A piece takes up a box of whole cells, and that is all the grid knows about
// it. What it looks like and what can be stood on or bumped into is the
// piece's own shape, which need not fill its box. So far there are two shapes,
// both worked out from the box alone; shapes that come from models will be a
// third, placed the same way.
namespace world {

enum class Shape : std::uint8_t {
    Box,  // fills its space
    Ramp, // a wedge: level with the bottom of its space on one side, the top on the other
};

enum class Side : std::uint8_t { East, South, West, North };

// What the top of a piece is made of.
enum class Surface : std::uint8_t { Stone, Gold, Grass };

struct Piece {
    Shape shape = Shape::Box;
    Surface surface = Surface::Stone;
    Side high = Side::East; // the side a ramp is highest on; a box ignores it
    Cell low;               // the lowest corner of the space it takes up
    Cell size;              // how many cells that space is along x, y and z
};

// How high the top of a piece is above the bottom of its space, over a point
// x metres east and z metres south of its lowest corner.
[[nodiscard]] float top_at(const Piece& piece, float x, float z);

// The corners of a piece's shape, in metres from its lowest corner. The shape
// is the solid these points enclose. What a piece looks like and what it
// collides as are both made from these, so the two cannot disagree.
[[nodiscard]] std::vector<Vec3> corners(const Piece& piece);

// Whether the spaces two pieces take up share any cell.
[[nodiscard]] bool overlap(const Piece& a, const Piece& b);

// Pieces are handled in groups: all those whose lowest corner is in the same
// chunk, a cube of this many cells a side (16 m). Chunks are named by their
// lowest cell.
constexpr std::int32_t kChunkCells = 32;

constexpr Cell chunk_of(Cell cell) {
    return {floor_divide(cell.x, kChunkCells) * kChunkCells,
            floor_divide(cell.y, kChunkCells) * kChunkCells,
            floor_divide(cell.z, kChunkCells) * kChunkCells};
}

// The pieces sorted into chunks, chunks in order, pieces in the order given.
[[nodiscard]] std::map<Cell, std::vector<Piece>> by_chunk(const std::vector<Piece>& pieces);

} // namespace world
