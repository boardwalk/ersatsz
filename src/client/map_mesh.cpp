#include "client/land_mesh.h"
#include "client/piece_mesh.h"
#include "world/beds.h"
#include "world/land.h"
#include "world/land_cut.h"
#include "world/map_land.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// What is drawn of the land of a map: see world/land_cut.h. A square that no
// wall crosses is one slope, and a square that one does cross is drawn in
// parts, each the ground of the terrace it belongs to, with the wall
// standing upright between them on the line where the bed of rock ends.
namespace client {

namespace {

// Corners are numbered as a piece's are: north-west, north-east, south-west,
// south-east.
constexpr std::array<std::array<std::int32_t, 2>, 4> kCorner = {{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};

float metres(std::int64_t steps) {
    return static_cast<float>(steps) / static_cast<float>(world::kStepsPerMetre);
}

// The ground of a patch in blocks of one size, with the ground one block
// beyond it all round: how high the ground of any terrace is at each corner,
// and which way up.
class Sheet {
public:
    Sheet(const world::MapLand& map, std::int32_t x, std::int32_t z, std::int32_t blocks,
          std::int32_t block)
        : map_(&map), beds_(map.bedding(block)), blocks_(blocks), block_(block),
          sheet_(world::land_corners(map, x - block, z - block, (blocks + 2) * block,
                                     (blocks + 2) * block, block)) {
        ways_up_.reserve(static_cast<std::size_t>(blocks + 1) *
                         static_cast<std::size_t>(blocks + 1));
        for (std::int32_t i = 0; i <= blocks; ++i) {
            for (std::int32_t j = 0; j <= blocks; ++j) {
                ways_up_.push_back(slope(i, j, ground(i, j).terrace));
            }
        }
    }

    [[nodiscard]] const world::MapLand::Ground& ground(std::int32_t i, std::int32_t j) const {
        return sheet_
            .grounds[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(blocks_ + 3)) +
                     static_cast<std::size_t>(j + 1)];
    }

    // Whether the beds of the rock are in blocks of this size at all.
    [[nodiscard]] bool bedded() const {
        return sheet_.grounds.front().beds;
    }
    [[nodiscard]] const world::Bedding& beds() const {
        return beds_;
    }
    [[nodiscard]] std::int32_t block() const {
        return block_;
    }

    // How high the ground of a terrace is at a corner, in steps and in
    // metres above the sea.
    [[nodiscard]] std::int32_t steps(std::int32_t i, std::int32_t j, world::Terrace terrace) const {
        return world::terrace_top(*map_, beds_, ground(i, j), terrace);
    }
    [[nodiscard]] float height(std::int32_t i, std::int32_t j, world::Terrace terrace) const {
        return metres(steps(i, j, terrace));
    }

    // Which way up the ground of a terrace is at a corner of the patch. It
    // goes by that terrace's ground at the corners either side, each way,
    // and not by how the ground is cut into triangles, so that two meshes of
    // the same ground agree about it where they meet; and by one terrace
    // alone, so that light falls on the ground at the top of a wall as it
    // does on the rest of that ground.
    [[nodiscard]] render::Vec3 way_up(std::int32_t i, std::int32_t j,
                                      world::Terrace terrace) const {
        if (!bedded() || ground(i, j).terrace == terrace) {
            return ways_up_[(static_cast<std::size_t>(i) * static_cast<std::size_t>(blocks_ + 1)) +
                            static_cast<std::size_t>(j)];
        }
        return slope(i, j, terrace);
    }

private:
    [[nodiscard]] render::Vec3 slope(std::int32_t i, std::int32_t j, world::Terrace terrace) const {
        const float run = 2.0F * static_cast<float>(block_) * world::kCellSize;
        return render::normalize({
            (height(i - 1, j, terrace) - height(i + 1, j, terrace)) / run,
            1.0F,
            (height(i, j - 1, terrace) - height(i, j + 1, terrace)) / run,
        });
    }

    const world::MapLand* map_;
    world::Bedding beds_;
    std::int32_t blocks_;
    std::int32_t block_;
    world::LandSheet sheet_;
    std::vector<render::Vec3> ways_up_;
};

// A corner of a face that is being added to the mesh: where it is, which way
// up, and how high and which way up it is in the far form of the mesh.
struct Point {
    render::Vec3 position;
    render::Vec3 normal;
    float far_height = 0.0F;
    render::Vec3 far_normal;
    // How far east and south of its place it is in the far form, in blocks
    // of twice the size.
    float far_east = 0.0F;
    float far_south = 0.0F;
};

// What a corner is part of, which says what it turns into far off: the
// ground of a terrace; and, for a corner on the line of an edge, which edge,
// and whether the corner is at the top of the wall there or at its foot.
struct Part {
    world::Terrace terrace;
    const world::BedEdge* edge = nullptr;
    bool top = false;
};

class MapSurface {
public:
    MapSurface(const LandPatch& patch, world::Cell origin)
        : patch_(patch), origin_(origin), map_(*patch.land.map),
          across_(std::int64_t{patch.block} * world::kStepsPerCell),
          fine_(map_, patch.x, patch.z, patch.blocks, patch.block) {
        if (patch.far_form) {
            // The same ground in blocks twice the size: what the patch turns
            // into far off.
            coarse_.emplace(map_, patch.x, patch.z, patch.blocks / 2, 2 * patch.block);
        }
        if (patch.hollows && fine_.bedded()) {
            rises_.reserve(static_cast<std::size_t>(patch.blocks + 1) *
                           static_cast<std::size_t>(patch.blocks + 1));
            for (std::int32_t i = 0; i <= patch.blocks; ++i) {
                for (std::int32_t j = 0; j <= patch.blocks; ++j) {
                    rises_.push_back(world::bed_rise(fine_.ground(i - 1, j), fine_.ground(i + 1, j),
                                                     fine_.ground(i, j - 1),
                                                     fine_.ground(i, j + 1)));
                }
            }
        }
    }

    [[nodiscard]] render::MeshData mesh() {
        for (std::int32_t i = 0; i < patch_.blocks; ++i) {
            for (std::int32_t j = 0; j < patch_.blocks; ++j) {
                add_square(i, j);
            }
        }
        return std::move(mesh_);
    }

private:
    // The far form of the ground of a terrace at a place.
    struct Far {
        float height = 0.0F;
        render::Vec3 normal;
        float east = 0.0F;
        float south = 0.0F;
    };

    [[nodiscard]] std::int64_t rise(std::int32_t i, std::int32_t j) const {
        return rises_.empty() ? 0
                              : rises_[(static_cast<std::size_t>(i) *
                                        static_cast<std::size_t>(patch_.blocks + 1)) +
                                       static_cast<std::size_t>(j)];
    }

    // How high the mesh is measured from.
    [[nodiscard]] float lift() const {
        return static_cast<float>(origin_.y) * world::kCellSize;
    }

    // Where a place is in the mesh: so many steps east and south of the
    // patch's corner, at a height in steps above the sea.
    [[nodiscard]] render::Vec3 position(std::int64_t x, std::int64_t z, float height) const {
        const world::Vec3 from = world::to_metres(world::Cell(patch_.x, 0, patch_.z) -
                                                  world::Cell(origin_.x, 0, origin_.z));
        return {from.x + metres(x), height - lift(), from.z + metres(z)};
    }

    // One of the blocks of twice the size that a wall crosses: where its
    // walls run, and the parts it is cut into, which are what is drawn of
    // it.
    struct Bigger {
        world::SquareWalls walls;
        world::CutSquare cut;
    };

    // That for one of those blocks: nothing if no wall crosses it.
    [[nodiscard]] Bigger* walls(const Sheet& coarse, std::int32_t k, std::int32_t l) {
        const std::size_t at =
            (static_cast<std::size_t>(k) * static_cast<std::size_t>(patch_.blocks / 2)) +
            static_cast<std::size_t>(l);
        if (walls_.empty()) {
            walls_.resize(static_cast<std::size_t>(patch_.blocks / 2) *
                          static_cast<std::size_t>(patch_.blocks / 2));
            known_.resize(walls_.size());
        }
        if (!known_[at]) {
            world::LandSquare square{.corners = {}, .rise = {}, .block = coarse.block()};
            for (std::size_t corner = 0; corner < 4; ++corner) {
                square.corners.at(corner) =
                    &coarse.ground(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1]);
            }
            if (world::may_be_cut(square, false)) {
                walls_[at].emplace(Bigger{
                    .walls = world::SquareWalls(map_, square),
                    .cut = world::cut_square(map_, square, false),
                });
            }
            known_[at] = true;
        }
        std::optional<Bigger>& found = walls_[at];
        return found.has_value() ? &found.value() : nullptr;
    }

    // How high the ground of a terrace is at a place on a cut block, in
    // metres above the sea, as the block's parts have it: nothing if no part
    // of that terrace is there. A place on a side of the block goes by the
    // two corners of a part that it lies between on that side, the lesser
    // first: so the block the other side of it, which has the same corners
    // there, says exactly the same.
    [[nodiscard]] std::optional<float> drawn_height(const world::CutSquare& cut,
                                                    const world::CutPlace& place) const {
        const auto across = static_cast<std::int32_t>(2 * across_);
        const bool on_x = place.x == 0 || place.x == across;
        const bool on_z = place.z == 0 || place.z == across;
        const auto steps = static_cast<double>(world::kStepsPerMetre);
        for (const world::CutPart& part : cut.parts) {
            if (part.terrace != place.terrace) {
                continue;
            }
            if (on_x || on_z) {
                if (const std::optional<double> top = on_side(part, place, on_x)) {
                    return static_cast<float>(*top / steps);
                }
                continue;
            }
            if (const std::optional<world::CutHeights> at = world::heights_at(
                    part, static_cast<float>(place.x), static_cast<float>(place.z))) {
                return at->top / static_cast<float>(world::kStepsPerMetre);
            }
        }
        return std::nullopt;
    }

    // How high the ground of a terrace is at a place on a side of a block
    // that is all one slope, in metres above the sea: nothing if the place
    // is not on a side. Worked out as for a cut block, between the two
    // corners of the side, so that a block that is cut and one beside it
    // that is not say exactly the same of the side between them.
    [[nodiscard]] std::optional<float> slope_side_height(const Sheet& coarse, std::int32_t k,
                                                         std::int32_t l,
                                                         const world::CutPlace& place) const {
        const auto across = static_cast<std::int32_t>(2 * across_);
        const bool on_x = place.x == 0 || place.x == across;
        const bool on_z = place.z == 0 || place.z == across;
        if (!on_x && !on_z) {
            return std::nullopt;
        }
        // The two corners of the side, the lesser first, and how far along
        // it the place is.
        const std::int32_t east = on_x && place.x != 0 ? 1 : 0;
        const std::int32_t south = !on_x && place.z != 0 ? 1 : 0;
        const std::int32_t low = coarse.steps(k + east, l + south, place.terrace);
        const std::int32_t high =
            coarse.steps(k + (on_x ? east : 1), l + (on_x ? 1 : south), place.terrace);
        const std::int32_t at = on_x ? place.z : place.x;
        const double top = static_cast<double>(low) +
                           ((static_cast<double>(high - low) * static_cast<double>(at)) /
                            static_cast<double>(across));
        return static_cast<float>(top / static_cast<double>(world::kStepsPerMetre));
    }

    // How high a part's ground is at a place on a side of its block, in
    // steps, if the place is between two corners of the part that are next
    // to each other and both on that side. `along_z` is whether the side
    // runs north and south.
    [[nodiscard]] static std::optional<double> on_side(const world::CutPart& part,
                                                       const world::CutPlace& place, bool along_z) {
        const auto fixed = [&](const world::CutNode& node) { return along_z ? node.x : node.z; };
        const auto along = [&](const world::CutNode& node) { return along_z ? node.z : node.x; };
        const std::int32_t line = along_z ? place.x : place.z;
        const std::int32_t at = along_z ? place.z : place.x;
        for (std::size_t i = 0; i < part.nodes.size(); ++i) {
            const world::CutNode* low = &part.nodes[i];
            const world::CutNode* high = &part.nodes[(i + 1) % part.nodes.size()];
            if (fixed(*low) != line || fixed(*high) != line) {
                continue;
            }
            if (along(*low) > along(*high)) {
                std::swap(low, high);
            }
            if (at < along(*low) || at > along(*high)) {
                continue;
            }
            if (along(*low) == along(*high)) {
                return static_cast<double>(low->top);
            }
            return static_cast<double>(low->top) +
                   ((static_cast<double>(high->top - low->top) *
                     static_cast<double>(at - along(*low))) /
                    static_cast<double>(along(*high) - along(*low)));
        }
        return std::nullopt;
    }

    // The far form of a corner: where the ground in blocks twice the size
    // has what the corner is part of. That may be a little way off from
    // where the corner is, because the walls of the bigger blocks do not run
    // quite where these do: see world::SquareWalls. The place is in steps
    // east and south of the patch's corner.
    [[nodiscard]] Far far(const Sheet& coarse, std::int64_t x, std::int64_t z, const Part& part) {
        const std::int64_t across = 2 * across_;
        const std::int32_t squares = patch_.blocks / 2;
        // The bigger block the place is in: on the patch's far edges, the
        // last.
        const auto k = static_cast<std::int32_t>(std::min<std::int64_t>(x / across, squares - 1));
        const auto l = static_cast<std::int32_t>(std::min<std::int64_t>(z / across, squares - 1));
        world::CutPlace place{
            .x = static_cast<std::int32_t>(x - (k * across)),
            .z = static_cast<std::int32_t>(z - (l * across)),
            .terrace = {},
        };
        const std::int32_t from_x = place.x;
        const std::int32_t from_z = place.z;
        // How high the bigger block's own ground of that terrace is there,
        // if the block is cut: its parts are not quite the terrace's sheet,
        // where a wall or a bend is.
        std::optional<float> drawn;
        if (coarse.bedded()) {
            if (Bigger* bigger = walls(coarse, k, l)) {
                place = part.edge != nullptr
                            ? bigger->walls.nearest(place.x, place.z, *part.edge, part.top)
                            : bigger->walls.nearest(place.x, place.z, part.terrace);
                drawn = drawn_height(bigger->cut, place);
            } else {
                place.terrace = coarse.ground(k, l).terrace;
            }
        }
        if (!drawn) {
            drawn = slope_side_height(coarse, k, l, place);
        }
        const float u = static_cast<float>(place.x) / static_cast<float>(across);
        const float v = static_cast<float>(place.z) / static_cast<float>(across);
        std::array<float, 4> heights{};
        std::array<render::Vec3, 4> ways_up;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            heights.at(corner) =
                coarse.height(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1], place.terrace);
            ways_up.at(corner) =
                coarse.way_up(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1], place.terrace);
        }
        const render::Vec3 north = ways_up[0] + ((ways_up[1] - ways_up[0]) * u);
        const render::Vec3 south = ways_up[2] + ((ways_up[3] - ways_up[2]) * u);
        return {
            .height = drawn.value_or(world::ridged_top(heights, u, v)),
            .normal = render::normalize(north + ((south - north) * v)),
            .east = static_cast<float>(place.x - from_x) / static_cast<float>(across),
            .south = static_cast<float>(place.z - from_z) / static_cast<float>(across),
        };
    }

    // The colour of the top of a terrace in the block twice the size that a
    // block is in.
    [[nodiscard]] render::Color far_color(const Sheet& coarse, std::int32_t i, std::int32_t j,
                                          world::Terrace terrace) const {
        const std::int32_t k = i / 2;
        const std::int32_t l = j / 2;
        world::Terrace on;
        if (coarse.bedded()) {
            std::array<world::Terrace, 4> among;
            for (std::size_t corner = 0; corner < 4; ++corner) {
                among.at(corner) =
                    coarse.ground(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1]).terrace;
            }
            const auto [low, high] = std::ranges::minmax_element(among);
            on = std::clamp(coarse.beds().small ? terrace : world::Terrace{.great = terrace.great},
                            *low, *high);
        }
        std::array<std::int32_t, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) =
                coarse.steps(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1], on);
        }
        const std::int32_t block = coarse.block();
        const bool light =
            (world::floor_divide(patch_.x, block) + k + world::floor_divide(patch_.z, block) + l) %
                2 ==
            0;
        return ground_color(world::ground_surface(tops, block), light);
    }

    // A corner: so many steps east and south of the patch's corner, at a
    // height in metres, facing `normal`, and part of `part`.
    [[nodiscard]] Point point(std::int64_t x, std::int64_t z, float height, render::Vec3 normal,
                              const Part& part) {
        Point found{
            .position = position(x, z, height),
            .normal = normal,
            .far_height = 0.0F,
            .far_normal = {},
        };
        if (coarse_) {
            const Far form = far(*coarse_, x, z, part);
            found.far_height = form.height - lift();
            found.far_normal = form.normal;
            found.far_east = form.east;
            found.far_south = form.south;
        }
        return found;
    }

    // One corner of the mesh. A mesh with no far form is its own far form.
    void add_corner(const Point& point, render::Color color, render::Color far_color) {
        mesh_.vertices.push_back({
            .position = point.position,
            .normal = point.normal,
            .color = color,
            .far_height = coarse_ ? point.far_height : point.position.y,
            .far_normal = coarse_ ? point.far_normal : point.normal,
            .far_color = coarse_ ? far_color : color,
            .far_east = point.far_east,
            .far_south = point.far_south,
        });
    }

    // A flat face with these corners in order round its edge, either way
    // round, seen from the side that `out` points to, and lit as facing that
    // way exactly. Far off it is the same, unless it is given a colour for
    // then: with one, it is lit far off as its corners say.
    void add_face(std::vector<Point> corners, render::Vec3 out, render::Color color,
                  std::optional<render::Color> far_color = std::nullopt) {
        if (corners.size() < 3) {
            return;
        }
        render::Vec3 across;
        for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
            across = across + render::cross(corners.at(i).position - corners.at(0).position,
                                            corners.at(i + 1).position - corners.at(0).position);
        }
        if (render::dot(across, across) <= 0.0F) {
            return;
        }
        render::Vec3 normal = render::normalize(across);
        if (render::dot(normal, out) < 0.0F) {
            std::reverse(corners.begin() + 1, corners.end());
            normal = normal * -1.0F;
        }
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (Point& corner : corners) {
            corner.normal = normal;
            if (!far_color) {
                corner.far_normal = normal;
            }
            add_corner(corner, color, far_color.value_or(color));
        }
        for (std::uint32_t i = 2; i < corners.size(); ++i) {
            mesh_.indices.insert(mesh_.indices.end(), {first, first + i - 1, first + i});
        }
    }

    void add_square(std::int32_t i, std::int32_t j) {
        if (world::in_hole(patch_.land, patch_.x + (i * patch_.block),
                           patch_.z + (j * patch_.block), patch_.block)) {
            return;
        }
        world::LandSquare square{.corners = {}, .rise = {}, .block = patch_.block};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t at_i = i + kCorner.at(corner)[0];
            const std::int32_t at_j = j + kCorner.at(corner)[1];
            square.corners.at(corner) = &fine_.ground(at_i, at_j);
            square.rise.at(corner) = rise(at_i, at_j);
        }
        const bool light = (world::floor_divide(patch_.x, patch_.block) + i +
                            world::floor_divide(patch_.z, patch_.block) + j) %
                               2 ==
                           0;
        if (!world::may_be_cut(square, patch_.hollows)) {
            add_slope(i, j, light);
            return;
        }
        const world::CutSquare cut = world::cut_square(map_, square, patch_.hollows);
        for (const world::CutPart& part : cut.parts) {
            add_part(i, j, cut, part, light);
        }
        for (const world::CutWall& wall : cut.walls) {
            add_wall(i, j, cut, wall);
        }
    }

    // A square that is all one slope: four triangles round its middle, which
    // is as high as the diagonal that makes a ridge of it is there. That is
    // the same surface as two triangles divided along that diagonal, which
    // is what a block of ground is. Four, because in the far form the
    // diagonal may be the other one.
    void add_slope(std::int32_t i, std::int32_t j, bool light) {
        const world::Terrace terrace = fine_.ground(i, j).terrace;
        std::array<std::int32_t, 4> steps{};
        std::array<render::Vec3, 4> ways_up;
        render::Vec3 middle_up;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t at_i = i + kCorner.at(corner)[0];
            const std::int32_t at_j = j + kCorner.at(corner)[1];
            steps.at(corner) = fine_.steps(at_i, at_j, fine_.ground(at_i, at_j).terrace);
            ways_up.at(corner) = fine_.way_up(at_i, at_j, fine_.ground(at_i, at_j).terrace);
            middle_up = middle_up + ways_up.at(corner);
        }
        const render::Color color = ground_color(world::ground_surface(steps, patch_.block), light);
        const render::Color far_top = coarse_ ? far_color(*coarse_, i, j, terrace) : color;
        const bool ridge_nw_se = steps[0] + steps[3] >= steps[1] + steps[2];
        const float middle = metres(ridge_nw_se ? steps[0] + steps[3] : steps[1] + steps[2]) * 0.5F;
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (std::size_t corner = 0; corner < 4; ++corner) {
            add_corner(point((i + kCorner.at(corner)[0]) * across_,
                             (j + kCorner.at(corner)[1]) * across_, metres(steps.at(corner)),
                             ways_up.at(corner), {.terrace = terrace}),
                       color, far_top);
        }
        add_corner(point((i * across_) + (across_ / 2), (j * across_) + (across_ / 2), middle,
                         render::normalize(middle_up), {.terrace = terrace}),
                   color, far_top);
        // Counter-clockwise seen from above, with x east and z south.
        for (const std::uint32_t corner : {0U, 4U, 1U, 1U, 4U, 3U, 3U, 4U, 2U, 2U, 4U, 0U}) {
            mesh_.indices.push_back(first + corner);
        }
    }

    // A part of a cut square: its ground, and under it the floor and the
    // roof of a hollow if it has one.
    void add_part(std::int32_t i, std::int32_t j, const world::CutSquare& cut,
                  const world::CutPart& part, bool light) {
        std::array<render::Vec3, 4> ways_up;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            ways_up.at(corner) =
                fine_.way_up(i + kCorner.at(corner)[0], j + kCorner.at(corner)[1], part.terrace);
        }
        const render::Color color = ground_color(part.surface, light);
        const render::Color far_top = coarse_ ? far_color(*coarse_, i, j, part.terrace) : color;
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        std::vector<Point> floor;
        std::vector<Point> roof;
        for (const world::CutNode& node : part.nodes) {
            const std::int64_t x = (i * across_) + node.x;
            const std::int64_t z = (j * across_) + node.z;
            const float u = static_cast<float>(node.x) / static_cast<float>(across_);
            const float v = static_cast<float>(node.z) / static_cast<float>(across_);
            const render::Vec3 north = ways_up[0] + ((ways_up[1] - ways_up[0]) * u);
            const render::Vec3 south = ways_up[2] + ((ways_up[3] - ways_up[2]) * u);
            // On the line of an edge the ground is at the top of the wall,
            // if this is the terrace above it, or at its foot; and where
            // there is no wall, only a bend, both are the foot.
            Part top{.terrace = part.terrace};
            Part under{.terrace = part.under};
            if (node.edge >= 0) {
                const world::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
                if (edge.above == part.terrace) {
                    top = {.terrace = part.terrace, .edge = &edge, .top = edge.lip != edge.foot};
                    under = {.terrace = part.under, .edge = &edge, .top = false};
                } else if (edge.below == part.terrace) {
                    top = {.terrace = part.terrace, .edge = &edge, .top = false};
                }
            }
            add_corner(point(x, z, metres(node.top),
                             render::normalize(north + ((south - north) * v)), top),
                       color, far_top);
            if (part.hollow) {
                // Far off there is no hollow: its floor and its roof are
                // both the ground of the terrace below, behind the wall.
                floor.push_back(point(x, z, metres(node.floor), {}, under));
                roof.push_back(point(x, z, metres(node.roof), {}, under));
            }
        }
        for (std::uint32_t k = 2; k < part.nodes.size(); ++k) {
            mesh_.indices.insert(mesh_.indices.end(), {first, first + k - 1, first + k});
        }
        // Where the bigger blocks have no wall here, the floor far off lies
        // in the ground: so it is coloured and lit as that ground is.
        add_face(std::move(floor), {0.0F, 1.0F, 0.0F}, ground_color(world::Surface::Stone, light),
                 far_top);
        add_face(std::move(roof), {0.0F, -1.0F, 0.0F}, wall_color(world::Surface::Stone));
    }

    // The wall of a bed, or the back of a hollow. Far off its bottom and its
    // top are where the bigger blocks have the foot and the top of the same
    // wall: and if they have no such wall, it has no height. A wall may have
    // no height here and some far off, so it is always four corners, and
    // which way it faces goes by the line it stands on.
    void add_wall(std::int32_t i, std::int32_t j, const world::CutSquare& cut,
                  const world::CutWall& wall) {
        const world::BedEdge* edge =
            wall.edge >= 0 ? &cut.edges[static_cast<std::size_t>(wall.edge)] : nullptr;
        const auto at = [&](std::size_t end, std::int32_t height, world::Terrace on, bool top) {
            return point((i * across_) + wall.x.at(end), (j * across_) + wall.z.at(end),
                         metres(height), {}, {.terrace = on, .edge = edge, .top = top});
        };
        // Its corners go round it from the bottom of its first end. Where
        // it is divided at an end, that place is one of them, and far off
        // it is at the wall's foot, with the roof of the hollow that ends
        // there.
        std::vector<Point> corners = {
            at(0, wall.low[0], wall.low_on, false),
            at(1, wall.low[1], wall.low_on, false),
        };
        std::size_t from = 0;
        if (wall.divided[1] != wall.low[1]) {
            from = corners.size();
            corners.push_back(at(1, wall.divided[1], wall.low_on, false));
        }
        corners.push_back(at(1, wall.high[1], wall.high_on, true));
        const std::size_t top_of_first = corners.size();
        corners.push_back(at(0, wall.high[0], wall.high_on, true));
        if (wall.divided[0] != wall.low[0]) {
            from = corners.size();
            corners.push_back(at(0, wall.divided[0], wall.low_on, false));
        }
        // Far off its top may be a hair over its bottom, or even under it,
        // where the bigger block's two terraces all but meet: that is still
        // a wall, and leaving it out would leave a slit. Only a wall whose
        // top and bottom are the very same far off has no height there.
        const auto flat = [](float low, float high) { return high == low; };
        const bool flat_here = wall.high[0] <= wall.low[0] && wall.high[1] <= wall.low[1];
        const bool flat_far =
            !coarse_ || (flat(corners[0].far_height, corners[top_of_first].far_height) &&
                         flat(corners[1].far_height, corners[top_of_first - 1].far_height));
        if (flat_here && flat_far) {
            return;
        }
        // Counter-clockwise seen from the side it faces: upright on the line
        // from its first end to its second, it faces to the right of that
        // line, seen from above with south down the page; or else the other
        // way.
        const render::Vec3 line = corners[1].position - corners[0].position;
        render::Vec3 facing = render::normalize({-line.z, 0.0F, line.x});
        if ((facing.x * wall.out_x) + (facing.z * wall.out_z) < 0.0F) {
            std::ranges::reverse(corners);
            from = corners.size() - 1 - from;
            facing = facing * -1.0F;
        }
        const render::Color color = wall_color(world::Surface::Stone);
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (Point& corner : corners) {
            corner.normal = facing;
            corner.far_normal = facing;
            add_corner(corner, color, color);
        }
        const auto count = static_cast<std::uint32_t>(corners.size());
        const auto start = static_cast<std::uint32_t>(from);
        for (std::uint32_t next = 1; next + 1 < count; ++next) {
            mesh_.indices.push_back(first + start);
            mesh_.indices.push_back(first + ((start + next) % count));
            mesh_.indices.push_back(first + ((start + next + 1) % count));
        }
    }

    LandPatch patch_;
    world::Cell origin_;
    const world::MapLand& map_;
    // How many steps a block is across.
    std::int64_t across_;
    Sheet fine_;
    // The same ground in blocks twice the size, if the patch has a far form.
    std::optional<Sheet> coarse_;
    // How far the smooth ground of the beds rises about each corner, if the
    // patch has hollows in it.
    std::vector<std::int64_t> rises_;
    // Where the walls run in each block of twice the size that has been
    // asked about, and whether it has been.
    std::vector<std::optional<Bigger>> walls_;
    std::vector<bool> known_;
    render::MeshData mesh_;
};

} // namespace

render::MeshData map_surface(const LandPatch& patch, world::Cell origin) {
    return MapSurface(patch, origin).mesh();
}

} // namespace client
