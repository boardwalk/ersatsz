#include "view/land_mesh.h"

#include "land/land.h"
#include "view/piece_mesh.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace view {

namespace {

// North-west, north-east, south-west and south-east.
constexpr std::array<std::array<std::int32_t, 2>, 4> kCorner = {{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};

// A solid part of a column. Heights are in metres above the sea.
struct Solid {
    float bottom = 0.0F;
    std::array<float, 4> tops{};
    world::Surface surface = world::Surface::Grass;
    bool has_air_below = false;
};

struct Stack {
    bool exists = false;
    std::vector<Solid> solids;
};

// A height that changes evenly along an edge.
struct Line {
    float first = 0.0F;
    float second = 0.0F;

    [[nodiscard]] float get_height(float along) const {
        return first + ((second - first) * along);
    }
};

// The side of a solid part along an edge.
struct Span {
    Line bottom;
    Line top;
};

std::vector<Span> get_spans(const Stack& stack, std::size_t first, std::size_t second) {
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

// Adds the place where two heights are equal, from 0 to 1 along the edge.
void add_crossing(std::vector<float>& crossings, Line a, Line b) {
    const float before = a.first - b.first;
    const float after = a.second - b.second;
    if ((before < 0.0F && after > 0.0F) || (before > 0.0F && after < 0.0F)) {
        crossings.push_back(before / (before - after));
    }
}

// A vertex, and its height and normal in the far form.
struct Point {
    render::Vec3 position;
    float far_height = 0.0F;
    render::Vec3 far_normal;
};

class LandMesher {
public:
    LandMesher(const LandPatch& patch, world::Cell origin)
        : patch_(patch), origin_(origin), blocks_(patch.block_count),
          // One more block on each side, for the normals at the edge.
          fine_(land::make_sheet(patch.land, patch.x - patch.block_size, patch.z - patch.block_size,
                                 (patch.block_count + 2) * patch.block_size,
                                 (patch.block_count + 2) * patch.block_size, patch.block_size,
                                 patch.has_hollows)) {
        if (patch.has_far_form) {
            coarse_ = land::make_sheet(
                patch.land, patch.x - (2 * patch.block_size), patch.z - (2 * patch.block_size),
                (patch.block_count + 4) * patch.block_size,
                (patch.block_count + 4) * patch.block_size, 2 * patch.block_size, false);
        }
        stacks_.resize(static_cast<std::size_t>(blocks_ + 2) *
                       static_cast<std::size_t>(blocks_ + 2));
        const std::int32_t beyond = patch.has_neighbours ? 1 : 0;
        for (std::int32_t i = -beyond; i < blocks_ + beyond; ++i) {
            for (std::int32_t j = -beyond; j < blocks_ + beyond; ++j) {
                get_stack(i, j) = make_stack(fine_.columns[get_column_index(i, j, blocks_)]);
            }
        }
    }

    [[nodiscard]] render::MeshData make_mesh() {
        for (std::int32_t i = 0; i < blocks_; ++i) {
            for (std::int32_t j = 0; j < blocks_; ++j) {
                const Stack& stack = get_stack(i, j);
                if (!stack.exists) {
                    continue;
                }
                add_tops(i, j, stack);
                // West, east, north and south. `edge` has the corners in this
                // column, and `across` the same ones in the next.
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
                    const Stack& other = get_stack(i + step.at(side)[0], j + step.at(side)[1]);
                    // The land continues in blocks of another size, so there
                    // is no wall.
                    if (!other.exists && !patch_.bottom) {
                        continue;
                    }
                    add_walls(i, j, stack, other, edge.at(side), across.at(side),
                              {static_cast<float>(step.at(side)[0]), 0.0F,
                               static_cast<float>(step.at(side)[1])});
                }
            }
        }
        return std::move(mesh_);
    }

private:
    [[nodiscard]] Stack& get_stack(std::int32_t i, std::int32_t j) {
        return stacks_[get_column_index(i, j, blocks_)];
    }

    // Sheets have one extra block on each side.
    [[nodiscard]] static std::size_t get_column_index(std::int32_t i, std::int32_t j,
                                                      std::int32_t across) {
        return (static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(across + 2)) +
               static_cast<std::size_t>(j + 1);
    }
    [[nodiscard]] static float get_top(const land::LandSheet& sheet, std::int32_t i, std::int32_t j,
                                       std::int32_t across) {
        return convert_to_metres(
            sheet.tops[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(across + 3)) +
                       static_cast<std::size_t>(j + 1)]);
    }

    static float convert_to_metres(std::int32_t steps) {
        return static_cast<float>(steps) / static_cast<float>(world::kStepsPerMetre);
    }

    // Uses only the heights, not the triangles, so that neighbouring meshes
    // match.
    [[nodiscard]] static render::Vec3 compute_normal(const land::LandSheet& sheet, std::int32_t i,
                                                     std::int32_t j, std::int32_t across,
                                                     std::int32_t block) {
        const float run = 2.0F * static_cast<float>(block) * world::kCellSize;
        return render::normalize({
            (get_top(sheet, i - 1, j, across) - get_top(sheet, i + 1, j, across)) / run,
            1.0F,
            (get_top(sheet, i, j - 1, across) - get_top(sheet, i, j + 1, across)) / run,
        });
    }

    struct FarPoint {
        float height = 0.0F;
        render::Vec3 normal;
    };
    // In half blocks from the patch's corner.
    [[nodiscard]] FarPoint find_far_point(std::int32_t east, std::int32_t south) const {
        const std::int32_t across = blocks_ / 2;
        const std::int32_t block = 2 * patch_.block_size;
        const std::int32_t k = std::min(east / 4, across - 1);
        const std::int32_t l = std::min(south / 4, across - 1);
        const float u = static_cast<float>(east - (4 * k)) * 0.25F;
        const float v = static_cast<float>(south - (4 * l)) * 0.25F;
        const auto height = [&](std::int32_t di, std::int32_t dj) {
            return get_top(*coarse_, k + di, l + dj, across);
        };
        const auto normal = [&](std::int32_t di, std::int32_t dj) {
            return compute_normal(*coarse_, k + di, l + dj, across, block);
        };
        const render::Vec3 north = normal(0, 0) + ((normal(1, 0) - normal(0, 0)) * u);
        const render::Vec3 south_side = normal(0, 1) + ((normal(1, 1) - normal(0, 1)) * u);
        return {
            .height = world::interpolate_top(
                {height(0, 0), height(1, 0), height(0, 1), height(1, 1)}, u, v),
            .normal = render::normalize(north + ((south_side - north) * v)),
        };
    }

    [[nodiscard]] render::Color get_far_color(std::int32_t i, std::int32_t j) const {
        if (!coarse_) {
            return {};
        }
        const std::int32_t block = 2 * patch_.block_size;
        const land::Column& column =
            coarse_->columns[LandMesher::get_column_index(i / 2, j / 2, blocks_ / 2)];
        const bool is_light = (world::divide_down(patch_.x, block) + (i / 2) +
                               world::divide_down(patch_.z, block) + (j / 2)) %
                                  2 ==
                              0;
        return get_ground_color(column.layers.front().surface, is_light);
    }

    [[nodiscard]] Stack make_stack(const land::Column& column) const {
        Stack stack{.exists = true, .solids = {}};
        for (const land::Layer& layer : column.layers) {
            const bool deep = layer.bottom == land::kDeep;
            Solid solid{
                .bottom =
                    deep ? static_cast<float>(patch_.bottom.value_or(-4'000'000)) * world::kCellSize
                         : static_cast<float>(layer.bottom) * world::kCellSize,
                .tops = {},
                .surface = layer.surface,
                .has_air_below = !deep,
            };
            for (std::size_t corner = 0; corner < 4; ++corner) {
                solid.tops.at(corner) = convert_to_metres(layer.tops.at(corner));
            }
            stack.solids.push_back(solid);
        }
        return stack;
    }

    [[nodiscard]] render::Vec3 get_position(std::int32_t i, std::int32_t j, std::size_t corner,
                                            float height) const {
        const world::Cell cell(patch_.x + ((i + kCorner.at(corner)[0]) * patch_.block_size), 0,
                               patch_.z + ((j + kCorner.at(corner)[1]) * patch_.block_size));
        const world::Vec3 from =
            world::convert_to_metres(cell - world::Cell(origin_.x, 0, origin_.z));
        return {from.x, height - get_base_height(), from.z};
    }

    // Heights in the mesh are relative to this.
    [[nodiscard]] float get_base_height() const {
        return static_cast<float>(origin_.y) * world::kCellSize;
    }

    [[nodiscard]] Point make_corner(std::int32_t i, std::int32_t j, std::size_t corner,
                                    float height) const {
        Point found{
            .position = get_position(i, j, corner, height),
            .far_height = 0.0F,
            .far_normal = {},
        };
        if (coarse_) {
            const FarPoint form =
                find_far_point(2 * (i + kCorner.at(corner)[0]), 2 * (j + kCorner.at(corner)[1]));
            found.far_height = form.height - get_base_height();
            found.far_normal = form.normal;
        }
        return found;
    }

    [[nodiscard]] Point make_middle(std::int32_t i, std::int32_t j, float height) const {
        const render::Vec3 a = get_position(i, j, 0, height);
        const render::Vec3 b = get_position(i, j, 3, height);
        Point found{.position = (a + b) * 0.5F, .far_height = 0.0F, .far_normal = {}};
        if (coarse_) {
            const FarPoint form = find_far_point((2 * i) + 1, (2 * j) + 1);
            found.far_height = form.height - get_base_height();
            found.far_normal = form.normal;
        }
        return found;
    }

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

    // The corners go around the edge in either direction. `out` points away
    // from the front. Without `normals`, the face is lit as flat.
    void add_face(std::vector<Point> corners, std::vector<render::Vec3> normals, render::Vec3 out,
                  render::Color color, render::Color far_color) {
        if (corners.size() < 3) {
            return;
        }
        render::Vec3 across;
        for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
            across =
                across + render::compute_cross(corners.at(i).position - corners.at(0).position,
                                               corners.at(i + 1).position - corners.at(0).position);
        }
        if (render::compute_dot(across, across) <= 0.0F) {
            return;
        }
        render::Vec3 normal = render::normalize(across);
        if (render::compute_dot(normal, out) < 0.0F) {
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

    // Four triangles around the middle, because the far form may be split
    // along the other diagonal.
    void add_tops(std::int32_t i, std::int32_t j, const Stack& stack) {
        const bool is_light = (world::divide_down(patch_.x, patch_.block_size) + i +
                               world::divide_down(patch_.z, patch_.block_size) + j) %
                                  2 ==
                              0;
        const render::Color far_color = coarse_ ? get_far_color(i, j) : render::Color();
        std::array<render::Vec3, 4> normals;
        render::Vec3 middle_normal;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            normals.at(corner) =
                compute_normal(fine_, i + kCorner.at(corner)[0], j + kCorner.at(corner)[1], blocks_,
                               patch_.block_size);
            middle_normal = middle_normal + normals.at(corner);
        }
        middle_normal = render::normalize(middle_normal);
        for (const Solid& solid : stack.solids) {
            const std::array<float, 4>& tops = solid.tops;
            const bool ridge_nw_se = tops[0] + tops[3] >= tops[1] + tops[2];
            const Point middle = make_middle(
                i, j, ridge_nw_se ? (tops[0] + tops[3]) * 0.5F : (tops[1] + tops[2]) * 0.5F);
            const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
            for (std::size_t corner = 0; corner < 4; ++corner) {
                add_corner(make_corner(i, j, corner, tops.at(corner)), normals.at(corner),
                           get_ground_color(solid.surface, is_light), far_color);
            }
            add_corner(middle, middle_normal, get_ground_color(solid.surface, is_light), far_color);
            // Counter-clockwise from above.
            for (const std::uint32_t corner : {0U, 4U, 1U, 1U, 4U, 3U, 3U, 4U, 2U, 2U, 4U, 0U}) {
                mesh_.indices.push_back(first + corner);
            }
            if (solid.has_air_below || patch_.bottom) {
                add_face(
                    {
                        make_corner(i, j, 0, solid.bottom),
                        make_corner(i, j, 1, solid.bottom),
                        make_corner(i, j, 3, solid.bottom),
                        make_corner(i, j, 2, solid.bottom),
                    },
                    {}, {0.0F, -1.0F, 0.0F}, get_wall_color(solid.surface), far_color);
            }
        }
    }

    // Covers the parts of the side that the next column leaves open.
    void add_walls(std::int32_t i, std::int32_t j, const Stack& stack, const Stack& other,
                   std::array<std::size_t, 2> edge, std::array<std::size_t, 2> across,
                   render::Vec3 out) {
        const std::vector<Span> own_spans = get_spans(stack, edge[0], edge[1]);
        const std::vector<Span> other_spans = get_spans(other, across[0], across[1]);
        // Splits the edge where two heights cross.
        std::vector<Line> lines;
        for (const std::vector<Span>* each : {&own_spans, &other_spans}) {
            for (const Span& span : *each) {
                lines.push_back(span.bottom);
                lines.push_back(span.top);
            }
        }
        std::vector<float> crossings = {0.0F, 1.0F};
        for (std::size_t a = 0; a < lines.size(); ++a) {
            for (std::size_t b = a + 1; b < lines.size(); ++b) {
                add_crossing(crossings, lines[a], lines[b]);
            }
        }
        std::ranges::sort(crossings);
        for (std::size_t k = 0; k + 1 < crossings.size(); ++k) {
            if (crossings[k + 1] - crossings[k] >= 1.0e-6F) {
                add_walls_along(i, j, edge, out, own_spans, other_spans, crossings[k],
                                crossings[k + 1]);
            }
        }
    }

    void add_walls_along(std::int32_t i, std::int32_t j, std::array<std::size_t, 2> edge,
                         render::Vec3 out, const std::vector<Span>& own_spans,
                         const std::vector<Span>& other_spans, float from, float to) {
        const float middle = (from + to) * 0.5F;
        for (const Span& span : own_spans) {
            Line low = span.bottom;
            for (const Span& against : other_spans) {
                if (against.top.get_height(middle) <= low.get_height(middle) ||
                    against.bottom.get_height(middle) >= span.top.get_height(middle)) {
                    continue;
                }
                if (against.bottom.get_height(middle) > low.get_height(middle)) {
                    add_wall(i, j, edge, out, low, against.bottom, from, to);
                }
                low = against.top;
            }
            if (span.top.get_height(middle) > low.get_height(middle)) {
                add_wall(i, j, edge, out, low, span.top, from, to);
            }
        }
    }

    // In the far form, walls lie flat on the ground.
    void add_wall(std::int32_t i, std::int32_t j, std::array<std::size_t, 2> edge, render::Vec3 out,
                  Line low, Line high, float from, float to) {
        const auto at = [&](float along, float height) {
            const Point first = make_corner(i, j, edge[0], height);
            const Point second = make_corner(i, j, edge[1], height);
            return Point{
                .position = first.position + ((second.position - first.position) * along),
                .far_height = first.far_height + ((second.far_height - first.far_height) * along),
                .far_normal =
                    coarse_ ? render::normalize(first.far_normal +
                                                ((second.far_normal - first.far_normal) * along))
                            : render::Vec3(),
            };
        };
        std::vector<Point> corners = {at(from, low.get_height(from)), at(to, low.get_height(to))};
        if (high.get_height(to) - low.get_height(to) > 1.0e-4F) {
            corners.push_back(at(to, high.get_height(to)));
        }
        if (high.get_height(from) - low.get_height(from) > 1.0e-4F) {
            corners.push_back(at(from, high.get_height(from)));
        }
        add_face(std::move(corners), {}, out, get_wall_color(world::Surface::Stone),
                 coarse_ ? get_far_color(i, j) : render::Color());
    }

    LandPatch patch_;
    world::Cell origin_;
    std::int32_t blocks_;
    land::LandSheet fine_;
    std::optional<land::LandSheet> coarse_;
    std::vector<Stack> stacks_;
    render::MeshData mesh_;
};

} // namespace

render::MeshData make_land_mesh(const LandPatch& patch, world::Cell origin) {
    if (patch.land.map != nullptr) {
        return make_map_mesh(patch, origin);
    }
    return LandMesher(patch, origin).make_mesh();
}

} // namespace view
