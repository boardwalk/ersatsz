#pragma once

#include "world/position.h"

#include <array>
#include <cstdint>
#include <map>
#include <vector>

// The pieces that the world is built of. docs/world.md explains them.
namespace world {

// A ramp rises from nothing on one side to its full height on the other.
// Ground has a height for each corner.
enum class Shape : std::uint8_t {
    Box,
    Ramp,
    Ground,
};

enum class Side : std::uint8_t { East, South, West, North };

enum class Surface : std::uint8_t { Stone, Gold, Grass, Water, Snow };

// For fine heights. A power of two, so that floats hold them exactly.
constexpr std::int32_t kStepsPerMetre = 256;
constexpr std::int32_t kStepsPerCell = kStepsPerMetre / kCellsPerMetre;

// A quaternion that need not have length one. (0, 1, 0, 1) is a quarter turn
// from east to north.
struct Rotation {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;
    std::int32_t w = 1;

    friend constexpr bool operator==(const Rotation&, const Rotation&) = default;
};

[[nodiscard]] Vec3 rotate(Rotation rotation, Vec3 point);
[[nodiscard]] Vec3 rotate_back(Rotation rotation, Vec3 point);

struct Piece {
    Shape shape = Shape::Box;
    Surface surface = Surface::Stone;
    Side high_side = Side::East; // only for ramps
    // The lowest corner of the shape, which it is also rotated around.
    Position position;
    Rotation rotation;
    Vec3 size; // before the rotation
    // Only for ground: north-west, north-east, south-west, south-east. In
    // metres above the bottom.
    std::array<float, 4> corner_heights{};
};

[[nodiscard]] Piece make_grid_piece(Shape shape, const Box& cells, Surface surface = Surface::Stone,
                                    Side high_side = Side::East);

// The heights are in steps above the bottom, in the same order as
// `corner_heights`.
[[nodiscard]] Piece make_ground_piece(const Box& cells, const std::array<std::uint16_t, 4>& heights,
                                      Surface surface);

// Takes a point relative to the lowest corner, before the rotation, as do the
// corners and faces below.
[[nodiscard]] float get_top_height(const Piece& piece, float x, float z);

// `u` goes from 0 in the west to 1 in the east, and `v` from north to south.
[[nodiscard]] float interpolate_top(const std::array<float, 4>& corners, float u, float v);

// The shape is the convex hull of these.
[[nodiscard]] std::vector<Vec3> get_corners(const Piece& piece);

struct Face {
    std::vector<Vec3> corners; // in order around the edge
    Vec3 normal;
    bool is_top = false;
};

[[nodiscard]] std::vector<Face> get_faces(const Piece& piece);

struct Bounds {
    Position low;
    Vec3 size;
};
[[nodiscard]] Bounds get_bounds(const Piece& piece);

[[nodiscard]] bool is_inside(const Piece& piece, const Position& point);

// Compares only the bounds.
[[nodiscard]] bool is_overlapping(const Piece& a, const Piece& b);

constexpr std::int32_t kChunkCells = 32; // 16 m

constexpr Cell get_chunk(Cell cell) { // the lowest cell of the chunk
    return {divide_down(cell.x, kChunkCells) * kChunkCells,
            divide_down(cell.y, kChunkCells) * kChunkCells,
            divide_down(cell.z, kChunkCells) * kChunkCells};
}

[[nodiscard]] std::map<Cell, std::vector<Piece>> split_by_chunk(const std::vector<Piece>& pieces);

} // namespace world
