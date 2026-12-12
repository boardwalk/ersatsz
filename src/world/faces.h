#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <vector>

// The flat faces of pieces: where they are and which way they look.
namespace world {

// A rectangle of cells in a plane square to the grid: from (u0, v0) up to
// (u1, v1).
struct Rect {
    std::int32_t u0;
    std::int32_t v0;
    std::int32_t u1;
    std::int32_t v1;

    constexpr Rect(std::int32_t u0_, std::int32_t v0_, std::int32_t u1_, std::int32_t v1_)
        : u0(u0_), v0(v0_), u1(u1_), v1(v1_) {}
};

// A face that is a whole rectangle square to the grid. It looks along one
// axis, 0 for x, 1 for y, 2 for z, towards higher numbers or lower, and lies
// at `at` cells along it. Across the face, u and v are the other two axes: z
// and y for a face that looks along x, x and z along y, x and y along z.
struct Flat {
    int axis;
    bool forward;
    std::int32_t at;
    Rect rect;

    constexpr Flat(int axis_, bool forward_, std::int32_t at_, Rect rect_)
        : axis(axis_), forward(forward_), at(at_), rect(rect_) {}
};

// The cell corner at (u, v) on a face.
[[nodiscard]] Cell corner(const Flat& flat, std::int32_t u, std::int32_t v);

// The flat faces of a piece that are whole rectangles. A box has six. A ramp
// has two: its bottom, and its high side. A block of ground has its bottom.
[[nodiscard]] std::vector<Flat> flats_of(const Piece& piece);

} // namespace world
