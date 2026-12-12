#include "client/land_mesh.h"

#include "client/piece_mesh.h"
#include "world/land.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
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

class Surface {
public:
    Surface(const LandPatch& patch, world::Cell origin) : patch_(patch), origin_(origin) {
        stacks_.resize(static_cast<std::size_t>(patch.blocks) *
                       static_cast<std::size_t>(patch.blocks));
        for (std::int32_t i = 0; i < patch.blocks; ++i) {
            for (std::int32_t j = 0; j < patch.blocks; ++j) {
                if (!left_out(i, j)) {
                    stack(i, j) = stack_of(i, j);
                }
            }
        }
    }

    [[nodiscard]] render::MeshData mesh() {
        const Stack none;
        for (std::int32_t i = 0; i < patch_.blocks; ++i) {
            for (std::int32_t j = 0; j < patch_.blocks; ++j) {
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
                    const std::int32_t ni = i + step.at(side)[0];
                    const std::int32_t nj = j + step.at(side)[1];
                    const bool inside =
                        ni >= 0 && nj >= 0 && ni < patch_.blocks && nj < patch_.blocks;
                    const Stack& other = inside ? stack(ni, nj) : none;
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
        smooth_normals(mesh_, smoothed_);
        return std::move(mesh_);
    }

private:
    [[nodiscard]] Stack& stack(std::int32_t i, std::int32_t j) {
        return stacks_[(static_cast<std::size_t>(j) * static_cast<std::size_t>(patch_.blocks)) +
                       static_cast<std::size_t>(i)];
    }

    [[nodiscard]] bool left_out(std::int32_t i, std::int32_t j) const {
        const std::int32_t x = patch_.x + (i * patch_.block);
        const std::int32_t z = patch_.z + (j * patch_.block);
        return x >= patch_.hole_x && x < patch_.hole_x + patch_.hole_across && z >= patch_.hole_z &&
               z < patch_.hole_z + patch_.hole_across;
    }

    static float metres(std::int32_t steps) {
        return static_cast<float>(steps) / static_cast<float>(world::kStepsPerMetre);
    }

    // How high a layer's top is at a corner on the patch's outer edge, as
    // the blocks twice the size beyond it have it: their own height where
    // they have a corner, and half way between their corners otherwise. A
    // layer that has air under it or over it is held to its bottom and to
    // its lid at each of their corners, as theirs is.
    [[nodiscard]] float stitched(const world::Layer& layer, std::int32_t x, std::int32_t z) const {
        const std::int32_t coarse = 2 * patch_.block;
        const std::int32_t lowest =
            layer.bottom == world::kDeep ? world::kDeep : layer.bottom * world::kStepsPerCell;
        const auto height = [&](std::int32_t at_x, std::int32_t at_z) {
            return metres(
                std::clamp(world::land_height(patch_.land, at_x, at_z, coarse), lowest, layer.lid));
        };
        const bool on_x = world::floor_divide(x, coarse) * coarse == x;
        const bool on_z = world::floor_divide(z, coarse) * coarse == z;
        if (on_x && on_z) {
            return height(x, z);
        }
        if (on_z) {
            return (height(x - patch_.block, z) + height(x + patch_.block, z)) * 0.5F;
        }
        return (height(x, z - patch_.block) + height(x, z + patch_.block)) * 0.5F;
    }

    [[nodiscard]] Stack stack_of(std::int32_t i, std::int32_t j) const {
        const std::int32_t x = patch_.x + (i * patch_.block);
        const std::int32_t z = patch_.z + (j * patch_.block);
        const world::Column column = world::land_column(patch_.land, x, z, patch_.block);
        const std::int32_t far = patch_.blocks * patch_.block;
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
                const std::int32_t at_x = x + (kCorner.at(corner)[0] * patch_.block);
                const std::int32_t at_z = z + (kCorner.at(corner)[1] * patch_.block);
                const bool on_edge = at_x == patch_.x || at_x == patch_.x + far ||
                                     at_z == patch_.z || at_z == patch_.z + far;
                solid.tops.at(corner) = patch_.stitched && on_edge ? stitched(layer, at_x, at_z)
                                                                   : metres(layer.tops.at(corner));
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
        return {from.x, height - (static_cast<float>(origin_.y) * world::kCellSize), from.z};
    }

    // The top of every solid stretch of a column, two triangles each, and
    // the underside of those with air beneath. With a bottom to the patch,
    // the lowest has an underside too.
    void add_tops(std::int32_t i, std::int32_t j, const Stack& here) {
        const bool light = (world::floor_divide(patch_.x, patch_.block) + i +
                            world::floor_divide(patch_.z, patch_.block) + j) %
                               2 ==
                           0;
        for (const Solid& solid : here.solids) {
            // Divided along the diagonal that makes a ridge, as a piece is.
            const std::array<float, 4>& tops = solid.tops;
            const bool ridge_nw_se = tops[0] + tops[3] >= tops[1] + tops[2];
            const std::array<std::array<std::size_t, 3>, 2> triangles =
                ridge_nw_se ? std::array<std::array<std::size_t, 3>, 2>{{{0, 2, 3}, {0, 3, 1}}}
                            : std::array<std::array<std::size_t, 3>, 2>{{{0, 2, 1}, {1, 2, 3}}};
            for (const std::array<std::size_t, 3>& triangle : triangles) {
                const std::size_t before = mesh_.vertices.size();
                add_mesh_face(mesh_,
                              {
                                  point(i, j, triangle[0], tops.at(triangle[0])),
                                  point(i, j, triangle[1], tops.at(triangle[1])),
                                  point(i, j, triangle[2], tops.at(triangle[2])),
                              },
                              {0.0F, 1.0F, 0.0F}, ground_color(solid.surface, light));
                for (std::size_t vertex = before; vertex < mesh_.vertices.size(); ++vertex) {
                    smoothed_.push_back(vertex);
                }
            }
            if (solid.hangs || patch_.bottom) {
                add_mesh_face(mesh_,
                              {
                                  point(i, j, 0, solid.bottom),
                                  point(i, j, 1, solid.bottom),
                                  point(i, j, 3, solid.bottom),
                                  point(i, j, 2, solid.bottom),
                              },
                              {0.0F, -1.0F, 0.0F}, wall_color(solid.surface));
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

    // A piece of wall along part of an edge, between two heights.
    void add_wall(std::int32_t i, std::int32_t j, std::array<std::size_t, 2> edge, render::Vec3 out,
                  Line low, Line high, float from, float to) {
        const auto at = [&](float along, float height) {
            const render::Vec3 first = point(i, j, edge[0], height);
            const render::Vec3 second = point(i, j, edge[1], height);
            return first + ((second - first) * along);
        };
        std::vector<render::Vec3> corners = {at(from, low.at(from)), at(to, low.at(to))};
        if (high.at(to) - low.at(to) > 1.0e-4F) {
            corners.push_back(at(to, high.at(to)));
        }
        if (high.at(from) - low.at(from) > 1.0e-4F) {
            corners.push_back(at(from, high.at(from)));
        }
        add_mesh_face(mesh_, std::move(corners), out, wall_color(world::Surface::Stone));
    }

    LandPatch patch_;
    world::Cell origin_;
    std::vector<Stack> stacks_;
    render::MeshData mesh_;
    std::vector<std::size_t> smoothed_;
};

} // namespace

render::MeshData land_surface(const LandPatch& patch, world::Cell origin) {
    return Surface(patch, origin).mesh();
}

} // namespace client
