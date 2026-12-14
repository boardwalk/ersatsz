#include "client/land_mesh.h"

#include "client/piece_mesh.h"
#include "world/land.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace client {

namespace {

// Corners are numbered as a piece's are: north-west, north-east, south-west,
// south-east.
constexpr std::array<std::array<std::int32_t, 2>, 4> kCorner = {{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};

// A solid stretch of a column, as the mesh has it: heights in metres above
// sea level.
struct Solid {
    float bottom = 0.0F;
    std::array<float, 4> tops{};
    world::Surface surface = world::Surface::Grass;
    // Whether there is air under it.
    bool hangs = false;
};

struct Stack {
    bool there = false;
    std::vector<Solid> solids;
};

// A height along the edge between two corners: at the first and at the
// second, and straight between.
struct Line {
    float first = 0.0F;
    float second = 0.0F;

    [[nodiscard]] float at(float along) const {
        return first + ((second - first) * along);
    }
};

// One solid stretch of a column where it meets an edge.
struct Span {
    Line bottom;
    Line top;
};

std::vector<Span> spans(const Stack& stack, std::size_t first, std::size_t second) {
    std::vector<Span> found;
    found.reserve(stack.solids.size());
    for (const Solid& solid : stack.solids) {
        found.push_back({
            .bottom = {.first = solid.bottom, .second = solid.bottom},
            .top = {.first = solid.tops.at(first), .second = solid.tops.at(second)},
        });
    }
    return found;
}

// Where along an edge two heights cross, if they do between its ends.
void add_crossing(std::vector<float>& places, Line a, Line b) {
    const float before = a.first - b.first;
    const float after = a.second - b.second;
    if ((before < 0.0F && after > 0.0F) || (before > 0.0F && after < 0.0F)) {
        places.push_back(before / (before - after));
    }
}

// A corner of a face that is being added to the mesh: where it is, and what
// it is in the far form of the mesh: how high, and which way up.
struct Point {
    render::Vec3 position;
    float far_height = 0.0F;
    render::Vec3 far_normal;
};

class Surface {
public:
    Surface(const LandPatch& patch, world::Cell origin)
        : patch_(patch), origin_(origin), blocks_(patch.blocks),
          // The ground of the patch and of one block more all round it,
          // which is what says which way up the ground is at the patch's
          // edge.
          fine_(world::land_sheet(patch.land, patch.x - patch.block, patch.z - patch.block,
                                  (patch.blocks + 2) * patch.block,
                                  (patch.blocks + 2) * patch.block, patch.block, patch.hollows)) {
        if (patch.far_form) {
            // The same ground in blocks twice the size, with nothing
            // hollowed out of it: what the patch turns into far off.
            coarse_ =
                world::land_sheet(patch.land, patch.x - (2 * patch.block),
                                  patch.z - (2 * patch.block), (patch.blocks + 4) * patch.block,
                                  (patch.blocks + 4) * patch.block, 2 * patch.block, false);
        }
        // The columns of the patch, and of the ground just beyond its edge
        // if that carries on in the same blocks.
        stacks_.resize(static_cast<std::size_t>(blocks_ + 2) *
                       static_cast<std::size_t>(blocks_ + 2));
        const std::int32_t beyond = patch.joined ? 1 : 0;
        for (std::int32_t i = -beyond; i < blocks_ + beyond; ++i) {
            for (std::int32_t j = -beyond; j < blocks_ + beyond; ++j) {
                stack(i, j) = stack_of(fine_.columns[column(i, j, blocks_)]);
            }
        }
    }

    [[nodiscard]] render::MeshData mesh() {
        for (std::int32_t i = 0; i < blocks_; ++i) {
            for (std::int32_t j = 0; j < blocks_; ++j) {
                const Stack& here = stack(i, j);
                if (!here.there) {
                    continue;
                }
                add_tops(i, j, here);
                // West, east, north, south: the column across the edge, the
                // two corners of the edge as this column numbers them, and
                // the same two corners as that one does.
                using Step = std::array<std::int32_t, 2>;
                using Corners = std::array<std::size_t, 2>;
                const std::array step = {Step{-1, 0}, Step{1, 0}, Step{0, -1}, Step{0, 1}};
                const std::array edge = {
                    Corners{0, 2},
                    Corners{1, 3},
                    Corners{0, 1},
                    Corners{2, 3},
                };
                const std::array across = {
                    Corners{1, 3},
                    Corners{0, 2},
                    Corners{2, 3},
                    Corners{0, 1},
                };
                for (std::size_t side = 0; side < 4; ++side) {
                    // The column across the edge: one of the patch's, or
                    // one just beyond it.
                    const Stack& other = stack(i + step.at(side)[0], j + step.at(side)[1]);
                    // Where the land carries on in blocks of another size,
                    // or carries on unseen, there is no wall.
                    if (!other.there && !patch_.bottom) {
                        continue;
                    }
                    add_walls(i, j, here, other, edge.at(side), across.at(side),
                              {static_cast<float>(step.at(side)[0]), 0.0F,
                               static_cast<float>(step.at(side)[1])});
                }
            }
        }
        return std::move(mesh_);
    }

private:
    // The column of a block of the patch, or of one just beyond its edge.
    [[nodiscard]] Stack& stack(std::int32_t i, std::int32_t j) {
        return stacks_[column(i, j, blocks_)];
    }

    // Where in a sheet the column of a block is, and the height of a corner,
    // for a sheet that reaches one block further all round than the blocks
    // that are counted from nothing: `across` is how many of those there
    // are each way.
    [[nodiscard]] static std::size_t column(std::int32_t i, std::int32_t j, std::int32_t across) {
        return (static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(across + 2)) +
               static_cast<std::size_t>(j + 1);
    }
    [[nodiscard]] static float top(const world::LandSheet& sheet, std::int32_t i, std::int32_t j,
                                   std::int32_t across) {
        return metres(
            sheet.tops[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(across + 3)) +
                       static_cast<std::size_t>(j + 1)]);
    }

    static float metres(std::int32_t steps) {
        return static_cast<float>(steps) / static_cast<float>(world::kStepsPerMetre);
    }

    // Which way up the ground of a sheet is at a corner: from how high it
    // is at the corners either side, each way. It goes by the ground and
    // not by how the ground is cut into triangles, so that two meshes of the
    // same ground agree about it where they meet.
    [[nodiscard]] static render::Vec3 way_up(const world::LandSheet& sheet, std::int32_t i,
                                             std::int32_t j, std::int32_t across,
                                             std::int32_t block) {
        const float run = 2.0F * static_cast<float>(block) * world::kCellSize;
        return render::normalize({
            (top(sheet, i - 1, j, across) - top(sheet, i + 1, j, across)) / run,
            1.0F,
            (top(sheet, i, j - 1, across) - top(sheet, i, j + 1, across)) / run,
        });
    }

    // The far form of the patch at a place: the ground in blocks twice the
    // size, where that place is on it. The place is counted in half blocks
    // east and south of the patch's corner, so that it can be a corner of a
    // block or the middle of one.
    struct Far {
        float height = 0.0F;
        render::Vec3 normal;
    };
    [[nodiscard]] Far far(std::int32_t east, std::int32_t south) const {
        const std::int32_t across = blocks_ / 2;
        const std::int32_t block = 2 * patch_.block;
        // The bigger block the place is in, and how far across it: on the
        // patch's far edges, all the way across the last block.
        const std::int32_t k = std::min(east / 4, across - 1);
        const std::int32_t l = std::min(south / 4, across - 1);
        const float u = static_cast<float>(east - (4 * k)) * 0.25F;
        const float v = static_cast<float>(south - (4 * l)) * 0.25F;
        const auto height = [&](std::int32_t di, std::int32_t dj) {
            return top(*coarse_, k + di, l + dj, across);
        };
        const auto normal = [&](std::int32_t di, std::int32_t dj) {
            return way_up(*coarse_, k + di, l + dj, across, block);
        };
        const render::Vec3 north = normal(0, 0) + ((normal(1, 0) - normal(0, 0)) * u);
        const render::Vec3 south_side = normal(0, 1) + ((normal(1, 1) - normal(0, 1)) * u);
        return {
            .height =
                world::ridged_top({height(0, 0), height(1, 0), height(0, 1), height(1, 1)}, u, v),
            .normal = render::normalize(north + ((south_side - north) * v)),
        };
    }

    // The colour of the top of the block twice the size that a block is in.
    [[nodiscard]] render::Color far_color(std::int32_t i, std::int32_t j) const {
        if (!coarse_) {
            return {};
        }
        const std::int32_t block = 2 * patch_.block;
        const world::Column& column = coarse_->columns[Surface::column(i / 2, j / 2, blocks_ / 2)];
        const bool light = (world::floor_divide(patch_.x, block) + (i / 2) +
                            world::floor_divide(patch_.z, block) + (j / 2)) %
                               2 ==
                           0;
        return ground_color(column.layers.front().surface, light);
    }

    [[nodiscard]] Stack stack_of(const world::Column& column) const {
        Stack stack{.there = true, .solids = {}};
        for (const world::Layer& layer : column.layers) {
            const bool deep = layer.bottom == world::kDeep;
            Solid solid{
                .bottom =
                    deep ? static_cast<float>(patch_.bottom.value_or(-4'000'000)) * world::kCellSize
                         : static_cast<float>(layer.bottom) * world::kCellSize,
                .tops = {},
                .surface = layer.surface,
                .hangs = !deep,
            };
            for (std::size_t corner = 0; corner < 4; ++corner) {
                solid.tops.at(corner) = metres(layer.tops.at(corner));
            }
            stack.solids.push_back(solid);
        }
        return stack;
    }

    // Where a corner of a column is, at a height.
    [[nodiscard]] render::Vec3 point(std::int32_t i, std::int32_t j, std::size_t corner,
                                     float height) const {
        const world::Cell cell(patch_.x + ((i + kCorner.at(corner)[0]) * patch_.block), 0,
                               patch_.z + ((j + kCorner.at(corner)[1]) * patch_.block));
        const world::Vec3 from = world::to_metres(cell - world::Cell(origin_.x, 0, origin_.z));
        return {from.x, height - lift(), from.z};
    }

    // How high the mesh is measured from.
    [[nodiscard]] float lift() const {
        return static_cast<float>(origin_.y) * world::kCellSize;
    }

    // A corner of a column at a height, with what it is in the far form.
    [[nodiscard]] Point corner_point(std::int32_t i, std::int32_t j, std::size_t corner,
                                     float height) const {
        Point found{.position = point(i, j, corner, height), .far_height = 0.0F, .far_normal = {}};
        if (coarse_) {
            const Far form = far(2 * (i + kCorner.at(corner)[0]), 2 * (j + kCorner.at(corner)[1]));
            found.far_height = form.height - lift();
            found.far_normal = form.normal;
        }
        return found;
    }

    // The middle of a column at a height.
    [[nodiscard]] Point middle_point(std::int32_t i, std::int32_t j, float height) const {
        const render::Vec3 a = point(i, j, 0, height);
        const render::Vec3 b = point(i, j, 3, height);
        Point found{.position = (a + b) * 0.5F, .far_height = 0.0F, .far_normal = {}};
        if (coarse_) {
            const Far form = far((2 * i) + 1, (2 * j) + 1);
            found.far_height = form.height - lift();
            found.far_normal = form.normal;
        }
        return found;
    }

    // One corner of the mesh. A mesh with no far form is its own far form.
    void add_corner(const Point& point, render::Vec3 facing, render::Color color,
                    render::Color far_color) {
        mesh_.vertices.push_back({
            .position = point.position,
            .normal = facing,
            .color = color,
            .far_height = coarse_ ? point.far_height : point.position.y,
            .far_normal = coarse_ ? point.far_normal : facing,
            .far_color = coarse_ ? far_color : color,
        });
    }

    // A flat face with these corners in order round its edge, either way
    // round, seen from the side that `out` points to. Each corner is lit as
    // facing `normals` says, or the way the face looks if that is nothing.
    // A mesh with no far form is its own far form.
    void add_face(std::vector<Point> corners, std::vector<render::Vec3> normals, render::Vec3 out,
                  render::Color color, render::Color far_color) {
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
            if (!normals.empty()) {
                std::reverse(normals.begin() + 1, normals.end());
            }
            normal = normal * -1.0F;
        }
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const render::Vec3 facing = normals.empty() ? normal : normals.at(i);
            mesh_.vertices.push_back({
                .position = corners.at(i).position,
                .normal = facing,
                .color = color,
                .far_height = coarse_ ? corners.at(i).far_height : corners.at(i).position.y,
                .far_normal = coarse_ ? corners.at(i).far_normal : facing,
                .far_color = coarse_ ? far_color : color,
            });
        }
        for (std::uint32_t i = 2; i < corners.size(); ++i) {
            mesh_.indices.insert(mesh_.indices.end(), {first, first + i - 1, first + i});
        }
    }

    // The top of every solid stretch of a column, and the underside of those
    // with air beneath. With a bottom to the patch, the lowest has an
    // underside too.
    //
    // A top is four triangles round its middle, which is as high as the
    // diagonal that makes a ridge of it is there: the same surface as two
    // triangles divided along that diagonal, which is what a block of ground
    // is. Four, because in the far form the diagonal may be the other one:
    // the one the block twice the size is divided along.
    void add_tops(std::int32_t i, std::int32_t j, const Stack& here) {
        const bool light = (world::floor_divide(patch_.x, patch_.block) + i +
                            world::floor_divide(patch_.z, patch_.block) + j) %
                               2 ==
                           0;
        const render::Color far_top = coarse_ ? far_color(i, j) : render::Color();
        std::array<render::Vec3, 4> ways_up;
        render::Vec3 middle_up;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            ways_up.at(corner) = way_up(fine_, i + kCorner.at(corner)[0], j + kCorner.at(corner)[1],
                                        blocks_, patch_.block);
            middle_up = middle_up + ways_up.at(corner);
        }
        middle_up = render::normalize(middle_up);
        for (const Solid& solid : here.solids) {
            const std::array<float, 4>& tops = solid.tops;
            const bool ridge_nw_se = tops[0] + tops[3] >= tops[1] + tops[2];
            const Point middle = middle_point(
                i, j, ridge_nw_se ? (tops[0] + tops[3]) * 0.5F : (tops[1] + tops[2]) * 0.5F);
            // The four corners and the middle, once each; and the four
            // triangles between them: north, east, south, west.
            const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
            for (std::size_t corner = 0; corner < 4; ++corner) {
                add_corner(corner_point(i, j, corner, tops.at(corner)), ways_up.at(corner),
                           ground_color(solid.surface, light), far_top);
            }
            add_corner(middle, middle_up, ground_color(solid.surface, light), far_top);
            // Counter-clockwise seen from above, with x east and z south.
            for (const std::uint32_t corner : {0U, 4U, 1U, 1U, 4U, 3U, 3U, 4U, 2U, 2U, 4U, 0U}) {
                mesh_.indices.push_back(first + corner);
            }
            if (solid.hangs || patch_.bottom) {
                add_face(
                    {
                        corner_point(i, j, 0, solid.bottom),
                        corner_point(i, j, 1, solid.bottom),
                        corner_point(i, j, 3, solid.bottom),
                        corner_point(i, j, 2, solid.bottom),
                    },
                    {}, {0.0F, -1.0F, 0.0F}, wall_color(solid.surface), far_top);
            }
        }
    }

    // The parts of a column's side that the column across the edge leaves
    // bare: wherever the one is solid and the other is not.
    void add_walls(std::int32_t i, std::int32_t j, const Stack& here, const Stack& other,
                   std::array<std::size_t, 2> edge, std::array<std::size_t, 2> across,
                   render::Vec3 out) {
        const std::vector<Span> mine = spans(here, edge[0], edge[1]);
        const std::vector<Span> theirs = spans(other, across[0], across[1]);
        // Between the places where any two heights cross, which is higher
        // than which does not change.
        std::vector<Line> lines;
        for (const std::vector<Span>* each : {&mine, &theirs}) {
            for (const Span& span : *each) {
                lines.push_back(span.bottom);
                lines.push_back(span.top);
            }
        }
        std::vector<float> places = {0.0F, 1.0F};
        for (std::size_t a = 0; a < lines.size(); ++a) {
            for (std::size_t b = a + 1; b < lines.size(); ++b) {
                add_crossing(places, lines[a], lines[b]);
            }
        }
        std::ranges::sort(places);
        for (std::size_t k = 0; k + 1 < places.size(); ++k) {
            if (places[k + 1] - places[k] >= 1.0e-6F) {
                add_walls_along(i, j, edge, out, mine, theirs, places[k], places[k + 1]);
            }
        }
    }

    // The same, for a part of the edge along which no two heights cross.
    void add_walls_along(std::int32_t i, std::int32_t j, std::array<std::size_t, 2> edge,
                         render::Vec3 out, const std::vector<Span>& mine,
                         const std::vector<Span>& theirs, float from, float to) {
        const float middle = (from + to) * 0.5F;
        for (const Span& span : mine) {
            // Up this stretch of mine, past each of theirs in turn.
            Line low = span.bottom;
            for (const Span& against : theirs) {
                if (against.top.at(middle) <= low.at(middle) ||
                    against.bottom.at(middle) >= span.top.at(middle)) {
                    continue;
                }
                if (against.bottom.at(middle) > low.at(middle)) {
                    add_wall(i, j, edge, out, low, against.bottom, from, to);
                }
                low = against.top;
            }
            if (span.top.at(middle) > low.at(middle)) {
                add_wall(i, j, edge, out, low, span.top, from, to);
            }
        }
    }

    // A piece of wall along part of an edge, between two heights. In the far
    // form there are no walls: every part of one is down, or up, on the
    // ground as blocks twice the size have it.
    void add_wall(std::int32_t i, std::int32_t j, std::array<std::size_t, 2> edge, render::Vec3 out,
                  Line low, Line high, float from, float to) {
        const auto at = [&](float along, float height) {
            const Point first = corner_point(i, j, edge[0], height);
            const Point second = corner_point(i, j, edge[1], height);
            return Point{
                .position = first.position + ((second.position - first.position) * along),
                .far_height = first.far_height + ((second.far_height - first.far_height) * along),
                .far_normal =
                    coarse_ ? render::normalize(first.far_normal +
                                                ((second.far_normal - first.far_normal) * along))
                            : render::Vec3(),
            };
        };
        std::vector<Point> corners = {at(from, low.at(from)), at(to, low.at(to))};
        if (high.at(to) - low.at(to) > 1.0e-4F) {
            corners.push_back(at(to, high.at(to)));
        }
        if (high.at(from) - low.at(from) > 1.0e-4F) {
            corners.push_back(at(from, high.at(from)));
        }
        add_face(std::move(corners), {}, out, wall_color(world::Surface::Stone),
                 coarse_ ? far_color(i, j) : render::Color());
    }

    LandPatch patch_;
    world::Cell origin_;
    std::int32_t blocks_;
    world::LandSheet fine_;
    // The same ground in blocks twice the size, if the patch has a far form.
    std::optional<world::LandSheet> coarse_;
    std::vector<Stack> stacks_;
    render::MeshData mesh_;
};

} // namespace

render::MeshData land_surface(const LandPatch& patch, world::Cell origin) {
    if (patch.land.map != nullptr) {
        return map_surface(patch, origin);
    }
    return Surface(patch, origin).mesh();
}

} // namespace client
