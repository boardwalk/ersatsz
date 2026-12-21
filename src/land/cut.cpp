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
// How far in under the edge of a hard bed its hollow reaches is not the same
// for every bed, nor all along one.
//
// By the bed: one bed in three is undercut all along its edge, by so many
// cells for a small bed and for a great one; the others are sheer. And each
// bed takes what hollows it more or less to heart: by a share of its own,
// from a half to one and a half, in parts of 256. Both come of the bed's own
// number, so they are the same wherever that bed is met.
//
// By the water: wherever a valley's line runs under the edge, the wall is
// hollowed out behind it, deeper for a bigger valley: see
// MapLand::Ground::alcove. So most of a wall is sheer or evenly undercut,
// and there are alcoves in it where water comes over.
constexpr std::int64_t kSmallLip = 4;
constexpr std::int64_t kGreatLip = 10;
constexpr std::int64_t kLeastShare = 128;
constexpr std::int64_t kMostShare = 384;
// And no hollow goes further in than twice as far as it is high.
constexpr std::int64_t kDeepFor = 2;

// The most that any hollow reaches in at a place, in parts of 256 of a cell.
std::int64_t most_reach(const MapLand::Ground& at) {
    return (std::max(kGreatLip * 256, std::int64_t{at.alcove}) * kMostShare) / 256;
}
// No hollow is less than this from floor to roof, in steps: a metre.
constexpr std::int32_t kLeastHollow = 2 * world::kStepsPerCell;

std::int64_t floor_div(std::int64_t value, std::int64_t by) {
    if (by == 0) {
        return 0;
    }
    const std::int64_t whole = value / by;
    return (value % by != 0 && (value < 0) != (by < 0)) ? whole - 1 : whole;
}

std::int64_t ceil_div(std::int64_t value, std::int64_t by) {
    return -floor_div(-value, by);
}

// Something that changes evenly along a line `n` steps long, from `first`
// at one end to `second` at the other: what it is `t` steps along.
std::int64_t along(std::int64_t first, std::int64_t second, std::int64_t t, std::int64_t n) {
    return first + floor_div((second - first) * t, n);
}

// How many steps along such a line it stops being on the side of `level`
// that it is on at the first end: with one end below `level` and the other
// not. Never at an end, so that nothing cut off a line is left with no
// length.
std::int64_t crossing(std::int64_t first, std::int64_t second, std::int64_t level, std::int64_t n) {
    const std::int64_t t = first < level ? ceil_div((level - first) * n, second - first)
                                         : floor_div((level - first) * n, second - first) + 1;
    return std::clamp<std::int64_t>(t, 1, n - 1);
}

// Something at five places on a square: its corners, north-west, north-east,
// south-west and south-east, and its middle.
using Five = std::array<std::int64_t, 5>;

// The middle of a top that has these heights at its corners: on whichever of
// its diagonals makes a ridge of it, as a block of ground has it.
std::int64_t ridge(const Five& top) {
    return top[0] + top[3] >= top[1] + top[2] ? floor_div(top[0] + top[3], 2)
                                              : floor_div(top[1] + top[2], 2);
}

std::int64_t middling(const Five& of) {
    return floor_div(of[0] + of[1] + of[2] + of[3], 4);
}

// The four triangles a square is cut into round its middle, north, east,
// south and west: each a corner, the middle and a corner, counter-clockwise
// seen from above.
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
        : land_(land), square_(square), beds_(land.bedding(square.block)),
          across_(std::int64_t{square.block} * world::kStepsPerCell) {
        std::size_t lowest = 0;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            smooth_.at(corner) = square.corners.at(corner)->bed_smooth;
            if (smooth_.at(corner) < smooth_.at(lowest)) {
                lowest = corner;
            }
        }
        smooth_[4] = middling(smooth_);
        lowest_ = square.corners.at(lowest)->terrace;
        for (std::size_t corner = 0; corner < 4; ++corner) {
            on_.at(corner) = square.corners.at(corner)->terrace;
        }
        on_[4] = terrace_at(beds_, smooth_[4]);
        const std::int64_t highest = *std::max_element(smooth_.begin(), smooth_.begin() + 4);
        if (hollows && near_edge()) {
            // The edge under the lowest ground of the square, whose hollow
            // may reach in under it.
            const BedEdge under = edge_under(beds_, smooth_.at(lowest));
            if (land_.hollow_height(under) >= kLeastHollow) {
                add_rim(under, true);
            }
        }
        for (const BedEdge& edge : bed_edges(beds_, smooth_.at(lowest), highest)) {
            add_rim(edge, hollows);
        }
    }

    [[nodiscard]] CutSquare cut() {
        for (const Triangle& triangle : kTriangles) {
            triangle_ = triangle;
            std::vector<Node> rest = {corner(0), corner(1), corner(2)};
            for (std::size_t rim = 0; rim < rims_.size(); ++rim) {
                Split split = divide(rest, smooth_, rims_[rim].edge.at,
                                     static_cast<std::int32_t>(rim), false);
                add_strip(split.below, rim);
                rest = std::move(split.above);
            }
            add_strip(rest, rims_.size());
        }
        for (const Rim& rim : rims_) {
            out_.edges.push_back(rim.edge);
        }
        return std::move(out_);
    }

    // Where a place belongs that is on the ground of a terrace in a square
    // of half the size: see SquareWalls. With an edge, the place is on that
    // edge's line: at the top of its wall, or at the foot.
    [[nodiscard]] CutPlace nearest(std::int64_t x, std::int64_t z, Terrace terrace,
                                   const BedEdge* edge, bool top) {
        const Node at = locate(x, z);
        const Span span = terraces_at(at);
        if (edge != nullptr) {
            const Terrace under = span.nearest(own(edge->below));
            const Terrace over = span.nearest(own(edge->above));
            if (const Rim* same = under != over ? rim_under(over) : nullptr) {
                // The same wall, here.
                return placed(contour(at, same->edge.at), top ? over : under);
            }
            terrace = top ? edge->above : edge->below;
        }
        const Terrace on = span.nearest(own(terrace));
        const std::int64_t smooth = value(at, smooth_);
        for (const Rim& rim : rims_) {
            // On the wrong side of the edge at the bottom of that terrace,
            // or of the edge at the top of it.
            if ((rim.edge.above == on && smooth < rim.edge.at) ||
                (rim.edge.below == on && smooth >= rim.edge.at)) {
                return placed(contour(at, rim.edge.at), on);
            }
        }
        return placed(at, on);
    }

private:
    // The edge of a bed, with what is under it: whether there is a hollow,
    // how high its floor and its roof are, and what says how far in it
    // reaches: the smooth ground of the beds, less what that rises in as
    // far as the hollow goes. The hollow is under wherever that is still
    // below the edge.
    struct Rim {
        BedEdge edge;
        bool hollow = false;
        // Whether beds of this kind have hollows under them at all, here or
        // not: which is what says whether their walls are divided at the
        // roof.
        bool roofed = false;
        Five floor{};
        Five roof{};
        Five back{};
    };

    // A place on the triangle being cut: one of its corners, or somewhere
    // along one of its sides, or neither.
    struct Node {
        std::int64_t x = 0;
        std::int64_t z = 0;
        // Which corner of the triangle it is, or which side of the triangle
        // it is on and how far along, or neither.
        std::int32_t slot = -1;
        std::int32_t side = -1;
        std::int64_t t = 0;
        // The edge whose line it is on, and whether it is at the back of a
        // hollow.
        std::int32_t edge = -1;
        bool back = false;
    };

    // A side of the triangle, as a line from one of its corners to another:
    // the same line, the same way, for whatever else has that side.
    struct Side {
        std::int32_t first = 0;
        std::int32_t second = 0;
        std::int64_t n = 0;
    };

    struct Split {
        std::vector<Node> below;
        std::vector<Node> above;
    };

    // The terraces the square has where a place is, from the lowest to the
    // highest.
    struct Span {
        Terrace low;
        Terrace high;

        [[nodiscard]] Terrace nearest(Terrace to) const {
            return std::clamp(to, low, high);
        }
    };

    // At a corner one terrace, along a line those of its two ends, and
    // anywhere else those of the corners of the triangle the place is in.
    [[nodiscard]] Span terraces_at(const Node& at) const {
        std::optional<Span> span;
        for (std::int32_t slot = 0; slot < 3; ++slot) {
            if (!touches(at, slot)) {
                continue;
            }
            const Terrace here = on_.at(where(slot));
            span = span ? Span{.low = std::min(span->low, here), .high = std::max(span->high, here)}
                        : Span{.low = here, .high = here};
        }
        return span.value_or(Span{.low = lowest_, .high = lowest_});
    }

    // A terrace of a square of another size, as this square has terraces:
    // without the small beds if they are not in blocks of this size.
    [[nodiscard]] Terrace own(Terrace of) const {
        return beds_.small ? of : Terrace{.great = of.great};
    }

    // The edge at the bottom of a terrace, if the square has it.
    [[nodiscard]] const Rim* rim_under(Terrace terrace) const {
        for (const Rim& rim : rims_) {
            if (rim.edge.above == terrace) {
                return &rim;
            }
        }
        return nullptr;
    }

    [[nodiscard]] static CutPlace placed(const Node& node, Terrace on) {
        return {
            .x = static_cast<std::int32_t>(node.x),
            .z = static_cast<std::int32_t>(node.z),
            .terrace = on,
        };
    }

    // Which of the square's five places a corner of the triangle is.
    [[nodiscard]] std::size_t where(std::int32_t slot) const {
        return triangle_.at(static_cast<std::size_t>(slot));
    }

    // Whether the lowest ground of the square is near enough the edge under
    // it for a hollow to reach it.
    [[nodiscard]] bool near_edge() const {
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const MapLand::Ground& at = *square_.corners.at(corner);
            if (at.terrace == lowest_ && at.shows >= kOne &&
                at.over_edge * 2 * square_.block * 256 < most_reach(at) * square_.rise.at(corner)) {
                return true;
            }
        }
        return false;
    }

    void add_rim(const BedEdge& edge, bool hollows) {
        Rim rim{.edge = edge};
        rim.hollow = hollows && land_.hollow_height(edge) >= kLeastHollow;
        if (rim.hollow) {
            // No hollow reaches more than half way to the next edge up.
            const std::int64_t room = (edge_over(beds_, edge.at).at - edge.at) / 2;
            // What this bed is like: whether it is undercut all along, and
            // how much it takes to being hollowed.
            const std::int64_t share =
                kLeastShare + ((edge.chance >> 4U) % (kMostShare - kLeastShare + 1));
            const std::int64_t lip =
                edge.chance % 3 == 0 ? (edge.great ? kGreatLip : kSmallLip) * 256 : 0;
            // In parts of 256 of a cell, which is two steps.
            const std::int64_t deepest = kDeepFor * 2 * land_.hollow_height(edge);
            for (std::size_t corner = 0; corner < 4; ++corner) {
                const MapLand::Ground& at = *square_.corners.at(corner);
                const std::int32_t floor = land_.bedded_top(at, edge.foot);
                rim.floor.at(corner) = std::max(floor, 0);
                rim.roof.at(corner) = std::max(land_.bedded_top(at, edge.roof), 0);
                const std::int64_t reach =
                    std::min((std::max(lip, std::int64_t{at.alcove}) * share) / 256, deepest);
                // Only where the beds show in full, and not under the sea.
                // As far as the smooth ground rises in that distance.
                const std::int64_t in =
                    at.shows >= kOne && floor > 0
                        ? std::min(floor_div(reach * square_.rise.at(corner),
                                             2 * std::int64_t{square_.block} * 256),
                                   room)
                        : 0;
                rim.back.at(corner) = smooth_.at(corner) - in;
            }
            rim.floor[4] = ridge(rim.floor);
            rim.roof[4] = ridge(rim.roof);
            rim.back[4] = middling(rim.back);
            // A hollow that goes in no way at any corner is no hollow.
            rim.roofed = true;
            rim.hollow = rim.back != smooth_;
        }
        rims_.push_back(rim);
    }

    // The ground of a terrace over the square.
    [[nodiscard]] Five tops_of(Terrace terrace) {
        for (const auto& [known, tops] : tops_) {
            if (known == terrace) {
                return tops;
            }
        }
        Five tops{};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            tops.at(corner) = terrace_top(land_, beds_, *square_.corners.at(corner), terrace);
        }
        tops[4] = ridge(tops);
        tops_.emplace_back(terrace, tops);
        return tops;
    }

    // Where one of the square's five places is.
    [[nodiscard]] std::array<std::int64_t, 2> place(std::size_t which) const {
        if (which == 4) {
            return {across_ / 2, across_ / 2};
        }
        return {which % 2 == 1 ? across_ : 0, which >= 2 ? across_ : 0};
    }

    [[nodiscard]] Node corner(std::int32_t slot) const {
        const auto [x, z] = place(where(slot));
        return {.x = x, .z = z, .slot = slot};
    }

    // The sides of the triangle: each of its corners to the middle, and the
    // side of the square between the two, from whichever corner comes first.
    [[nodiscard]] Side side(std::int32_t which) const {
        if (which == 0) {
            return {.first = 0, .second = 1, .n = across_ / 2};
        }
        if (which == 1) {
            return {.first = 2, .second = 1, .n = across_ / 2};
        }
        return triangle_[0] < triangle_[2] ? Side{.first = 0, .second = 2, .n = across_}
                                           : Side{.first = 2, .second = 0, .n = across_};
    }

    // How far along a side a place is, if it is on it.
    [[nodiscard]] std::optional<std::int64_t> on_side(const Node& node, std::int32_t which) const {
        const Side line = side(which);
        if (node.slot >= 0) {
            if (node.slot == line.first) {
                return 0;
            }
            if (node.slot == line.second) {
                return line.n;
            }
            return std::nullopt;
        }
        if (node.side == which) {
            return node.t;
        }
        return std::nullopt;
    }

    [[nodiscard]] Node node_on(std::int32_t which, std::int64_t t) const {
        const Side line = side(which);
        const auto [x0, z0] = place(where(line.first));
        const auto [x1, z1] = place(where(line.second));
        // The side runs straight along the grid or straight across it, a
        // step each way for each step along.
        const auto way = [](std::int64_t from, std::int64_t to) {
            return static_cast<std::int64_t>(to > from) - static_cast<std::int64_t>(to < from);
        };
        return {
            .x = x0 + (way(x0, x1) * t),
            .z = z0 + (way(z0, z1) * t),
            .side = which,
            .t = t,
        };
    }

    // Finds a place on the square: which triangle it is in, and whether it
    // is a corner of that triangle, on a side of it, or neither. A place on
    // a line that two triangles share is found on the line.
    [[nodiscard]] Node locate(std::int64_t x, std::int64_t z) {
        if (const std::optional<Node> found = on_outside(x, z)) {
            return *found;
        }
        if (const std::optional<Node> found = on_spoke(x, z)) {
            return *found;
        }
        // Within a triangle: north or east of the line from the north-west
        // corner to the south-east, and north or west of the other.
        const bool north_east = x > z;
        const bool north_west = x + z < across_;
        constexpr std::array<std::size_t, 4> which = {2, 3, 1, 0};
        triangle_ = kTriangles.at(which.at((north_east ? 2U : 0U) + (north_west ? 1U : 0U)));
        return {.x = x, .z = z};
    }

    // A place on the outside of the square: a corner of it, or on a side.
    [[nodiscard]] std::optional<Node> on_outside(std::int64_t x, std::int64_t z) {
        const bool east = x == across_;
        const bool south = z == across_;
        const bool east_or_west = x == 0 || east;
        const bool north_or_south = z == 0 || south;
        if (east_or_west && north_or_south) {
            // Each corner of the square is the first corner of one triangle.
            constexpr std::array<std::size_t, 4> first_of = {0, 1, 3, 2};
            triangle_ = kTriangles.at(first_of.at((east ? 1U : 0U) + (south ? 2U : 0U)));
            return corner(0);
        }
        if (north_or_south) {
            triangle_ = kTriangles.at(south ? 2 : 0);
            return node_on(2, x);
        }
        if (east_or_west) {
            triangle_ = kTriangles.at(east ? 1 : 3);
            return node_on(2, z);
        }
        return std::nullopt;
    }

    // A place on a line from a corner of the square to its middle, or at the
    // middle.
    [[nodiscard]] std::optional<Node> on_spoke(std::int64_t x, std::int64_t z) {
        const bool west_half = 2 * x < across_;
        if (2 * x == across_ && 2 * z == across_) {
            triangle_ = kTriangles[0];
            return corner(1);
        }
        if (x == z) {
            // From the north-west corner, or from the south-east.
            triangle_ = kTriangles.at(west_half ? 0 : 1);
            return west_half ? node_on(0, x) : node_on(1, across_ - x);
        }
        if (x + z == across_) {
            // From the south-west corner, or from the north-east.
            triangle_ = kTriangles.at(west_half ? 2 : 1);
            return west_half ? node_on(1, x) : node_on(0, across_ - x);
        }
        return std::nullopt;
    }

    // Whether a corner of the triangle is an end of whatever a place is on:
    // the place itself, the side it is on, or the whole triangle.
    [[nodiscard]] bool touches(const Node& node, std::int32_t slot) const {
        if (node.slot >= 0) {
            return node.slot == slot;
        }
        if (node.side >= 0) {
            const Side line = side(node.side);
            return line.first == slot || line.second == slot;
        }
        return true;
    }

    // Where the line along which the smooth ground is at `level` comes
    // nearest a place, on whatever the place is on: along a side, where the
    // side crosses it; within the triangle, the nearest of the line.
    [[nodiscard]] Node contour(const Node& at, std::int64_t level) const {
        const auto crosses = [&](std::int32_t which) {
            const Side line = side(which);
            return (smooth_.at(where(line.first)) < level) !=
                   (smooth_.at(where(line.second)) < level);
        };
        const auto crossed_on = [&](std::int32_t which) {
            const Side line = side(which);
            return node_on(which, crossing(smooth_.at(where(line.first)),
                                           smooth_.at(where(line.second)), level, line.n));
        };
        if (at.slot >= 0) {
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
        // The nearest place on the line from one end to the other.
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

    // What something that has `of` at the square's five places is at a
    // place on the triangle. Along a side it goes by the two ends of the
    // side alone.
    [[nodiscard]] std::int64_t value(const Node& node, const Five& of) const {
        if (node.slot >= 0) {
            return of.at(where(node.slot));
        }
        if (node.side >= 0) {
            const Side line = side(node.side);
            return along(of.at(where(line.first)), of.at(where(line.second)), node.t, line.n);
        }
        const auto [x0, z0] = place(triangle_[0]);
        const auto [x1, z1] = place(triangle_[1]);
        const auto [x2, z2] = place(triangle_[2]);
        const std::int64_t whole = ((x1 - x0) * (z2 - z0)) - ((x2 - x0) * (z1 - z0));
        const std::int64_t towards_1 = ((node.x - x0) * (z2 - z0)) - ((x2 - x0) * (node.z - z0));
        const std::int64_t towards_2 = ((x1 - x0) * (node.z - z0)) - ((node.x - x0) * (z1 - z0));
        const std::int64_t at_0 = of.at(triangle_[0]);
        return at_0 + floor_div(((of.at(triangle_[1]) - at_0) * towards_1) +
                                    ((of.at(triangle_[2]) - at_0) * towards_2),
                                whole);
    }

    // The way something falls most steeply across the triangle, east and
    // south: one long, or nothing if it is level.
    [[nodiscard]] std::array<float, 2> downhill(const Five& of) const {
        const auto [x0, z0] = place(triangle_[0]);
        const auto [x1, z1] = place(triangle_[1]);
        const auto [x2, z2] = place(triangle_[2]);
        const auto rise_1 = static_cast<double>(of.at(triangle_[1]) - of.at(triangle_[0]));
        const auto rise_2 = static_cast<double>(of.at(triangle_[2]) - of.at(triangle_[0]));
        const auto whole = static_cast<double>(((x1 - x0) * (z2 - z0)) - ((x2 - x0) * (z1 - z0)));
        const double east =
            ((rise_1 * static_cast<double>(z2 - z0)) - (rise_2 * static_cast<double>(z1 - z0))) /
            whole;
        const double south =
            ((rise_2 * static_cast<double>(x1 - x0)) - (rise_1 * static_cast<double>(x2 - x0))) /
            whole;
        const double steep = std::sqrt((east * east) + (south * south));
        if (steep <= 0.0) {
            return {0.0F, 0.0F};
        }
        return {static_cast<float>(-east / steep), static_cast<float>(-south / steep)};
    }

    // Where the line between two places next to each other round a ring
    // passes `level`.
    [[nodiscard]] Node crossed(const Node& here, const Node& next, const Five& of,
                               std::int64_t level) const {
        for (std::int32_t which = 0; which < 3; ++which) {
            const std::optional<std::int64_t> a = on_side(here, which);
            const std::optional<std::int64_t> b = on_side(next, which);
            if (a && b) {
                // Both on one side of the triangle: where that side passes
                // the level, which is the same for whatever else has it.
                const Side line = side(which);
                const std::int64_t t =
                    crossing(of.at(where(line.first)), of.at(where(line.second)), level, line.n);
                return node_on(which, std::clamp(t, std::min(*a, *b), std::max(*a, *b)));
            }
        }
        // A line across the triangle.
        const std::int64_t from = value(here, of);
        const std::int64_t whole = value(next, of) - from;
        return {
            .x = here.x + floor_div((next.x - here.x) * (level - from), whole),
            .z = here.z + floor_div((next.z - here.z) * (level - from), whole),
        };
    }

    // Divides a ring of places into what is below a level of something and
    // what is not.
    [[nodiscard]] Split divide(const std::vector<Node>& ring, const Five& of, std::int64_t level,
                               std::int32_t edge, bool back) const {
        // For the back of a hollow, a place on the line of the edge the
        // hollow is under is over the hollow if the hollow goes in at all
        // there, whichever side of the line the rounding put it.
        const auto over = [&](const Node& node) {
            if (back && node.edge == edge) {
                return value(node, of) >= value(node, smooth_);
            }
            return value(node, of) >= level;
        };
        Split split;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Node& here = ring[i];
            const Node& next = ring[(i + 1) % ring.size()];
            const bool here_over = over(here);
            (here_over ? split.above : split.below).push_back(here);
            if (here_over == over(next)) {
                continue;
            }
            Node between = crossed(here, next, of, level);
            between.edge = back ? -1 : edge;
            if (back && here.edge >= 0 && here.edge == next.edge) {
                // The back of a hollow that comes out to the line of an
                // edge part of the way along it ends at the corner there
                // that is over the hollow: a corner that everything along
                // the line already has, so nothing is left with a corner
                // part of the way along one of its sides.
                between = here_over ? next : here;
            } else if (back) {
                // And one that comes out at a corner there already is, is
                // that corner: on the line of an edge if the corner is.
                for (const Node* corner : {&here, &next}) {
                    if (corner->x == between.x && corner->z == between.z) {
                        between = *corner;
                    }
                }
            }
            between.back = back;
            split.below.push_back(between);
            split.above.push_back(between);
        }
        return split;
    }

    // What of the triangle is between one edge and the next: the ground of
    // one terrace, with the hollow under the lower edge reaching in under it
    // from that edge.
    void add_strip(const std::vector<Node>& ring, std::size_t strip) {
        if (ring.size() < 3) {
            return;
        }
        if (strip > 0 && rims_[strip - 1].hollow) {
            const Rim& rim = rims_[strip - 1];
            const Split split =
                divide(ring, rim.back, rim.edge.at, static_cast<std::int32_t>(strip) - 1, true);
            add_part(split.below, strip, true);
            add_part(split.above, strip, false);
            return;
        }
        add_part(ring, strip, false);
    }

    // A part of a strip, and the walls that stand along its edges: the wall
    // of the bed along the line of the edge under the strip, and the back of
    // the hollow if the part is over one.
    void add_part(const std::vector<Node>& ring, std::size_t strip, bool hollow) {
        if (ring.size() < 3) {
            return;
        }
        const Rim* rim = strip > 0 ? &rims_[strip - 1] : nullptr;
        const std::int32_t lip = static_cast<std::int32_t>(strip) - 1;
        Terrace terrace = lowest_;
        if (rim != nullptr) {
            terrace = rim->edge.above;
        } else if (!rims_.empty()) {
            terrace = rims_[0].edge.below;
        }
        const Five tops = tops_of(terrace);
        // With no bed there is no wall: the ground bends, and the two
        // terraces meet.
        const bool bends = rim != nullptr && rim->edge.lip == rim->edge.foot;
        std::vector<std::int64_t> feet;
        const std::vector<CutNode> nodes = corners_of(ring, rim, lip, tops, hollow, bends, feet);
        // A hollow that covers no ground in this triangle has no walls of
        // its own here: the wall of the bed along the line is the whole
        // wall, which the part beside it has. All that is left of it is
        // its back where that lies along a side of the triangle, which
        // closes what the next triangle has of the hollow.
        const bool no_hollow = hollow && !covers_ground(nodes);
        if (rim != nullptr) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const std::size_t j = (i + 1) % ring.size();
                if (!bends && !no_hollow && ring[i].edge == lip && ring[j].edge == lip) {
                    add_bed_wall(ring, nodes, feet, i, j, *rim, terrace, hollow);
                }
                if (hollow && ring[i].back && ring[j].back &&
                    (!no_hollow || along_a_side(ring[i], ring[j]))) {
                    add_back(ring, nodes, i, j, *rim);
                }
            }
        }
        add_ground(nodes, terrace, hollow, rim != nullptr ? rim->edge.below : terrace, tops);
    }

    // Whether the corners of a part have any ground between them.
    [[nodiscard]] static bool covers_ground(const std::vector<CutNode>& nodes) {
        std::int64_t twice = 0;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const CutNode& here = nodes[i];
            const CutNode& next = nodes[(i + 1) % nodes.size()];
            twice += (std::int64_t{here.x} * next.z) - (std::int64_t{next.x} * here.z);
        }
        return twice != 0;
    }

    // The wall of the bed along one side of a part, between two of its
    // corners that are on the line of the edge: from the ground below, or
    // from the roof of the hollow. A whole wall is divided at each end at
    // the height of the roof, see CutWall.
    void add_bed_wall(const std::vector<Node>& ring, const std::vector<CutNode>& nodes,
                      const std::vector<std::int64_t>& feet, std::size_t i, std::size_t j,
                      const Rim& rim, Terrace terrace, bool hollow) {
        const std::array<std::int32_t, 2> low = {
            hollow ? nodes[i].roof : static_cast<std::int32_t>(feet[i]),
            hollow ? nodes[j].roof : static_cast<std::int32_t>(feet[j]),
        };
        const std::size_t before = out_.walls.size();
        add_wall(nodes[i], nodes[j], low, {nodes[i].top, nodes[j].top}, rim.edge.below, terrace,
                 downhill(smooth_), nodes[i].edge);
        if (!hollow && rim.roofed && out_.walls.size() > before) {
            divide_wall(out_.walls.back(), 0, static_cast<std::int32_t>(value(ring[i], rim.roof)));
            divide_wall(out_.walls.back(), 1, static_cast<std::int32_t>(value(ring[j], rim.roof)));
        }
    }

    // The back of a hollow along one side of the part over it: the line
    // between the two places where the hollow ends. It faces the way the
    // hollow lies from it; and where the hollow has no width here, so that
    // its back is along a side of the triangle, it faces out of the
    // triangle, into what the next triangle has of the hollow.
    void add_back(const std::vector<Node>& ring, const std::vector<CutNode>& nodes, std::size_t i,
                  std::size_t j, const Rim& rim) {
        add_wall(nodes[i], nodes[j], {nodes[i].floor, nodes[j].floor},
                 {nodes[i].roof, nodes[j].roof}, rim.edge.below, rim.edge.below,
                 along_a_side(ring[i], ring[j]) ? out_of_triangle(ring[i], ring[j])
                                                : towards(ring, ring[i], ring[j]),
                 -1);
    }

    // The corners of a part, with how high its ground is at each, and its
    // floor and roof if it is over a hollow; and, in `feet`, how high the
    // ground below the edge under it is at each corner on that edge's line.
    [[nodiscard]] std::vector<CutNode> corners_of(const std::vector<Node>& ring, const Rim* rim,
                                                  std::int32_t lip, const Five& tops, bool hollow,
                                                  bool bends, std::vector<std::int64_t>& feet) {
        const Five below = rim != nullptr ? tops_of(rim->edge.below) : Five{};
        std::vector<CutNode> nodes;
        nodes.reserve(ring.size());
        for (const Node& node : ring) {
            const bool on_lip = rim != nullptr && node.edge == lip;
            std::int64_t top = value(node, tops);
            // On the line of the edge the ground below comes up to here, and
            // is the floor of the hollow where it goes in.
            const std::int64_t foot = on_lip ? value(node, below) : top;
            if (on_lip) {
                top = bends ? foot : std::max(top, foot);
            }
            std::int64_t roof = top;
            std::int64_t floor = top;
            if (hollow) {
                roof = std::min(value(node, rim->roof), top);
                floor = std::min(on_lip ? foot : value(node, rim->floor), roof);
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
        // The wall of a bed is kept even where it has no height, which is
        // wherever the beds do not show: the same wall may have height in
        // bigger blocks, and what is drawn of it here turns into that.
        if ((a.x == b.x && a.z == b.z) || (edge < 0 && high[0] <= low[0] && high[1] <= low[1])) {
            return;
        }
        out_.walls.push_back({
            .x = {a.x, b.x},
            .z = {a.z, b.z},
            .low = low,
            .high = {std::max(high[0], low[0]), std::max(high[1], low[1])},
            .low_on = low_on,
            .high_on = high_on,
            .out_x = out[0],
            .out_z = out[1],
            .edge = edge,
            .divided = low,
        });
    }

    // The way out of the triangle across the line between two places on one
    // of its sides, east and south: one long.
    [[nodiscard]] std::array<float, 2> out_of_triangle(const Node& a, const Node& b) const {
        double middle_x = 0.0;
        double middle_z = 0.0;
        for (std::int32_t slot = 0; slot < 3; ++slot) {
            const auto [x, z] = place(where(slot));
            middle_x += static_cast<double>(x) / 3.0;
            middle_z += static_cast<double>(z) / 3.0;
        }
        // Square to the line, and away from the middle of the triangle.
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

    // The way from the line between two places towards the rest of a ring
    // they are part of, east and south, square to the line and one long.
    [[nodiscard]] static std::array<float, 2> towards(const std::vector<Node>& ring, const Node& a,
                                                      const Node& b) {
        auto out_x = static_cast<double>(b.z - a.z);
        auto out_z = static_cast<double>(a.x - b.x);
        // Which side of the line the ring's corners are on, taken together.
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

    // Whether two places are both on one side of the triangle.
    [[nodiscard]] bool along_a_side(const Node& a, const Node& b) const {
        for (std::int32_t which = 0; which < 3; ++which) {
            if (on_side(a, which) && on_side(b, which)) {
                return true;
            }
        }
        return false;
    }

    // Divides a wall at one of its ends at a height, if that is part of the
    // way up it there.
    static void divide_wall(CutWall& wall, std::size_t end, std::int32_t height) {
        if (height > wall.low.at(end) && height < wall.high.at(end)) {
            wall.divided.at(end) = height;
        }
    }

    void add_ground(const std::vector<CutNode>& nodes, Terrace terrace, bool hollow, Terrace under,
                    const Five& tops) {
        const std::array<std::int32_t, 4> corner_tops = {
            static_cast<std::int32_t>(tops[0]),
            static_cast<std::int32_t>(tops[1]),
            static_cast<std::int32_t>(tops[2]),
            static_cast<std::int32_t>(tops[3]),
        };
        CutPart part{
            .terrace = terrace,
            .hollow = hollow,
            .under = under,
            .surface = ground_surface(corner_tops, square_.block),
            .nodes = {},
        };
        // Each place once, and nothing that covers no ground.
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
            out_.parts.push_back(std::move(part));
        }
    }

    const MapLand& land_;
    LandSquare square_;
    Bedding beds_;
    // How many steps the square is across.
    std::int64_t across_;
    // The smooth ground of the beds at the square's five places, and the
    // terrace of the lowest of it.
    Five smooth_{};
    std::array<Terrace, 5> on_{};
    Terrace lowest_;
    std::vector<Rim> rims_;
    std::vector<std::pair<Terrace, Five>> tops_;
    // The triangle being cut: which of the five places its corners are.
    std::array<std::size_t, 3> triangle_{};
    CutSquare out_;
};

} // namespace

std::int64_t bed_rise(const MapLand::Ground& west, const MapLand::Ground& east,
                      const MapLand::Ground& north, const MapLand::Ground& south) {
    // Near enough how long the slope is, from how much it is each way.
    const std::int64_t along = std::abs(east.bed_smooth - west.bed_smooth);
    const std::int64_t across = std::abs(south.bed_smooth - north.bed_smooth);
    return std::max(along, across) + ((3 * std::min(along, across)) / 8);
}

bool may_be_cut(const LandSquare& square, bool hollows) {
    const MapLand::Ground& first = *square.corners[0];
    if (!first.beds) {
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
    // On one terrace: cut only if the edge under it is near enough for a
    // hollow to reach in.
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const MapLand::Ground& at = *square.corners.at(corner);
        if (at.shows >= kOne &&
            at.over_edge * 2 * square.block * 256 < most_reach(at) * square.rise.at(corner)) {
            return true;
        }
    }
    return false;
}

std::int32_t terrace_top(const MapLand& land, const Bedding& beds, const MapLand::Ground& at,
                         Terrace terrace) {
    if (!at.beds || at.terrace == terrace) {
        return std::max(at.top, 0);
    }
    return std::max(land.bedded_top(at, terrace_ground(beds, terrace, at.bed_smooth)), 0);
}

world::Surface ground_surface(const std::array<std::int32_t, 4>& tops, std::int32_t block) {
    const auto [low, high] = std::ranges::minmax(tops);
    if (high <= 0) {
        return world::Surface::Water;
    }
    // Ground too steep for anything to lie on is bare rock: it rises more
    // than nine tenths as far as it goes along.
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

std::optional<CutHeights> heights_at(const CutPart& part, float x, float z) {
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

LandSquares::LandSquares(const MapLand& land, std::int32_t x, std::int32_t z, std::int32_t wide,
                         std::int32_t deep, std::int32_t block)
    : deep_(deep), block_(block) {
    grounds_.reserve(static_cast<std::size_t>(wide + 3) * static_cast<std::size_t>(deep + 3));
    for (std::int32_t i = -1; i <= wide + 1; ++i) {
        for (std::int32_t j = -1; j <= deep + 1; ++j) {
            grounds_.push_back(land.ground(x + (i * block), z + (j * block), block));
        }
    }
}

const MapLand::Ground& LandSquares::ground(std::int32_t i, std::int32_t j) const {
    return grounds_[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(deep_ + 3)) +
                    static_cast<std::size_t>(j + 1)];
}

LandSquare LandSquares::square(std::int32_t i, std::int32_t j, bool hollows) const {
    LandSquare made{.corners = {}, .rise = {}, .block = block_};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const std::int32_t at_i = i + static_cast<std::int32_t>(corner % 2);
        const std::int32_t at_j = j + static_cast<std::int32_t>(corner / 2);
        made.corners.at(corner) = &ground(at_i, at_j);
        if (hollows) {
            made.rise.at(corner) = bed_rise(ground(at_i - 1, at_j), ground(at_i + 1, at_j),
                                            ground(at_i, at_j - 1), ground(at_i, at_j + 1));
        }
    }
    return made;
}

struct SquareWalls::Lines {
    Cutter cutter;
};

SquareWalls::SquareWalls(const MapLand& land, const LandSquare& square)
    : lines_(std::make_unique<Lines>(Cutter(land, square, false))) {}
SquareWalls::~SquareWalls() = default;
SquareWalls::SquareWalls(SquareWalls&&) noexcept = default;
SquareWalls& SquareWalls::operator=(SquareWalls&&) noexcept = default;

CutPlace SquareWalls::nearest(std::int32_t x, std::int32_t z, Terrace terrace) {
    return lines_->cutter.nearest(x, z, terrace, nullptr, false);
}

CutPlace SquareWalls::nearest(std::int32_t x, std::int32_t z, const BedEdge& edge, bool top) {
    return lines_->cutter.nearest(x, z, edge.below, &edge, top);
}

} // namespace land
