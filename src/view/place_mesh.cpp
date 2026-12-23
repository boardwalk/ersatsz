#include "view/place_mesh.h"

#include "view/piece_mesh.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace view {

namespace {

// A rectangle of cells on a face's plane, along the two axes that are not
// the face's: from `low`, inclusive, to `high`, not.
struct Rect {
    std::array<std::int32_t, 2> low{};
    std::array<std::int32_t, 2> high{};
};

[[nodiscard]] std::int32_t along(world::Cell cell, int axis) {
    switch (axis) {
    case 0:
        return cell.x;
    case 1:
        return cell.y;
    default:
        return cell.z;
    }
}

// What is left of each of `rects` with `cut` taken out, in rectangles.
[[nodiscard]] std::vector<Rect> without(const std::vector<Rect>& rects, const Rect& cut) {
    std::vector<Rect> left;
    for (const Rect& rect : rects) {
        if (cut.high[0] <= rect.low[0] || rect.high[0] <= cut.low[0] ||
            cut.high[1] <= rect.low[1] || rect.high[1] <= cut.low[1]) {
            left.push_back(rect);
            continue;
        }
        // The whole of it along the first axis on either side of the cut,
        // then what is beside the cut along the second.
        Rect rest = rect;
        if (rest.low[0] < cut.low[0]) {
            left.push_back({.low = rest.low, .high = {cut.low[0], rest.high[1]}});
            rest.low[0] = cut.low[0];
        }
        if (cut.high[0] < rest.high[0]) {
            left.push_back({.low = {cut.high[0], rest.low[1]}, .high = rest.high});
            rest.high[0] = cut.high[0];
        }
        if (rest.low[1] < cut.low[1]) {
            left.push_back({.low = rest.low, .high = {rest.high[0], cut.low[1]}});
        }
        if (cut.high[1] < rest.high[1]) {
            left.push_back({.low = {rest.low[0], cut.high[1]}, .high = rest.high});
        }
    }
    return left;
}

// One side of a box of air: square to `axis`, on its low side or its high
// side.
struct Side {
    int axis = 0;
    bool high = false;
};

// The rectangle a box covers on a side's plane, along axes `u` and `v`.
[[nodiscard]] Rect across(const world::Box& box, int u, int v) {
    const std::int32_t low_u = along(box.low, u);
    const std::int32_t low_v = along(box.low, v);
    const std::int32_t high_u = low_u + along(box.size, u);
    const std::int32_t high_v = low_v + along(box.size, v);
    return {.low = {low_u, low_v}, .high = {high_u, high_v}};
}

// The parts of a side of `box` that are against something solid: what is
// beyond it in no box of `air`.
[[nodiscard]] std::vector<Rect> walled(const world::Box& box, Side side,
                                       const std::vector<const world::Box*>& air) {
    const int u = side.axis == 0 ? 1 : 0;
    const int v = side.axis == 2 ? 1 : 2;
    const std::int32_t plane =
        along(box.low, side.axis) + (side.high ? along(box.size, side.axis) : 0);
    std::vector<Rect> left = {across(box, u, v)};
    for (const world::Box* other : air) {
        const std::int32_t low = along(other->low, side.axis);
        const std::int32_t high = low + along(other->size, side.axis);
        // Whether it has the air just beyond the side.
        const bool beyond =
            side.high ? (low <= plane && plane < high) : (low < plane && plane <= high);
        if (!beyond) {
            continue;
        }
        left = without(left, across(*other, u, v));
        if (left.empty()) {
            break;
        }
    }
    return left;
}

// A corner of a rectangle on a side's plane, in cells.
[[nodiscard]] world::Cell corner_of(Side side, std::int32_t plane, std::int32_t at_u,
                                    std::int32_t at_v) {
    const int u = side.axis == 0 ? 1 : 0;
    const int v = side.axis == 2 ? 1 : 2;
    std::array<std::int32_t, 3> cell{};
    cell.at(static_cast<std::size_t>(side.axis)) = plane;
    cell.at(static_cast<std::size_t>(u)) = at_u;
    cell.at(static_cast<std::size_t>(v)) = at_v;
    return {cell[0], cell[1], cell[2]};
}

[[nodiscard]] render::Vec3 metres_from(world::Cell origin, world::Cell cell) {
    const world::Vec3 metres = world::convert_to_metres(cell - origin);
    return {metres.x, metres.y, metres.z};
}

// Whether a piece's bounds share space with a box of air.
[[nodiscard]] bool stands_in(const world::Piece& piece, const world::Box& box) {
    const world::Bounds bounds = world::get_bounds(piece);
    const world::Vec3 from = world::get_offset(world::make_position(box.low), bounds.low);
    const world::Vec3 size = world::convert_to_metres(box.size);
    constexpr float kTouching = 1.0e-3F;
    return from.x < size.x - kTouching && from.x + bounds.size.x > kTouching &&
           from.y < size.y - kTouching && from.y + bounds.size.y > kTouching &&
           from.z < size.z - kTouching && from.z + bounds.size.z > kTouching;
}

// The floor, and the four walls; not the roof.
constexpr std::array<Side, 5> kSides = {
    Side{.axis = 1, .high = false}, Side{.axis = 0, .high = false}, Side{.axis = 0, .high = true},
    Side{.axis = 2, .high = false}, Side{.axis = 2, .high = true},
};

// Adds to `mesh` the floors and walls of `space`'s air that are against
// something solid, facing in.
void add_hollow(render::MeshData& mesh, const world::Space& space,
                const std::vector<const world::Box*>& air, world::Cell origin) {
    const render::Color floor = ground_color(world::Surface::Stone, true);
    const render::Color wall = wall_color(world::Surface::Stone);
    for (const world::Box& box : space.boxes) {
        for (const Side side : kSides) {
            const std::int32_t plane =
                along(box.low, side.axis) + (side.high ? along(box.size, side.axis) : 0);
            std::array<float, 3> in{};
            in.at(static_cast<std::size_t>(side.axis)) = side.high ? -1.0F : 1.0F;
            const bool is_floor = side.axis == 1;
            for (const Rect& rect : walled(box, side, air)) {
                const std::size_t before = mesh.vertices.size();
                add_mesh_face(
                    mesh,
                    {
                        metres_from(origin, corner_of(side, plane, rect.low[0], rect.low[1])),
                        metres_from(origin, corner_of(side, plane, rect.high[0], rect.low[1])),
                        metres_from(origin, corner_of(side, plane, rect.high[0], rect.high[1])),
                        metres_from(origin, corner_of(side, plane, rect.low[0], rect.high[1])),
                    },
                    render::Vec3(in[0], in[1], in[2]), is_floor ? floor : wall);
                for (std::size_t i = before; is_floor && i < mesh.vertices.size(); ++i) {
                    mesh.vertices[i].checkered = true;
                }
            }
        }
    }
}

// The pieces of `level` that stand in `space`.
[[nodiscard]] std::vector<world::Piece> standing_in(const world::Level& level,
                                                    const world::Space& space) {
    std::vector<world::Piece> standing;
    for (const world::Piece& piece : level.pieces) {
        if (std::ranges::any_of(space.boxes,
                                [&](const world::Box& box) { return stands_in(piece, box); })) {
            standing.push_back(piece);
        }
    }
    return standing;
}

void append(render::MeshData& to, const render::MeshData& from) {
    const auto first = static_cast<std::uint32_t>(to.vertices.size());
    to.vertices.insert(to.vertices.end(), from.vertices.begin(), from.vertices.end());
    for (const std::uint32_t index : from.indices) {
        to.indices.push_back(first + index);
    }
}

} // namespace

std::vector<render::MeshData> place_meshes(const world::Level& level, world::Cell origin) {
    // Every box of air: each place's, the open hollows' and the open air's.
    std::vector<const world::Box*> air;
    for (const world::Space& space : level.spaces) {
        for (const world::Box& box : space.boxes) {
            air.push_back(&box);
        }
    }
    for (const world::Box& box : level.sky.boxes) {
        air.push_back(&box);
    }
    const std::size_t roofed = level.spaces.size() - level.open_space_count;
    std::vector<render::MeshData> meshes(roofed);
    for (std::size_t place = 0; place < roofed; ++place) {
        const world::Space& space = level.spaces[place];
        add_hollow(meshes[place], space, air, origin);
        for (const render::MeshData& piece : piece_meshes(standing_in(level, space), origin)) {
            append(meshes[place], piece);
        }
    }
    return meshes;
}

} // namespace view
