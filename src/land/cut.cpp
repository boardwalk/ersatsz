#include "land/cut.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <utility>

namespace land {

namespace {

constexpr std::int64_t kOne = 65536;
// In cells, for the one bed in three that is undercut all along.
constexpr std::int64_t kSmallUndercut = 4;
constexpr std::int64_t kGreatUndercut = 10;
// Each bed scales its hollows by a share of its own, in 256ths.
constexpr std::int64_t kMinReachShare = 128;
constexpr std::int64_t kMaxReachShare = 384;
// The deepest a hollow goes, in times its height.
constexpr std::int64_t kMaxDepthRatio = 2;

// In 256ths of a cell.
std::int64_t get_max_reach(const MapLand::Ground& at) {
    return (std::max(kGreatUndercut * 256, std::int64_t{at.alcove}) * kMaxReachShare) / 256;
}
// In steps: a metre.
constexpr std::int32_t kMinHollowHeight = 2 * world::kStepsPerCell;

std::int64_t divide_down(std::int64_t value, std::int64_t by) {
    if (by == 0) {
        return 0;
    }
    const std::int64_t whole = value / by;
    return (value % by != 0 && (value < 0) != (by < 0)) ? whole - 1 : whole;
}

std::int64_t divide_up(std::int64_t value, std::int64_t by) {
    return -divide_down(-value, by);
}

// Goes from `first` to `second` over `n` steps.
std::int64_t interpolate(std::int64_t first, std::int64_t second, std::int64_t t, std::int64_t n) {
    return first + divide_down((second - first) * t, n);
}

// Never at an end, so that nothing cut off a line has no length.
std::int64_t find_crossing(std::int64_t first, std::int64_t second, std::int64_t level,
                           std::int64_t n) {
    const std::int64_t t = first < level ? divide_up((level - first) * n, second - first)
                                         : divide_down((level - first) * n, second - first) + 1;
    return std::clamp<std::int64_t>(t, 1, n - 1);
}

// Values at a square's corners, north-west, north-east, south-west,
// south-east, and its middle.
using FivePoints = std::array<std::int64_t, 5>;

// The middle lies on whichever diagonal makes a ridge.
std::int64_t compute_ridge_height(const FivePoints& top) {
    return top[0] + top[3] >= top[1] + top[2] ? divide_down(top[0] + top[3], 2)
                                              : divide_down(top[1] + top[2], 2);
}

std::int64_t compute_average(const FivePoints& of) {
    return divide_down(of[0] + of[1] + of[2] + of[3], 4);
}

// Three of the five points, counter-clockwise from above, with the middle
// second.
using Triangle = std::array<std::size_t, 3>;
constexpr std::array<Triangle, 4> kTriangles = {
    Triangle{0, 4, 1},
    Triangle{1, 4, 3},
    Triangle{3, 4, 2},
    Triangle{2, 4, 0},
};

class Cutter {
public:
    Cutter(const MapLand& land, const LandSquare& square, bool hollows)
        : land_(land), square_(square), beds_(land.get_bedding(square.block_size)),
          size_(std::int64_t{square.block_size} * world::kStepsPerCell) {
        std::size_t lowest = 0;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            smooth_.at(corner) = square.corners.at(corner)->bed_smooth;
            if (smooth_.at(corner) < smooth_.at(lowest)) {
                lowest = corner;
            }
        }
        smooth_[4] = compute_average(smooth_);
        lowest_terrace_ = square.corners.at(lowest)->terrace;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            terraces_.at(corner) = square.corners.at(corner)->terrace;
        }
        terraces_[4] = find_terrace(beds_, smooth_[4]);
        const std::int64_t highest = *std::max_element(smooth_.begin(), smooth_.begin() + 4);
        if (hollows && is_near_edge()) {
            // The hollow of the edge below may reach in under the square.
            const BedEdge under = find_edge_below(beds_, smooth_.at(lowest));
            if (land_.get_hollow_height(under) >= kMinHollowHeight) {
                add_rim(under, true);
            }
        }
        for (const BedEdge& edge : find_bed_edges(beds_, smooth_.at(lowest), highest)) {
            add_rim(edge, hollows);
        }
    }

    [[nodiscard]] CutSquare cut() {
        for (const Triangle& triangle : kTriangles) {
            triangle_ = triangle;
            std::vector<Node> rest = {make_corner(0), make_corner(1), make_corner(2)};
            for (std::size_t rim = 0; rim < rims_.size(); ++rim) {
                Split split = divide(rest, smooth_, rims_[rim].edge.height,
                                     static_cast<std::int32_t>(rim), false);
                add_strip(split.below, rim);
                rest = std::move(split.above);
            }
            add_strip(rest, rims_.size());
        }
        for (const Rim& rim : rims_) {
            result_.edges.push_back(rim.edge);
        }
        return std::move(result_);
    }

    [[nodiscard]] CutPlace find_nearest(std::int64_t x, std::int64_t z, Terrace terrace,
                                        const BedEdge* edge, bool top) {
        const Node at = find_node(x, z);
        const TerraceRange span = get_terraces(at);
        if (edge != nullptr) {
            const Terrace under = span.clamp(convert_terrace(edge->below));
            const Terrace over = span.clamp(convert_terrace(edge->above));
            // Does this square have the same wall?
            if (const Rim* same = under != over ? find_rim_below(over) : nullptr) {
                return make_place(find_contour(at, same->edge.height), top ? over : under);
            }
            terrace = top ? edge->above : edge->below;
        }
        const Terrace on = span.clamp(convert_terrace(terrace));
        const std::int64_t smooth = get_value(at, smooth_);
        for (const Rim& rim : rims_) {
            // On the wrong side of one of the terrace's own edges.
            if ((rim.edge.above == on && smooth < rim.edge.height) ||
                (rim.edge.below == on && smooth >= rim.edge.height)) {
                return make_place(find_contour(at, rim.edge.height), on);
            }
        }
        return make_place(at, on);
    }

private:
    // An edge and the hollow under it, which reaches in as far as `back` is
    // below the edge.
    struct Rim {
        BedEdge edge;
        bool has_hollow = false;
        // True for a kind of bed that has hollows, even if there is none here.
        bool can_have_hollow = false;
        FivePoints floor{};
        FivePoints roof{};
        FivePoints back{};
    };

    // A place on the triangle being cut: at a corner, on a side at `distance`,
    // or inside it.
    struct Node {
        std::int64_t x = 0;
        std::int64_t z = 0;
        std::int32_t corner = -1;
        std::int32_t side = -1;
        std::int64_t distance = 0;
        std::int32_t edge = -1;
        bool is_back = false;
    };

    // Always runs the same way, whichever triangle has it.
    struct Side {
        std::int32_t first = 0;
        std::int32_t second = 0;
        std::int64_t length = 0;
    };

    struct Split {
        std::vector<Node> below;
        std::vector<Node> above;
    };

    // The terraces that the square has at a place.
    struct TerraceRange {
        Terrace low;
        Terrace high;

        [[nodiscard]] Terrace clamp(Terrace to) const {
            return std::clamp(to, low, high);
        }
    };

    [[nodiscard]] TerraceRange get_terraces(const Node& at) const {
        std::optional<TerraceRange> span;
        for (std::int32_t slot = 0; slot < 3; ++slot) {
            if (!is_connected(at, slot)) {
                continue;
            }
            const Terrace here = terraces_.at(get_point_index(slot));
            span = span ? TerraceRange{.low = std::min(span->low, here),
                                       .high = std::max(span->high, here),}
                        : TerraceRange{.low = here, .high = here};
        }
        return span.value_or(TerraceRange{.low = lowest_terrace_, .high = lowest_terrace_});
    }

    // Drops the small beds if blocks of this size do not show them.
    [[nodiscard]] Terrace convert_terrace(Terrace of) const {
        return beds_.has_small_beds ? of : Terrace{.great = of.great};
    }

    [[nodiscard]] const Rim* find_rim_below(Terrace terrace) const {
        for (const Rim& rim : rims_) {
            if (rim.edge.above == terrace) {
                return &rim;
            }
        }
        return nullptr;
    }

    [[nodiscard]] static CutPlace make_place(const Node& node, Terrace on) {
        return {
            .x = static_cast<std::int32_t>(node.x),
            .z = static_cast<std::int32_t>(node.z),
            .terrace = on,
        };
    }

    [[nodiscard]] std::size_t get_point_index(std::int32_t slot) const {
        return triangle_.at(static_cast<std::size_t>(slot));
    }

    // Can a hollow reach in from the edge below?
    [[nodiscard]] bool is_near_edge() const {
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const MapLand::Ground& ground = *square_.corners.at(corner);
            if (ground.terrace == lowest_terrace_ && ground.bed_strength >= kOne &&
                ground.above_edge * 2 * square_.block_size * 256 <
                    get_max_reach(ground) * square_.rise.at(corner)) {
                return true;
            }
        }
        return false;
    }

    void add_rim(const BedEdge& edge, bool hollows) {
        Rim rim{.edge = edge};
        rim.has_hollow = hollows && land_.get_hollow_height(edge) >= kMinHollowHeight;
        if (rim.has_hollow) {
            // At most half way to the next edge up.
            const std::int64_t max_rise =
                (find_edge_above(beds_, edge.height).height - edge.height) / 2;
            const std::int64_t share =
                kMinReachShare + ((edge.chance >> 4U) % (kMaxReachShare - kMinReachShare + 1));
            const std::int64_t undercut =
                edge.chance % 3 == 0 ? (edge.is_great ? kGreatUndercut : kSmallUndercut) * 256 : 0;
            const std::int64_t max_reach = kMaxDepthRatio * 2 * land_.get_hollow_height(edge);
            for (std::size_t corner = 0; corner < 4; ++corner) {
                const MapLand::Ground& ground = *square_.corners.at(corner);
                const std::int32_t floor = land_.get_bedded_top(ground, edge.foot);
                rim.floor.at(corner) = std::max(floor, 0);
                rim.roof.at(corner) = std::max(land_.get_bedded_top(ground, edge.roof), 0);
                const std::int64_t reach = std::min(
                    (std::max(undercut, std::int64_t{ground.alcove}) * share) / 256, max_reach);
                const std::int64_t rise =
                    ground.bed_strength >= kOne && floor > 0
                        ? std::min(divide_down(reach * square_.rise.at(corner),
                                               2 * std::int64_t{square_.block_size} * 256),
                                   max_rise)
                        : 0;
                rim.back.at(corner) = smooth_.at(corner) - rise;
            }
            rim.floor[4] = compute_ridge_height(rim.floor);
            rim.roof[4] = compute_ridge_height(rim.roof);
            rim.back[4] = compute_average(rim.back);
            rim.can_have_hollow = true;
            // A hollow that goes in nowhere is no hollow.
            rim.has_hollow = rim.back != smooth_;
        }
        rims_.push_back(rim);
    }

    [[nodiscard]] FivePoints get_tops(Terrace terrace) {
        for (const auto& [known, tops] : tops_) {
            if (known == terrace) {
                return tops;
            }
        }
        FivePoints tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = get_terrace_top(land_, beds_, *square_.corners.at(corner), terrace);
        }
        tops[4] = compute_ridge_height(tops);
        tops_.emplace_back(terrace, tops);
        return tops;
    }

    [[nodiscard]] std::array<std::int64_t, 2> get_point(std::size_t which) const {
        if (which == 4) {
            return {size_ / 2, size_ / 2};
        }
        return {which % 2 == 1 ? size_ : 0, which >= 2 ? size_ : 0};
    }

    [[nodiscard]] Node make_corner(std::int32_t slot) const {
        const auto [x, z] = get_point(get_point_index(slot));
        return {.x = x, .z = z, .corner = slot};
    }

    [[nodiscard]] Side get_side(std::int32_t side_index) const {
        if (side_index == 0) {
            return {.first = 0, .second = 1, .length = size_ / 2};
        }
        if (side_index == 1) {
            return {.first = 2, .second = 1, .length = size_ / 2};
        }
        return triangle_[0] < triangle_[2] ? Side{.first = 0, .second = 2, .length = size_}
                                           : Side{.first = 2, .second = 0, .length = size_};
    }

    [[nodiscard]] std::optional<std::int64_t> find_on_side(const Node& node,
                                                           std::int32_t side_index) const {
        const Side side = get_side(side_index);
        if (node.corner >= 0) {
            if (node.corner == side.first) {
                return 0;
            }
            if (node.corner == side.second) {
                return side.length;
            }
            return std::nullopt;
        }
        if (node.side == side_index) {
            return node.distance;
        }
        return std::nullopt;
    }

    [[nodiscard]] Node make_side_node(std::int32_t side_index, std::int64_t distance) const {
        const Side side = get_side(side_index);
        const auto [x0, z0] = get_point(get_point_index(side.first));
        const auto [x1, z1] = get_point(get_point_index(side.second));
        // A side runs along the grid or diagonally, so a step along it is a
        // step each way.
        const auto sign = [](std::int64_t from, std::int64_t to) {
            return static_cast<std::int64_t>(to > from) - static_cast<std::int64_t>(to < from);
        };
        return {
            .x = x0 + (sign(x0, x1) * distance),
            .z = z0 + (sign(z0, z1) * distance),
            .side = side_index,
            .distance = distance,
        };
    }

    [[nodiscard]] Node find_node(std::int64_t x, std::int64_t z) {
        if (const std::optional<Node> found = find_on_border(x, z)) {
            return *found;
        }
        if (const std::optional<Node> found = find_on_spoke(x, z)) {
            return *found;
        }
        const bool north_east = x > z;
        const bool north_west = x + z < size_;
        // The diagonals divide the square into north, east, south and west.
        constexpr std::array<std::size_t, 4> which = {2, 3, 1, 0};
        triangle_ = kTriangles.at(which.at((north_east ? 2U : 0U) + (north_west ? 1U : 0U)));
        return {.x = x, .z = z};
    }

    [[nodiscard]] std::optional<Node> find_on_border(std::int64_t x, std::int64_t z) {
        const bool east = x == size_;
        const bool south = z == size_;
        const bool east_or_west = x == 0 || east;
        const bool north_or_south = z == 0 || south;
        if (east_or_west && north_or_south) {
            // Each corner of the square is the first corner of one triangle.
            constexpr std::array<std::size_t, 4> first_of = {0, 1, 3, 2};
            triangle_ = kTriangles.at(first_of.at((east ? 1U : 0U) + (south ? 2U : 0U)));
            return make_corner(0);
        }
        if (north_or_south) {
            triangle_ = kTriangles.at(south ? 2 : 0);
            return make_side_node(2, x);
        }
        if (east_or_west) {
            triangle_ = kTriangles.at(east ? 1 : 3);
            return make_side_node(2, z);
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Node> find_on_spoke(std::int64_t x, std::int64_t z) {
        const bool west_half = 2 * x < size_;
        if (2 * x == size_ && 2 * z == size_) {
            triangle_ = kTriangles[0];
            return make_corner(1);
        }
        if (x == z) {
            triangle_ = kTriangles.at(west_half ? 0 : 1);
            return west_half ? make_side_node(0, x) : make_side_node(1, size_ - x);
        }
        if (x + z == size_) {
            triangle_ = kTriangles.at(west_half ? 2 : 1);
            return west_half ? make_side_node(1, x) : make_side_node(0, size_ - x);
        }
        return std::nullopt;
    }

    [[nodiscard]] bool is_connected(const Node& node, std::int32_t slot) const {
        if (node.corner >= 0) {
            return node.corner == slot;
        }
        if (node.side >= 0) {
            const Side side = get_side(node.side);
            return side.first == slot || side.second == slot;
        }
        return true;
    }

    // Finds the nearest place where the smooth ground is at `level`, staying
    // on whatever `at` is on.
    [[nodiscard]] Node find_contour(const Node& at, std::int64_t level) const {
        const auto crosses = [&](std::int32_t which) {
            const Side line = get_side(which);
            return (smooth_.at(get_point_index(line.first)) < level) !=
                   (smooth_.at(get_point_index(line.second)) < level);
        };
        const auto crossed_on = [&](std::int32_t which) {
            const Side line = get_side(which);
            return make_side_node(which, find_crossing(smooth_.at(get_point_index(line.first)),
                                                       smooth_.at(get_point_index(line.second)),
                                                       level, line.length));
        };
        if (at.corner >= 0) {
            return at;
        }
        if (at.side >= 0) {
            return crosses(at.side) ? crossed_on(at.side) : at;
        }
        std::array<Node, 3> ends;
        std::size_t count = 0;
        for (std::int32_t which = 0; which < 3; ++which) {
            if (crosses(which)) {
                ends.at(count++) = crossed_on(which);
            }
        }
        if (count < 2) {
            return at;
        }
        const auto along_x = static_cast<double>(ends[1].x - ends[0].x);
        const auto along_z = static_cast<double>(ends[1].z - ends[0].z);
        const double length = (along_x * along_x) + (along_z * along_z);
        if (length <= 0.0) {
            return ends[0];
        }
        const double share = std::clamp(((static_cast<double>(at.x - ends[0].x) * along_x) +
                                         (static_cast<double>(at.z - ends[0].z) * along_z)) /
                                            length,
                                        0.0, 1.0);
        return {
            .x = ends[0].x + std::llround(along_x * share),
            .z = ends[0].z + std::llround(along_z * share),
        };
    }

    // Along a side only the side's two ends count, so that neighbours agree.
    [[nodiscard]] std::int64_t get_value(const Node& node, const FivePoints& of) const {
        if (node.corner >= 0) {
            return of.at(get_point_index(node.corner));
        }
        if (node.side >= 0) {
            const Side line = get_side(node.side);
            return interpolate(of.at(get_point_index(line.first)),
                               of.at(get_point_index(line.second)), node.distance, line.length);
        }
        const auto [x0, z0] = get_point(triangle_[0]);
        const auto [x1, z1] = get_point(triangle_[1]);
        const auto [x2, z2] = get_point(triangle_[2]);
        const std::int64_t whole = ((x1 - x0) * (z2 - z0)) - ((x2 - x0) * (z1 - z0));
        const std::int64_t towards_1 = ((node.x - x0) * (z2 - z0)) - ((x2 - x0) * (node.z - z0));
        const std::int64_t towards_2 = ((x1 - x0) * (node.z - z0)) - ((node.x - x0) * (z1 - z0));
        const std::int64_t at_0 = of.at(triangle_[0]);
        return at_0 + divide_down(((of.at(triangle_[1]) - at_0) * towards_1) +
                                      ((of.at(triangle_[2]) - at_0) * towards_2),
                                  whole);
    }

    // Of length one, or zero if it is level.
    [[nodiscard]] std::array<float, 2> compute_downhill(const FivePoints& of) const {
        const auto [x0, z0] = get_point(triangle_[0]);
        const auto [x1, z1] = get_point(triangle_[1]);
        const auto [x2, z2] = get_point(triangle_[2]);
        const auto rise_1 = static_cast<double>(of.at(triangle_[1]) - of.at(triangle_[0]));
        const auto rise_2 = static_cast<double>(of.at(triangle_[2]) - of.at(triangle_[0]));
        const auto area = static_cast<double>(((x1 - x0) * (z2 - z0)) - ((x2 - x0) * (z1 - z0)));
        const double east =
            ((rise_1 * static_cast<double>(z2 - z0)) - (rise_2 * static_cast<double>(z1 - z0))) /
            area;
        const double south =
            ((rise_2 * static_cast<double>(x1 - x0)) - (rise_1 * static_cast<double>(x2 - x0))) /
            area;
        const double length = std::sqrt((east * east) + (south * south));
        if (length <= 0.0) {
            return {0.0F, 0.0F};
        }
        return {static_cast<float>(-east / length), static_cast<float>(-south / length)};
    }

    [[nodiscard]] Node find_level_crossing(const Node& here, const Node& next, const FivePoints& of,
                                           std::int64_t level) const {
        for (std::int32_t which = 0; which < 3; ++which) {
            const std::optional<std::int64_t> a = find_on_side(here, which);
            const std::optional<std::int64_t> b = find_on_side(next, which);
            if (a && b) {
                const Side line = get_side(which);
                // Both are on one side: use the side's own crossing, which its
                // neighbour shares.
                const std::int64_t t =
                    find_crossing(of.at(get_point_index(line.first)),
                                  of.at(get_point_index(line.second)), level, line.length);
                return make_side_node(which, std::clamp(t, std::min(*a, *b), std::max(*a, *b)));
            }
        }
        const std::int64_t from = get_value(here, of);
        const std::int64_t whole = get_value(next, of) - from;
        return {
            .x = here.x + divide_down((next.x - here.x) * (level - from), whole),
            .z = here.z + divide_down((next.z - here.z) * (level - from), whole),
        };
    }

    [[nodiscard]] Split divide(const std::vector<Node>& ring, const FivePoints& of,
                               std::int64_t level, std::int32_t edge, bool back) const {
        // On the edge's own line rounding can put a place on either side, so
        // there it counts as over the hollow if the hollow goes in at all.
        const auto is_above = [&](const Node& node) {
            if (back && node.edge == edge) {
                return get_value(node, of) >= get_value(node, smooth_);
            }
            return get_value(node, of) >= level;
        };
        Split split;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Node& here = ring[i];
            const Node& next = ring[(i + 1) % ring.size()];
            const bool here_is_above = is_above(here);
            (here_is_above ? split.above : split.below).push_back(here);
            if (here_is_above == is_above(next)) {
                continue;
            }
            Node crossing = find_level_crossing(here, next, of, level);
            crossing.edge = back ? -1 : edge;
            if (back && here.edge >= 0 && here.edge == next.edge) {
                // End at a corner the line already has, so that no side gets
                // an extra corner part of the way along.
                crossing = here_is_above ? next : here;
            } else if (back) {
                for (const Node* corner : {&here, &next}) {
                    if (corner->x == crossing.x && corner->z == crossing.z) {
                        crossing = *corner;
                    }
                }
            }
            crossing.is_back = back;
            split.below.push_back(crossing);
            split.above.push_back(crossing);
        }
        return split;
    }

    // Adds the ground between two edges, divided at the back of the hollow
    // under it.
    void add_strip(const std::vector<Node>& ring, std::size_t strip) {
        if (ring.size() < 3) {
            return;
        }
        if (strip > 0 && rims_[strip - 1].has_hollow) {
            const Rim& rim = rims_[strip - 1];
            const Split split =
                divide(ring, rim.back, rim.edge.height, static_cast<std::int32_t>(strip) - 1, true);
            add_part(split.below, strip, true);
            add_part(split.above, strip, false);
            return;
        }
        add_part(ring, strip, false);
    }

    void add_part(const std::vector<Node>& ring, std::size_t strip, bool hollow) {
        if (ring.size() < 3) {
            return;
        }
        const Rim* rim = strip > 0 ? &rims_[strip - 1] : nullptr;
        const std::int32_t edge_index = static_cast<std::int32_t>(strip) - 1;
        Terrace terrace = lowest_terrace_;
        if (rim != nullptr) {
            terrace = rim->edge.above;
        } else if (!rims_.empty()) {
            terrace = rims_[0].edge.below;
        }
        const FivePoints tops = get_tops(terrace);
        const bool is_bend = rim != nullptr && rim->edge.top == rim->edge.foot;
        std::vector<std::int64_t> feet;
        const std::vector<CutNode> nodes =
            make_corners(ring, rim, edge_index, tops, hollow, is_bend, feet);
        // An empty hollow has no wall here, but its back may close the hollow
        // in the next triangle.
        const bool is_empty_hollow = hollow && !has_area(nodes);
        if (rim != nullptr) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const std::size_t j = (i + 1) % ring.size();
                if (!is_bend && !is_empty_hollow && ring[i].edge == edge_index &&
                    ring[j].edge == edge_index) {
                    add_bed_wall(ring, nodes, feet, i, j, *rim, terrace, hollow);
                }
                if (hollow && ring[i].is_back && ring[j].is_back &&
                    (!is_empty_hollow || is_along_side(ring[i], ring[j]))) {
                    add_back(ring, nodes, i, j, *rim);
                }
            }
        }
        add_ground(nodes, terrace, hollow, rim != nullptr ? rim->edge.below : terrace, tops);
    }

    [[nodiscard]] static bool has_area(const std::vector<CutNode>& nodes) {
        std::int64_t twice = 0;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const CutNode& here = nodes[i];
            const CutNode& next = nodes[(i + 1) % nodes.size()];
            twice += (std::int64_t{here.x} * next.z) - (std::int64_t{next.x} * here.z);
        }
        return twice != 0;
    }

    void add_bed_wall(const std::vector<Node>& ring, const std::vector<CutNode>& nodes,
                      const std::vector<std::int64_t>& feet, std::size_t i, std::size_t j,
                      const Rim& rim, Terrace terrace, bool hollow) {
        const std::array<std::int32_t, 2> low = {
            hollow ? nodes[i].roof : static_cast<std::int32_t>(feet[i]),
            hollow ? nodes[j].roof : static_cast<std::int32_t>(feet[j]),
        };
        const std::size_t before = result_.walls.size();
        add_wall(nodes[i], nodes[j], low, {nodes[i].top, nodes[j].top}, rim.edge.below, terrace,
                 compute_downhill(smooth_), nodes[i].edge);
        if (!hollow && rim.can_have_hollow && result_.walls.size() > before) {
            divide_wall(result_.walls.back(), 0,
                        static_cast<std::int32_t>(get_value(ring[i], rim.roof)));
            divide_wall(result_.walls.back(), 1,
                        static_cast<std::int32_t>(get_value(ring[j], rim.roof)));
        }
    }

    // Faces into the hollow, or out of the triangle if the hollow has no width
    // here.
    void add_back(const std::vector<Node>& ring, const std::vector<CutNode>& nodes, std::size_t i,
                  std::size_t j, const Rim& rim) {
        add_wall(nodes[i], nodes[j], {nodes[i].floor, nodes[j].floor},
                 {nodes[i].roof, nodes[j].roof}, rim.edge.below, rim.edge.below,
                 is_along_side(ring[i], ring[j]) ? compute_outward(ring[i], ring[j])
                                                 : compute_inward(ring, ring[i], ring[j]),
                 -1);
    }

    // Also fills `feet` with the ground below the edge at each corner on its
    // line.
    [[nodiscard]] std::vector<CutNode> make_corners(const std::vector<Node>& ring, const Rim* rim,
                                                    std::int32_t edge_index, const FivePoints& tops,
                                                    bool hollow, bool is_bend,
                                                    std::vector<std::int64_t>& feet) {
        const FivePoints below = rim != nullptr ? get_tops(rim->edge.below) : FivePoints{};
        std::vector<CutNode> nodes;
        nodes.reserve(ring.size());
        for (const Node& node : ring) {
            const bool is_on_edge = rim != nullptr && node.edge == edge_index;
            std::int64_t top = get_value(node, tops);
            const std::int64_t foot = is_on_edge ? get_value(node, below) : top;
            if (is_on_edge) {
                top = is_bend ? foot : std::max(top, foot);
            }
            std::int64_t roof = top;
            std::int64_t floor = top;
            if (hollow) {
                roof = std::min(get_value(node, rim->roof), top);
                floor = std::min(is_on_edge ? foot : get_value(node, rim->floor), roof);
            }
            nodes.push_back({
                .x = static_cast<std::int32_t>(node.x),
                .z = static_cast<std::int32_t>(node.z),
                .top = static_cast<std::int32_t>(top),
                .floor = static_cast<std::int32_t>(floor),
                .roof = static_cast<std::int32_t>(roof),
                .edge = node.edge,
            });
            feet.push_back(foot);
        }
        return nodes;
    }

    void add_wall(const CutNode& a, const CutNode& b, std::array<std::int32_t, 2> low,
                  std::array<std::int32_t, 2> high, Terrace low_on, Terrace high_on,
                  std::array<float, 2> out, std::int32_t edge) {
        if ((a.x == b.x && a.z == b.z) || (edge < 0 && high[0] <= low[0] && high[1] <= low[1])) {
            return;
        }
        result_.walls.push_back({
            .x = {a.x, b.x},
            .z = {a.z, b.z},
            .low = low,
            .high = {std::max(high[0], low[0]), std::max(high[1], low[1])},
            .low_terrace = low_on,
            .high_terrace = high_on,
            .out_x = out[0],
            .out_z = out[1],
            .edge = edge,
            .split = low,
        });
    }

    // Out of the triangle, square to the line from `a` to `b`.
    [[nodiscard]] std::array<float, 2> compute_outward(const Node& a, const Node& b) const {
        double middle_x = 0.0;
        double middle_z = 0.0;
        for (std::int32_t slot = 0; slot < 3; ++slot) {
            const auto [x, z] = get_point(get_point_index(slot));
            middle_x += static_cast<double>(x) / 3.0;
            middle_z += static_cast<double>(z) / 3.0;
        }
        auto out_x = static_cast<double>(b.z - a.z);
        auto out_z = static_cast<double>(a.x - b.x);
        if ((out_x * (static_cast<double>(a.x) - middle_x)) +
                (out_z * (static_cast<double>(a.z) - middle_z)) <
            0.0) {
            out_x = -out_x;
            out_z = -out_z;
        }
        const double length = std::sqrt((out_x * out_x) + (out_z * out_z));
        if (length <= 0.0) {
            return {0.0F, 0.0F};
        }
        return {static_cast<float>(out_x / length), static_cast<float>(out_z / length)};
    }

    // Towards the rest of the ring, square to the line from `a` to `b`.
    [[nodiscard]] static std::array<float, 2> compute_inward(const std::vector<Node>& ring,
                                                             const Node& a, const Node& b) {
        auto out_x = static_cast<double>(b.z - a.z);
        auto out_z = static_cast<double>(a.x - b.x);
        double side = 0.0;
        for (const Node& node : ring) {
            side += (out_x * static_cast<double>(node.x - a.x)) +
                    (out_z * static_cast<double>(node.z - a.z));
        }
        if (side < 0.0) {
            out_x = -out_x;
            out_z = -out_z;
        }
        const double length = std::sqrt((out_x * out_x) + (out_z * out_z));
        if (length <= 0.0) {
            return {0.0F, 0.0F};
        }
        return {static_cast<float>(out_x / length), static_cast<float>(out_z / length)};
    }

    [[nodiscard]] bool is_along_side(const Node& a, const Node& b) const {
        for (std::int32_t which = 0; which < 3; ++which) {
            if (find_on_side(a, which) && find_on_side(b, which)) {
                return true;
            }
        }
        return false;
    }

    static void divide_wall(CutWall& wall, std::size_t end, std::int32_t height) {
        if (height > wall.low.at(end) && height < wall.high.at(end)) {
            wall.split.at(end) = height;
        }
    }

    void add_ground(const std::vector<CutNode>& nodes, Terrace terrace, bool hollow, Terrace under,
                    const FivePoints& tops) {
        const std::array<std::int32_t, 4> corner_tops = {
            static_cast<std::int32_t>(tops[0]),
            static_cast<std::int32_t>(tops[1]),
            static_cast<std::int32_t>(tops[2]),
            static_cast<std::int32_t>(tops[3]),
        };
        CutPart part{
            .terrace = terrace,
            .has_hollow = hollow,
            .terrace_below = under,
            .surface = choose_surface(corner_tops, square_.block_size),
            .nodes = {},
        };
        for (const CutNode& node : nodes) {
            if (part.nodes.empty() || part.nodes.back().x != node.x ||
                part.nodes.back().z != node.z) {
                part.nodes.push_back(node);
            }
        }
        while (part.nodes.size() > 1 && part.nodes.back().x == part.nodes.front().x &&
               part.nodes.back().z == part.nodes.front().z) {
            part.nodes.pop_back();
        }
        std::int64_t twice = 0;
        for (std::size_t i = 0; i < part.nodes.size(); ++i) {
            const CutNode& here = part.nodes[i];
            const CutNode& next = part.nodes[(i + 1) % part.nodes.size()];
            twice += (std::int64_t{here.x} * next.z) - (std::int64_t{next.x} * here.z);
        }
        if (part.nodes.size() >= 3 && twice != 0) {
            result_.parts.push_back(std::move(part));
        }
    }

    const MapLand& land_;
    LandSquare square_;
    Bedding beds_;
    std::int64_t size_;
    FivePoints smooth_{};
    std::array<Terrace, 5> terraces_{};
    Terrace lowest_terrace_;
    std::vector<Rim> rims_;
    std::vector<std::pair<Terrace, FivePoints>> tops_;
    // The triangle being cut.
    std::array<std::size_t, 3> triangle_{};
    CutSquare result_;
};

} // namespace

bool should_cut(const LandSquare& square, bool hollows) {
    const MapLand::Ground& first = *square.corners[0];
    if (!first.has_beds) {
        return false;
    }
    for (std::size_t corner = 1; corner < 4; ++corner) {
        if (square.corners.at(corner)->terrace != first.terrace) {
            return true;
        }
    }
    if (!hollows) {
        return false;
    }
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const MapLand::Ground& ground = *square.corners.at(corner);
        if (ground.bed_strength >= kOne && ground.above_edge * 2 * square.block_size * 256 <
                                               get_max_reach(ground) * square.rise.at(corner)) {
            return true;
        }
    }
    return false;
}

std::int32_t get_terrace_top(const MapLand& land, const Bedding& beds, const MapLand::Ground& at,
                             Terrace terrace) {
    if (!at.has_beds || at.terrace == terrace) {
        return std::max(at.top, 0);
    }
    return std::max(land.get_bedded_top(at, get_terrace_height(beds, terrace, at.bed_smooth)), 0);
}

world::Surface choose_surface(const std::array<std::int32_t, 4>& tops, std::int32_t block) {
    const auto [low, high] = std::ranges::minmax(tops);
    if (high <= 0) {
        return world::Surface::Water;
    }
    // Too steep for soil: it rises more than nine tenths of its width.
    if ((high - low) * 10 > block * world::kStepsPerCell * 9) {
        return world::Surface::Stone;
    }
    if (high > 4500 * world::kStepsPerMetre) {
        return world::Surface::Snow;
    }
    return high > 3000 * world::kStepsPerMetre ? world::Surface::Stone : world::Surface::Grass;
}

CutSquare cut_square(const MapLand& land, const LandSquare& square, bool hollows) {
    return Cutter(land, square, hollows).cut();
}

std::optional<CutHeights> find_heights(const CutPart& part, float x, float z) {
    const CutNode& first = part.nodes.front();
    const auto east = [&](const CutNode& node) { return static_cast<float>(node.x - first.x); };
    const auto south = [&](const CutNode& node) { return static_cast<float>(node.z - first.z); };
    const float at_x = x - static_cast<float>(first.x);
    const float at_z = z - static_cast<float>(first.z);
    for (std::size_t next = 2; next < part.nodes.size(); ++next) {
        const CutNode& second = part.nodes[next - 1];
        const CutNode& third = part.nodes[next];
        const float whole = (east(second) * south(third)) - (east(third) * south(second));
        if (whole == 0.0F) {
            continue;
        }
        const float to_second = ((at_x * south(third)) - (east(third) * at_z)) / whole;
        const float to_third = ((east(second) * at_z) - (at_x * south(second))) / whole;
        constexpr float kOnEdge = 1.0e-5F;
        if (to_second < -kOnEdge || to_third < -kOnEdge || to_second + to_third > 1.0F + kOnEdge) {
            continue;
        }
        const auto between = [&](std::int32_t a, std::int32_t b, std::int32_t c) {
            return static_cast<float>(a) + (static_cast<float>(b - a) * to_second) +
                   (static_cast<float>(c - a) * to_third);
        };
        return CutHeights{
            .top = between(first.top, second.top, third.top),
            .floor = between(first.floor, second.floor, third.floor),
            .roof = between(first.roof, second.roof, third.roof),
        };
    }
    return std::nullopt;
}

WallOutline make_wall_outline(const CutWall& wall) {
    WallOutline outline;
    std::vector<WallCorner>& corners = outline.corners;
    const auto add_split = [&](std::size_t end) {
        if (wall.split.at(end) != wall.low.at(end)) {
            outline.from = corners.size();
            corners.emplace_back(end, wall.split.at(end), false);
        }
    };
    corners.emplace_back(0, wall.low[0], false);
    corners.emplace_back(1, wall.low[1], false);
    add_split(1);
    corners.emplace_back(1, wall.high[1], true);
    corners.emplace_back(0, wall.high[0], true);
    add_split(0);
    // As built it faces right of the line from its first end to its second.
    if ((static_cast<float>(wall.z[0] - wall.z[1]) * wall.out_x) +
            (static_cast<float>(wall.x[1] - wall.x[0]) * wall.out_z) <
        0.0F) {
        std::ranges::reverse(corners);
        outline.from = corners.size() - 1 - outline.from;
    }
    return outline;
}

LandSquares::LandSquares(const MapLand& land, std::int32_t x, std::int32_t z, std::int32_t wide,
                         std::int32_t deep, std::int32_t block)
    : deep_(deep), block_(block) {
    grounds_.reserve(static_cast<std::size_t>(wide + 3) * static_cast<std::size_t>(deep + 3));
    for (std::int32_t i = -1; i <= wide + 1; ++i) {
        for (std::int32_t j = -1; j <= deep + 1; ++j) {
            grounds_.push_back(land.get_ground(x + (i * block), z + (j * block), block));
        }
    }
}

const MapLand::Ground& LandSquares::get_ground(std::int32_t i, std::int32_t j) const {
    return grounds_[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(deep_ + 3)) +
                    static_cast<std::size_t>(j + 1)];
}

LandSquare LandSquares::make_square(std::int32_t i, std::int32_t j, bool hollows) const {
    LandSquare square{.corners = {}, .rise = {}, .block_size = block_};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const std::int32_t at_i = i + static_cast<std::int32_t>(corner % 2);
        const std::int32_t at_j = j + static_cast<std::int32_t>(corner / 2);
        square.corners.at(corner) = &get_ground(at_i, at_j);
        if (hollows) {
            const std::int64_t along = std::abs(get_ground(at_i + 1, at_j).bed_smooth -
                                                get_ground(at_i - 1, at_j).bed_smooth);
            const std::int64_t across = std::abs(get_ground(at_i, at_j + 1).bed_smooth -
                                                 get_ground(at_i, at_j - 1).bed_smooth);
            // Close enough to the length of the slope.
            square.rise.at(corner) = std::max(along, across) + ((3 * std::min(along, across)) / 8);
        }
    }
    return square;
}

struct SquareWalls::State {
    Cutter cutter;
};

SquareWalls::SquareWalls(const MapLand& land, const LandSquare& square)
    : state_(std::make_unique<State>(Cutter(land, square, false))) {}
SquareWalls::~SquareWalls() = default;
SquareWalls::SquareWalls(SquareWalls&&) noexcept = default;
SquareWalls& SquareWalls::operator=(SquareWalls&&) noexcept = default;

CutPlace SquareWalls::find_nearest(std::int32_t x, std::int32_t z, Terrace terrace) {
    return state_->cutter.find_nearest(x, z, terrace, nullptr, false);
}

CutPlace SquareWalls::find_nearest(std::int32_t x, std::int32_t z, const BedEdge& edge, bool top) {
    return state_->cutter.find_nearest(x, z, edge.below, &edge, top);
}

} // namespace land
