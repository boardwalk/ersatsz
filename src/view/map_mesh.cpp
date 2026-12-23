#include "land/beds.h"
#include "land/cut.h"
#include "land/land.h"
#include "land/map_land.h"
#include "view/land_mesh.h"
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

// Draws land from a map. A square that a wall crosses is cut into parts, one
// for each terrace. docs/land-drawing.md explains more.
namespace view {

namespace {

// North-west, north-east, south-west and south-east.
constexpr std::array<std::array<std::int32_t, 2>, 4> kCorner = {{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};

float convert_to_metres(std::int64_t steps) {
    return static_cast<float>(steps) / static_cast<float>(world::kStepsPerMetre);
}

// The ground of a patch, with one more block on each side.
class GroundGrid {
public:
    GroundGrid(const land::MapLand& map, std::int32_t x, std::int32_t z, std::int32_t blocks,
               std::int32_t block)
        : map_(&map), beds_(map.get_bedding(block)), block_count_(blocks), block_size_(block),
          sheet_(land::make_corner_sheet(map, x - block, z - block, (blocks + 2) * block,
                                         (blocks + 2) * block, block)) {
        normals_.reserve(static_cast<std::size_t>(blocks + 1) *
                         static_cast<std::size_t>(blocks + 1));
        for (std::int32_t i = 0; i <= blocks; ++i) {
            for (std::int32_t j = 0; j <= blocks; ++j) {
                normals_.push_back(compute_normal(i, j, get_ground(i, j).terrace));
            }
        }
    }

    [[nodiscard]] const land::MapLand::Ground& get_ground(std::int32_t i, std::int32_t j) const {
        return sheet_.grounds[(static_cast<std::size_t>(i + 1) *
                               static_cast<std::size_t>(block_count_ + 3)) +
                              static_cast<std::size_t>(j + 1)];
    }

    [[nodiscard]] bool has_beds() const {
        return sheet_.grounds.front().has_beds;
    }
    [[nodiscard]] const land::Bedding& get_beds() const {
        return beds_;
    }
    [[nodiscard]] std::int32_t get_block_size() const {
        return block_size_;
    }

    [[nodiscard]] std::int32_t get_steps(std::int32_t i, std::int32_t j,
                                         land::Terrace terrace) const {
        return land::get_terrace_top(*map_, beds_, get_ground(i, j), terrace);
    }
    [[nodiscard]] float get_height(std::int32_t i, std::int32_t j, land::Terrace terrace) const {
        return convert_to_metres(get_steps(i, j, terrace));
    }

    // Uses only the heights of this terrace, so that neighbouring meshes match
    // and light does not change at the top of a wall.
    [[nodiscard]] render::Vec3 get_normal(std::int32_t i, std::int32_t j,
                                          land::Terrace terrace) const {
        if (!has_beds() || get_ground(i, j).terrace == terrace) {
            return normals_[(static_cast<std::size_t>(i) *
                             static_cast<std::size_t>(block_count_ + 1)) +
                            static_cast<std::size_t>(j)];
        }
        return compute_normal(i, j, terrace);
    }

private:
    [[nodiscard]] render::Vec3 compute_normal(std::int32_t i, std::int32_t j,
                                              land::Terrace terrace) const {
        const float run = 2.0F * static_cast<float>(block_size_) * world::kCellSize;
        return render::normalize({
            (get_height(i - 1, j, terrace) - get_height(i + 1, j, terrace)) / run,
            1.0F,
            (get_height(i, j - 1, terrace) - get_height(i, j + 1, terrace)) / run,
        });
    }

    const land::MapLand* map_;
    land::Bedding beds_;
    std::int32_t block_count_;
    std::int32_t block_size_;
    land::LandSheet sheet_;
    std::vector<render::Vec3> normals_;
};

// A vertex, and its position and normal in the far form.
struct Point {
    render::Vec3 position;
    render::Vec3 normal;
    float far_height = 0.0F;
    render::Vec3 far_normal;
    // The far form can move sideways too. In blocks of twice the size.
    float far_east = 0.0F;
    float far_south = 0.0F;
};

// The surface that a vertex belongs to, to find it in the far form. `edge` is
// set for vertices on the line of a wall.
struct Part {
    land::Terrace terrace;
    const land::BedEdge* edge = nullptr;
    bool top = false;
};

class MapMesher {
public:
    MapMesher(const LandPatch& patch, world::Cell origin)
        : patch_(patch), origin_(origin), map_(*patch.land.map),
          steps_per_block_(std::int64_t{patch.block_size} * world::kStepsPerCell),
          fine_(map_, patch.x, patch.z, patch.block_count, patch.block_size) {
        if (patch.has_far_form) {
            coarse_.emplace(map_, patch.x, patch.z, patch.block_count / 2, 2 * patch.block_size);
        }
        if (patch.has_hollows && fine_.has_beds()) {
            rises_.reserve(static_cast<std::size_t>(patch.block_count + 1) *
                           static_cast<std::size_t>(patch.block_count + 1));
            for (std::int32_t i = 0; i <= patch.block_count; ++i) {
                for (std::int32_t j = 0; j <= patch.block_count; ++j) {
                    rises_.push_back(land::compute_bed_rise(
                        fine_.get_ground(i - 1, j), fine_.get_ground(i + 1, j),
                        fine_.get_ground(i, j - 1), fine_.get_ground(i, j + 1)));
                }
            }
        }
    }

    [[nodiscard]] render::MeshData make_mesh() {
        for (std::int32_t i = 0; i < patch_.block_count; ++i) {
            for (std::int32_t j = 0; j < patch_.block_count; ++j) {
                add_square(i, j);
            }
        }
        return std::move(mesh_);
    }

private:
    struct FarPoint {
        float height = 0.0F;
        render::Vec3 normal;
        float east = 0.0F;
        float south = 0.0F;
    };

    [[nodiscard]] std::int64_t get_rise(std::int32_t i, std::int32_t j) const {
        return rises_.empty() ? 0
                              : rises_[(static_cast<std::size_t>(i) *
                                        static_cast<std::size_t>(patch_.block_count + 1)) +
                                       static_cast<std::size_t>(j)];
    }

    [[nodiscard]] float get_base_height() const {
        return static_cast<float>(origin_.y) * world::kCellSize;
    }

    [[nodiscard]] render::Vec3 get_position(std::int64_t x, std::int64_t z, float height) const {
        const world::Vec3 from = world::convert_to_metres(world::Cell(patch_.x, 0, patch_.z) -
                                                          world::Cell(origin_.x, 0, origin_.z));
        return {from.x + convert_to_metres(x), height - get_base_height(),
                from.z + convert_to_metres(z)};
    }

    // A square of the far form that a wall crosses.
    struct CoarseSquare {
        land::SquareWalls walls;
        land::CutSquare cut;
    };

    // Returns null if no wall crosses it.
    [[nodiscard]] CoarseSquare* find_coarse_square(const GroundGrid& coarse, std::int32_t k,
                                                   std::int32_t l) {
        const std::size_t at =
            (static_cast<std::size_t>(k) * static_cast<std::size_t>(patch_.block_count / 2)) +
            static_cast<std::size_t>(l);
        if (coarse_squares_.empty()) {
            coarse_squares_.resize(static_cast<std::size_t>(patch_.block_count / 2) *
                                   static_cast<std::size_t>(patch_.block_count / 2));
            is_known_.resize(coarse_squares_.size());
        }
        if (!is_known_[at]) {
            land::LandSquare square{
                .corners = {},
                .rise = {},
                .block_size = coarse.get_block_size(),
            };
            for (std::size_t corner = 0; corner < 4; ++corner) {
                square.corners.at(corner) =
                    &coarse.get_ground(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1]);
            }
            if (land::should_cut(square, false)) {
                coarse_squares_[at].emplace(CoarseSquare{
                    .walls = land::SquareWalls(map_, square),
                    .cut = land::cut_square(map_, square, false),
                });
            }
            is_known_[at] = true;
        }
        std::optional<CoarseSquare>& found = coarse_squares_[at];
        return found.has_value() ? &found.value() : nullptr;
    }

    // In metres. Returns nothing if the terrace has no part there. Sides use
    // only their own two corners, so that neighbouring squares match.
    [[nodiscard]] std::optional<float> find_drawn_height(const land::CutSquare& cut,
                                                         const land::CutPlace& place) const {
        const auto block_steps = static_cast<std::int32_t>(2 * steps_per_block_);
        const bool is_on_x = place.x == 0 || place.x == block_steps;
        const bool is_on_z = place.z == 0 || place.z == block_steps;
        const auto steps = static_cast<double>(world::kStepsPerMetre);
        for (const land::CutPart& part : cut.parts) {
            if (part.terrace != place.terrace) {
                continue;
            }
            if (is_on_x || is_on_z) {
                if (const std::optional<double> top = find_part_side_height(part, place, is_on_x)) {
                    return static_cast<float>(*top / steps);
                }
                continue;
            }
            if (const std::optional<land::CutHeights> at = land::find_heights(
                    part, static_cast<float>(place.x), static_cast<float>(place.z))) {
                return at->top / static_cast<float>(world::kStepsPerMetre);
            }
        }
        return std::nullopt;
    }

    // The same for a square without walls, and only for places on its sides.
    [[nodiscard]] std::optional<float> find_side_height(const GroundGrid& coarse, std::int32_t k,
                                                        std::int32_t l,
                                                        const land::CutPlace& place) const {
        const auto block_steps = static_cast<std::int32_t>(2 * steps_per_block_);
        const bool is_on_x = place.x == 0 || place.x == block_steps;
        const bool is_on_z = place.z == 0 || place.z == block_steps;
        if (!is_on_x && !is_on_z) {
            return std::nullopt;
        }
        const std::int32_t east = is_on_x && place.x != 0 ? 1 : 0;
        const std::int32_t south = !is_on_x && place.z != 0 ? 1 : 0;
        const std::int32_t low = coarse.get_steps(k + east, l + south, place.terrace);
        const std::int32_t high =
            coarse.get_steps(k + (is_on_x ? east : 1), l + (is_on_x ? 1 : south), place.terrace);
        const std::int32_t at = is_on_x ? place.z : place.x;
        const double top = static_cast<double>(low) +
                           ((static_cast<double>(high - low) * static_cast<double>(at)) /
                            static_cast<double>(block_steps));
        return static_cast<float>(top / static_cast<double>(world::kStepsPerMetre));
    }

    // In steps. `along_z` means that the side runs from north to south.
    [[nodiscard]] static std::optional<double>
    find_part_side_height(const land::CutPart& part, const land::CutPlace& place, bool along_z) {
        const auto fixed = [&](const land::CutNode& node) { return along_z ? node.x : node.z; };
        const auto along = [&](const land::CutNode& node) { return along_z ? node.z : node.x; };
        const std::int32_t line = along_z ? place.x : place.z;
        const std::int32_t at = along_z ? place.z : place.x;
        for (std::size_t i = 0; i < part.nodes.size(); ++i) {
            const land::CutNode* low = &part.nodes[i];
            const land::CutNode* high = &part.nodes[(i + 1) % part.nodes.size()];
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

    // The walls of bigger blocks run in slightly different places, so this may
    // be a little to the side. In steps from the patch's corner.
    [[nodiscard]] FarPoint find_far_point(const GroundGrid& coarse, std::int64_t x, std::int64_t z,
                                          const Part& part) {
        const std::int64_t block_steps = 2 * steps_per_block_;
        const std::int32_t squares = patch_.block_count / 2;
        const auto k =
            static_cast<std::int32_t>(std::min<std::int64_t>(x / block_steps, squares - 1));
        const auto l =
            static_cast<std::int32_t>(std::min<std::int64_t>(z / block_steps, squares - 1));
        land::CutPlace place{
            .x = static_cast<std::int32_t>(x - (k * block_steps)),
            .z = static_cast<std::int32_t>(z - (l * block_steps)),
            .terrace = {},
        };
        const std::int32_t from_x = place.x;
        const std::int32_t from_z = place.z;
        // Cut squares differ slightly from the plain slope.
        std::optional<float> drawn;
        if (coarse.has_beds()) {
            if (CoarseSquare* bigger = find_coarse_square(coarse, k, l)) {
                place = part.edge != nullptr
                            ? bigger->walls.find_nearest(place.x, place.z, *part.edge, part.top)
                            : bigger->walls.find_nearest(place.x, place.z, part.terrace);
                drawn = find_drawn_height(bigger->cut, place);
            } else {
                place.terrace = coarse.get_ground(k, l).terrace;
            }
        }
        if (!drawn) {
            drawn = find_side_height(coarse, k, l, place);
        }
        const float u = static_cast<float>(place.x) / static_cast<float>(block_steps);
        const float v = static_cast<float>(place.z) / static_cast<float>(block_steps);
        std::array<float, 4> heights{};
        std::array<render::Vec3, 4> normals;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            heights.at(corner) = coarse.get_height(k + kCorner.at(corner)[0],
                                                   l + kCorner.at(corner)[1], place.terrace);
            normals.at(corner) = coarse.get_normal(k + kCorner.at(corner)[0],
                                                   l + kCorner.at(corner)[1], place.terrace);
        }
        const render::Vec3 north = normals[0] + ((normals[1] - normals[0]) * u);
        const render::Vec3 south = normals[2] + ((normals[3] - normals[2]) * u);
        return {
            .height = drawn.value_or(world::interpolate_top(heights, u, v)),
            .normal = render::normalize(north + ((south - north) * v)),
            .east = static_cast<float>(place.x - from_x) / static_cast<float>(block_steps),
            .south = static_cast<float>(place.z - from_z) / static_cast<float>(block_steps),
        };
    }

    [[nodiscard]] render::Color get_far_color(const GroundGrid& coarse, std::int32_t i,
                                              std::int32_t j, land::Terrace terrace) const {
        const std::int32_t k = i / 2;
        const std::int32_t l = j / 2;
        land::Terrace terrace_drawn;
        if (coarse.has_beds()) {
            std::array<land::Terrace, 4> terraces;
            for (std::size_t corner = 0; corner < 4; ++corner) {
                terraces.at(corner) =
                    coarse.get_ground(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1]).terrace;
            }
            const auto [low, high] = std::ranges::minmax_element(terraces);
            terrace_drawn = std::clamp(
                coarse.get_beds().has_small_beds ? terrace : land::Terrace{.great = terrace.great},
                *low, *high);
        }
        std::array<std::int32_t, 4> tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = coarse.get_steps(k + kCorner.at(corner)[0], l + kCorner.at(corner)[1],
                                               terrace_drawn);
        }
        const std::int32_t block = coarse.get_block_size();
        const bool is_light =
            (world::divide_down(patch_.x, block) + k + world::divide_down(patch_.z, block) + l) %
                2 ==
            0;
        return get_ground_color(land::choose_surface(tops, block), is_light);
    }

    [[nodiscard]] Point make_point(std::int64_t x, std::int64_t z, float height,
                                   render::Vec3 normal, const Part& part) {
        Point found{
            .position = get_position(x, z, height),
            .normal = normal,
            .far_height = 0.0F,
            .far_normal = {},
        };
        if (coarse_) {
            const FarPoint form = find_far_point(*coarse_, x, z, part);
            found.far_height = form.height - get_base_height();
            found.far_normal = form.normal;
            found.far_east = form.east;
            found.far_south = form.south;
        }
        return found;
    }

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

    // The corners go around the edge in either direction. `out` points away
    // from the front. Without `far_color`, it looks the same in the far form.
    void add_face(std::vector<Point> corners, render::Vec3 out, render::Color color,
                  std::optional<render::Color> far_color = std::nullopt) {
        if (corners.size() < 3) {
            return;
        }
        render::Vec3 block_steps;
        for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
            block_steps = block_steps + render::compute_cross(
                                            corners.at(i).position - corners.at(0).position,
                                            corners.at(i + 1).position - corners.at(0).position);
        }
        if (render::compute_dot(block_steps, block_steps) <= 0.0F) {
            return;
        }
        render::Vec3 normal = render::normalize(block_steps);
        if (render::compute_dot(normal, out) < 0.0F) {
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
        if (land::is_in_hole(patch_.land, patch_.x + (i * patch_.block_size),
                             patch_.z + (j * patch_.block_size), patch_.block_size)) {
            return;
        }
        land::LandSquare square{.corners = {}, .rise = {}, .block_size = patch_.block_size};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t at_i = i + kCorner.at(corner)[0];
            const std::int32_t at_j = j + kCorner.at(corner)[1];
            square.corners.at(corner) = &fine_.get_ground(at_i, at_j);
            square.rise.at(corner) = get_rise(at_i, at_j);
        }
        const bool is_light = (world::divide_down(patch_.x, patch_.block_size) + i +
                               world::divide_down(patch_.z, patch_.block_size) + j) %
                                  2 ==
                              0;
        if (!land::should_cut(square, patch_.has_hollows)) {
            add_slope(i, j, is_light);
            return;
        }
        const land::CutSquare cut = land::cut_square(map_, square, patch_.has_hollows);
        for (const land::CutPart& part : cut.parts) {
            add_part(i, j, cut, part, is_light);
        }
        for (const land::CutWall& wall : cut.walls) {
            add_wall(i, j, cut, wall);
        }
    }

    // Four triangles around the middle, because the far form may be split
    // along the other diagonal.
    void add_slope(std::int32_t i, std::int32_t j, bool is_light) {
        const land::Terrace terrace = fine_.get_ground(i, j).terrace;
        std::array<std::int32_t, 4> steps{};
        std::array<render::Vec3, 4> normals;
        render::Vec3 middle_normal;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t at_i = i + kCorner.at(corner)[0];
            const std::int32_t at_j = j + kCorner.at(corner)[1];
            steps.at(corner) = fine_.get_steps(at_i, at_j, fine_.get_ground(at_i, at_j).terrace);
            normals.at(corner) = fine_.get_normal(at_i, at_j, fine_.get_ground(at_i, at_j).terrace);
            middle_normal = middle_normal + normals.at(corner);
        }
        const render::Color color =
            get_ground_color(land::choose_surface(steps, patch_.block_size), is_light);
        const render::Color far_color = coarse_ ? get_far_color(*coarse_, i, j, terrace) : color;
        const bool ridge_nw_se = steps[0] + steps[3] >= steps[1] + steps[2];
        const float middle =
            convert_to_metres(ridge_nw_se ? steps[0] + steps[3] : steps[1] + steps[2]) * 0.5F;
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (std::size_t corner = 0; corner < 4; ++corner) {
            add_corner(make_point((i + kCorner.at(corner)[0]) * steps_per_block_,
                                  (j + kCorner.at(corner)[1]) * steps_per_block_,
                                  convert_to_metres(steps.at(corner)), normals.at(corner),
                                  {.terrace = terrace}),
                       color, far_color);
        }
        add_corner(make_point((i * steps_per_block_) + (steps_per_block_ / 2),
                              (j * steps_per_block_) + (steps_per_block_ / 2), middle,
                              render::normalize(middle_normal), {.terrace = terrace}),
                   color, far_color);
        // Counter-clockwise from above.
        for (const std::uint32_t corner : {0U, 4U, 1U, 1U, 4U, 3U, 3U, 4U, 2U, 2U, 4U, 0U}) {
            mesh_.indices.push_back(first + corner);
        }
    }

    void add_part(std::int32_t i, std::int32_t j, const land::CutSquare& cut,
                  const land::CutPart& part, bool is_light) {
        std::array<render::Vec3, 4> normals;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            normals.at(corner) = fine_.get_normal(i + kCorner.at(corner)[0],
                                                  j + kCorner.at(corner)[1], part.terrace);
        }
        const render::Color color = get_ground_color(part.surface, is_light);
        const render::Color far_color =
            coarse_ ? get_far_color(*coarse_, i, j, part.terrace) : color;
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        std::vector<Point> floor;
        std::vector<Point> roof;
        for (const land::CutNode& node : part.nodes) {
            const std::int64_t x = (i * steps_per_block_) + node.x;
            const std::int64_t z = (j * steps_per_block_) + node.z;
            const float u = static_cast<float>(node.x) / static_cast<float>(steps_per_block_);
            const float v = static_cast<float>(node.z) / static_cast<float>(steps_per_block_);
            const render::Vec3 north = normals[0] + ((normals[1] - normals[0]) * u);
            const render::Vec3 south = normals[2] + ((normals[3] - normals[2]) * u);
            // On an edge, the ground is at the top or the foot of a wall. If
            // the wall has no height, both are the foot.
            Part top{.terrace = part.terrace};
            Part under{.terrace = part.terrace_below};
            if (node.edge >= 0) {
                const land::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
                if (edge.above == part.terrace) {
                    top = {.terrace = part.terrace, .edge = &edge, .top = edge.top != edge.foot};
                    under = {.terrace = part.terrace_below, .edge = &edge, .top = false};
                } else if (edge.below == part.terrace) {
                    top = {.terrace = part.terrace, .edge = &edge, .top = false};
                }
            }
            add_corner(make_point(x, z, convert_to_metres(node.top),
                                  render::normalize(north + ((south - north) * v)), top),
                       color, far_color);
            // The far form has no hollows. Their floor and roof join the
            // terrace below.
            if (part.has_hollow) {
                floor.push_back(make_point(x, z, convert_to_metres(node.floor), {}, under));
                roof.push_back(make_point(x, z, convert_to_metres(node.roof), {}, under));
            }
        }
        for (std::uint32_t k = 2; k < part.nodes.size(); ++k) {
            mesh_.indices.insert(mesh_.indices.end(), {first, first + k - 1, first + k});
        }
        // In the far form, the floor can become part of the ground, so it has
        // the colour of the ground there.
        add_face(std::move(floor), {0.0F, 1.0F, 0.0F},
                 get_ground_color(world::Surface::Stone, is_light), far_color);
        add_face(std::move(roof), {0.0F, -1.0F, 0.0F}, get_wall_color(world::Surface::Stone));
    }

    // A wall can have no height here but some in the far form, or the other
    // way around.
    void add_wall(std::int32_t i, std::int32_t j, const land::CutSquare& cut,
                  const land::CutWall& wall) {
        const land::BedEdge* edge =
            wall.edge >= 0 ? &cut.edges[static_cast<std::size_t>(wall.edge)] : nullptr;
        const auto at = [&](std::size_t end, std::int32_t height, land::Terrace terrace_drawn,
                            bool top) {
            return make_point((i * steps_per_block_) + wall.x.at(end),
                              (j * steps_per_block_) + wall.z.at(end), convert_to_metres(height),
                              {}, {.terrace = terrace_drawn, .edge = edge, .top = top});
        };
        // `from` is the corner where the triangles start.
        std::vector<Point> corners = {
            at(0, wall.low[0], wall.low_terrace, false),
            at(1, wall.low[1], wall.low_terrace, false),
        };
        std::size_t from = 0;
        if (wall.split[1] != wall.low[1]) {
            from = corners.size();
            corners.push_back(at(1, wall.split[1], wall.low_terrace, false));
        }
        corners.push_back(at(1, wall.high[1], wall.high_terrace, true));
        const std::size_t top_of_first = corners.size();
        corners.push_back(at(0, wall.high[0], wall.high_terrace, true));
        if (wall.split[0] != wall.low[0]) {
            from = corners.size();
            corners.push_back(at(0, wall.split[0], wall.low_terrace, false));
        }
        // Only skips walls that are exactly flat. Skipping nearly flat ones
        // would leave gaps.
        const auto flat = [](float low, float high) { return high == low; };
        const bool flat_here = wall.high[0] <= wall.low[0] && wall.high[1] <= wall.low[1];
        const bool flat_far =
            !coarse_ || (flat(corners[0].far_height, corners[top_of_first].far_height) &&
                         flat(corners[1].far_height, corners[top_of_first - 1].far_height));
        if (flat_here && flat_far) {
            return;
        }
        // Makes the corners counter-clockwise from the front.
        const render::Vec3 line = corners[1].position - corners[0].position;
        render::Vec3 facing = render::normalize({-line.z, 0.0F, line.x});
        if ((facing.x * wall.out_x) + (facing.z * wall.out_z) < 0.0F) {
            std::ranges::reverse(corners);
            from = corners.size() - 1 - from;
            facing = facing * -1.0F;
        }
        const render::Color color = get_wall_color(world::Surface::Stone);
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
    const land::MapLand& map_;
    std::int64_t steps_per_block_;
    GroundGrid fine_;
    std::optional<GroundGrid> coarse_;
    std::vector<std::int64_t> rises_;
    std::vector<std::optional<CoarseSquare>> coarse_squares_;
    std::vector<bool> is_known_;
    render::MeshData mesh_;
};

} // namespace

render::MeshData make_map_mesh(const LandPatch& patch, world::Cell origin) {
    return MapMesher(patch, origin).make_mesh();
}

} // namespace view
