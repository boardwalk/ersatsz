#include "world/faces.h"

#include <array>

namespace world {

Cell corner(const Flat& flat, std::int32_t u, std::int32_t v) {
    if (flat.axis == 0) {
        return {flat.at, v, u};
    }
    return flat.axis == 1 ? Cell(u, flat.at, v) : Cell(u, v, flat.at);
}

namespace {

// The six faces of a box, each looking out of it.
std::array<Flat, 6> faces_of(const Box& box) {
    const Cell a = box.low;
    const Cell b = box.low + box.size;
    return {
        Flat(0, false, a.x, {a.z, a.y, b.z, b.y}), Flat(0, true, b.x, {a.z, a.y, b.z, b.y}),
        Flat(1, false, a.y, {a.x, a.z, b.x, b.z}), Flat(1, true, b.y, {a.x, a.z, b.x, b.z}),
        Flat(2, false, a.z, {a.x, a.y, b.x, b.y}), Flat(2, true, b.z, {a.x, a.y, b.x, b.y}),
    };
}

} // namespace

std::vector<Flat> flats_of(const Piece& piece) {
    // West, east, down, up, north, south.
    const std::array<Flat, 6> faces = faces_of({.low = piece.low, .size = piece.size});
    if (piece.shape == Shape::Box) {
        return {faces.begin(), faces.end()};
    }
    if (piece.shape == Shape::Ground) {
        return {faces[2]};
    }
    switch (piece.high) {
    case Side::East:
        return {faces[2], faces[1]};
    case Side::South:
        return {faces[2], faces[5]};
    case Side::West:
        return {faces[2], faces[0]};
    case Side::North:
        break;
    }
    return {faces[2], faces[4]};
}

} // namespace world
