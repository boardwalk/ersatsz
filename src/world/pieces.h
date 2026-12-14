#pragma once

#include "world/position.h"

#include <array>
#include <cstdint>
#include <map>
#include <vector>

// What the world is built from: pieces, each a shape put somewhere and turned
// some way.
//
// A piece is a solid shape of its own, and may be put anywhere, turned any
// way, and may overlap other pieces. What it looks like and what can be stood
// on or bumped into are both made from its shape. So far there are three
// shapes, all worked out from a size and a few numbers; shapes that come from
// models will be another, placed the same way.
//
// There is a grid, of cells half a metre on a side, and it is for building
// with: things made a whole number of cells big and put on cells' corners fit
// together, and their sizes can be read off. `on_grid` makes such a piece.
// Nothing about a piece needs it.
namespace world {

enum class Shape : std::uint8_t {
    Box,  // fills its size
    Ramp, // a wedge: level with its bottom on one side, as high as its size on the other
    // A block of ground: its top has a height of its own at each of its four
    // corners. Blocks side by side that agree on the heights of the corners
    // they share make one unbroken surface, whatever way it slopes.
    Ground,
};

enum class Side : std::uint8_t { East, South, West, North };

// What the top of a piece is made of.
enum class Surface : std::uint8_t { Stone, Gold, Grass, Water, Snow };

// Heights that are finer than a cell are counted in steps: this many to a
// metre. Whole numbers, so that every machine has the same ground, and a
// power of two, so that a float holds them exactly.
constexpr std::int32_t kStepsPerMetre = 256;
constexpr std::int32_t kStepsPerCell = kStepsPerMetre / kCellsPerMetre;

// How something is turned: the turn that the quaternion (x, y, z, w) is,
// once it is made one long. Whole numbers, any that are not all nothing, so
// that every machine has the same turn; turning is done with them as they
// are, which is exact for anything turned by quarters. (0, 0, 0, 1) is no
// turn, and (0, 1, 0, 1) is a quarter turn about the upright, east to north.
struct Turn {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;
    std::int32_t w = 1;

    friend constexpr bool operator==(const Turn&, const Turn&) = default;
};

// A direction or a point measured from where a turn is made about, turned;
// and turned back.
[[nodiscard]] Vec3 turned(Turn turn, Vec3 point);
[[nodiscard]] Vec3 turned_back(Turn turn, Vec3 point);

struct Piece {
    Shape shape = Shape::Box;
    Surface surface = Surface::Stone;
    Side high = Side::East; // the side of its own shape a ramp is highest on; a box ignores it
    // Where it is: where the lowest corner of its shape is put, and how the
    // shape is turned about that corner.
    Position at;
    Turn turn;
    // How big its shape is before it is turned, in metres: east, up and
    // south.
    Vec3 size;
    // For ground: how high the top is above the bottom at each corner, in
    // metres: north-west, north-east, south-west, south-east. None is higher
    // than the size.
    std::array<float, 4> tops{};
};

// A piece on the grid: one that takes up a box of whole cells, with a ramp's
// high side as given.
[[nodiscard]] Piece on_grid(Shape shape, const Box& cells, Surface surface = Surface::Stone,
                            Side high = Side::East);

// A block of ground on the grid, with the heights of its top in steps above
// its bottom: north-west, north-east, south-west, south-east.
[[nodiscard]] Piece ground_on_grid(const Box& cells, const std::array<std::uint16_t, 4>& tops,
                                   Surface surface);

// What follows is in a piece's own measure: metres east, up and south of the
// lowest corner of its shape, before it is turned.

// How high the top of a piece is above its bottom, over a point of its own.
//
// The top of a block of ground is two flat triangles that meet along one of
// its diagonals: whichever makes a ridge of the join and not a valley. That
// way the block is the solid that its corners enclose, like every piece.
[[nodiscard]] float top_at(const Piece& piece, float x, float z);

// How high a top like a block of ground's is, given how high it is at each
// corner: north-west, north-east, south-west, south-east. `u` is how much of
// the way east across it the point is, and `v` how much of the way south.
[[nodiscard]] float ridged_top(const std::array<float, 4>& corners, float u, float v);

// The corners of a piece's shape. The shape is the solid these points
// enclose. What a piece looks like and what it collides as are both made
// from these, so the two cannot disagree.
[[nodiscard]] std::vector<Vec3> corners(const Piece& piece);

// A flat face of a piece's shape: its corners in order round its edge, the
// way it looks out, and whether it is the shape's top.
struct Face {
    std::vector<Vec3> corners;
    Vec3 out;
    bool top = false;
};

// The faces of a piece's shape, which close it all round.
[[nodiscard]] std::vector<Face> faces(const Piece& piece);

// And in the world's measure.

// Where a point of a piece's own is once the piece is turned, in metres from
// where the piece is.
[[nodiscard]] inline Vec3 placed(const Piece& piece, Vec3 own) {
    return turned(piece.turn, own);
}

// A box square to the world that a piece is wholly inside: the smallest that
// holds the box of its size, turned.
struct Bounds {
    Position low;
    Vec3 size;
};
[[nodiscard]] Bounds bounds(const Piece& piece);

// Whether a point is in the solid of a piece.
[[nodiscard]] bool inside(const Piece& piece, const Position& point);

// Whether the bounds of two pieces share any space. Touching is not sharing.
[[nodiscard]] bool overlap(const Piece& a, const Piece& b);

// Pieces are handled in groups: all those whose bounds have their lowest
// corner in the same chunk, a cube of this many cells a side (16 m). Chunks
// are named by their lowest cell.
constexpr std::int32_t kChunkCells = 32;

constexpr Cell chunk_of(Cell cell) {
    return {floor_divide(cell.x, kChunkCells) * kChunkCells,
            floor_divide(cell.y, kChunkCells) * kChunkCells,
            floor_divide(cell.z, kChunkCells) * kChunkCells};
}

// The pieces sorted into chunks, chunks in order, pieces in the order given.
[[nodiscard]] std::map<Cell, std::vector<Piece>> by_chunk(const std::vector<Piece>& pieces);

} // namespace world
