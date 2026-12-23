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

// A rectangle in the plane of a side. `high` is not included.
struct Rect {
    std::array<std::int32_t, 2> low{};
    std::array<std::int32_t, 2> high{};
};

[[nodiscard]] std::int32_t get_coordinate(world::Cell cell, int axis) {
    switch (axis) {
    case 0:
        return cell.x;
    case 1:
        return cell.y;
    default:
        return cell.z;
    }
}

// Returns the rest as smaller rectangles.
[[nodiscard]] std::vector<Rect> subtract(const std::vector<Rect>& rects, const Rect& cut) {
    std::vector<Rect> remaining;
    for (const Rect& rect : rects) {
        if (cut.high[0] <= rect.low[0] || rect.high[0] <= cut.low[0] ||
            cut.high[1] <= rect.low[1] || rect.high[1] <= cut.low[1]) {
            remaining.push_back(rect);
            continue;
        }
        Rect rest = rect;
        if (rest.low[0] < cut.low[0]) {
            remaining.push_back({.low = rest.low, .high = {cut.low[0], rest.high[1]}});
            rest.low[0] = cut.low[0];
        }
        if (cut.high[0] < rest.high[0]) {
            remaining.push_back({.low = {cut.high[0], rest.low[1]}, .high = rest.high});
            rest.high[0] = cut.high[0];
        }
        if (rest.low[1] < cut.low[1]) {
            remaining.push_back({.low = rest.low, .high = {rest.high[0], cut.low[1]}});
        }
        if (cut.high[1] < rest.high[1]) {
            remaining.push_back({.low = {rest.low[0], cut.high[1]}, .high = rest.high});
        }
    }
    return remaining;
}

// A side of a box, at right angles to the axis.
struct Side {
    int axis = 0;
    bool high = false;
};

[[nodiscard]] Rect get_rect(const world::Box& box, int u, int v) {
    const std::int32_t low_u = get_coordinate(box.low, u);
    const std::int32_t low_v = get_coordinate(box.low, v);
    const std::int32_t high_u = low_u + get_coordinate(box.size, u);
    const std::int32_t high_v = low_v + get_coordinate(box.size, v);
    return {.low = {low_u, low_v}, .high = {high_u, high_v}};
}

// Returns the parts of a side with no air behind them.
[[nodiscard]] std::vector<Rect> find_solid_parts(const world::Box& box, Side side,
                                                 const std::vector<const world::Box*>& air) {
    const int u = side.axis == 0 ? 1 : 0;
    const int v = side.axis == 2 ? 1 : 2;
    const std::int32_t plane =
        get_coordinate(box.low, side.axis) + (side.high ? get_coordinate(box.size, side.axis) : 0);
    std::vector<Rect> remaining = {get_rect(box, u, v)};
    for (const world::Box* other : air) {
        const std::int32_t low = get_coordinate(other->low, side.axis);
        const std::int32_t high = low + get_coordinate(other->size, side.axis);
        const bool beyond =
            side.high ? (low <= plane && plane < high) : (low < plane && plane <= high);
        if (!beyond) {
            continue;
        }
        remaining = subtract(remaining, get_rect(*other, u, v));
        if (remaining.empty()) {
            break;
        }
    }
    return remaining;
}

[[nodiscard]] world::Cell get_corner(Side side, std::int32_t plane, std::int32_t at_u,
                                     std::int32_t at_v) {
    const int u = side.axis == 0 ? 1 : 0;
    const int v = side.axis == 2 ? 1 : 2;
    std::array<std::int32_t, 3> cell{};
    cell.at(static_cast<std::size_t>(side.axis)) = plane;
    cell.at(static_cast<std::size_t>(u)) = at_u;
    cell.at(static_cast<std::size_t>(v)) = at_v;
    return {cell[0], cell[1], cell[2]};
}

[[nodiscard]] render::Vec3 get_offset_in_metres(world::Cell origin, world::Cell cell) {
    const world::Vec3 metres = world::convert_to_metres(cell - origin);
    return {metres.x, metres.y, metres.z};
}

[[nodiscard]] bool is_inside(const world::Piece& piece, const world::Box& box) {
    const world::Bounds bounds = world::get_bounds(piece);
    const world::Vec3 from = world::get_offset(world::make_position(box.low), bounds.low);
    const world::Vec3 size = world::convert_to_metres(box.size);
    constexpr float kTouching = 1.0e-3F;
    return from.x < size.x - kTouching && from.x + bounds.size.x > kTouching &&
           from.y < size.y - kTouching && from.y + bounds.size.y > kTouching &&
           from.z < size.z - kTouching && from.z + bounds.size.z > kTouching;
}

// The floor and four walls.
constexpr std::array<Side, 5> kSides = {
    Side{.axis = 1, .high = false}, Side{.axis = 0, .high = false}, Side{.axis = 0, .high = true},
    Side{.axis = 2, .high = false}, Side{.axis = 2, .high = true},
};

void add_hollow(render::MeshData& mesh, const world::Space& space,
                const std::vector<const world::Box*>& air, world::Cell origin) {
    const render::Color floor = get_ground_color(world::Surface::Stone, true);
    const render::Color wall = get_wall_color(world::Surface::Stone);
    for (const world::Box& box : space.boxes) {
        for (const Side side : kSides) {
            const std::int32_t plane = get_coordinate(box.low, side.axis) +
                                       (side.high ? get_coordinate(box.size, side.axis) : 0);
            std::array<float, 3> in{};
            in.at(static_cast<std::size_t>(side.axis)) = side.high ? -1.0F : 1.0F;
            const bool is_floor = side.axis == 1;
            for (const Rect& rect : find_solid_parts(box, side, air)) {
                const std::size_t before = mesh.vertices.size();
                add_mesh_face(mesh,
                              {
                                  get_offset_in_metres(
                                      origin, get_corner(side, plane, rect.low[0], rect.low[1])),
                                  get_offset_in_metres(
                                      origin, get_corner(side, plane, rect.high[0], rect.low[1])),
                                  get_offset_in_metres(
                                      origin, get_corner(side, plane, rect.high[0], rect.high[1])),
                                  get_offset_in_metres(
                                      origin, get_corner(side, plane, rect.low[0], rect.high[1])),
                              },
                              render::Vec3(in[0], in[1], in[2]), is_floor ? floor : wall);
                for (std::size_t i = before; is_floor && i < mesh.vertices.size(); ++i) {
                    mesh.vertices[i].checkered = true;
                }
            }
        }
    }
}

[[nodiscard]] std::vector<world::Piece> find_pieces_inside(const world::Level& level,
                                                           const world::Space& space) {
    std::vector<world::Piece> standing;
    for (const world::Piece& piece : level.pieces) {
        if (std::ranges::any_of(space.boxes,
                                [&](const world::Box& box) { return is_inside(piece, box); })) {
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

std::vector<render::MeshData> make_place_meshes(const world::Level& level, world::Cell origin) {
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
        for (const render::MeshData& piece :
             make_piece_meshes(find_pieces_inside(level, space), origin)) {
            append(meshes[place], piece);
        }
    }
    return meshes;
}

} // namespace view
