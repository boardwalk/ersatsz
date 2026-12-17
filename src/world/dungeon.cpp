#include "world/dungeon.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <utility>

namespace world {

namespace {

// The rock goes down to here and the field is up here, in metres.
constexpr float kBottom = -10.0F;
constexpr float kField = 10.0F;

// A corner, in metres from the dungeon's base: east, up, south. Halves of a
// metre are the finest the grid allows.
struct At {
    float x;
    float y;
    float z;

    constexpr At(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};

// A box, from one corner to the opposite one.
struct Span {
    At low;
    At high;

    constexpr Span(At low_, At high_) : low(low_), high(high_) {}
};

class Builder {
public:
    explicit Builder(Cell base) : base_(base) {}

    // A box-shaped piece.
    void box(Span span, Surface surface = Surface::Stone) {
        add(Shape::Box, Side::East, span, surface);
    }

    // A ramp filling a box, highest on the side given.
    void ramp(Span span, Side highest) {
        add(Shape::Ramp, highest, span, Surface::Stone);
    }

    // A roofed space made of these boxes of air.
    void space(std::initializer_list<Span> hollows) {
        Space space;
        for (const Span& hollow : hollows) {
            space.boxes.push_back(box_of(hollow));
            hollows_.push_back(box_of(hollow));
        }
        dungeon_.spaces.push_back(std::move(space));
    }

    // A hollow that is open to the sky: a place of its own, and part of the
    // open air.
    void open(Span hollow) {
        open_.push_back({.boxes = {box_of(hollow)}});
        dungeon_.sky.boxes.push_back(box_of(hollow));
        hollows_.push_back(box_of(hollow));
    }

    // Fills a box with rock wherever no hollow is. The top of it is the
    // field, and over that is the open air. Every hollow has to be there
    // already: the open ones are listed as spaces now, after the roofed.
    void rock(Span span) {
        dungeon_.spaces.insert(dungeon_.spaces.end(), open_.begin(), open_.end());
        dungeon_.open_spaces = open_.size();
        dungeon_.sky.boxes.push_back(air_above(box_of(span)));
        std::vector<Box> solid = {box_of(span)};
        for (const Box& hollow : hollows_) {
            std::vector<Box> left;
            for (const Box& part : solid) {
                add_without(left, part, hollow);
            }
            solid = std::move(left);
        }
        const std::int32_t top = base_.y + cells(span.high).y;
        for (const Box& part : solid) {
            dungeon_.pieces.push_back(
                on_grid(Shape::Box, part,
                        part.low.y + part.size.y == top ? Surface::Grass : Surface::Stone));
        }
    }

    // A place to stand: feet at this point.
    [[nodiscard]] Position place(At at) const {
        return moved(position_of(base_), {at.x, at.y, at.z});
    }

    void visit(At at) {
        dungeon_.circuit.push_back(place(at));
    }

    Dungeon& dungeon() {
        return dungeon_;
    }

private:
    static Cell cells(At at) {
        const auto count = [](float metres) {
            return static_cast<std::int32_t>(std::lround(metres * kCellsPerMetre));
        };
        return {count(at.x), count(at.y), count(at.z)};
    }

    [[nodiscard]] Box box_of(Span span) const {
        return {.low = base_ + cells(span.low), .size = cells(span.high) - cells(span.low)};
    }

    void add(Shape shape, Side highest, Span span, Surface surface) {
        dungeon_.pieces.push_back(on_grid(shape, box_of(span), surface, highest));
    }

    Cell base_;
    Dungeon dungeon_;
    // Every hollow, roofed or not: where there is to be no rock.
    std::vector<Box> hollows_;
    // The hollows that are open to the sky, as spaces.
    std::vector<Space> open_;
};

// The hollows in the rock. Each roofed one is as high as a full jump needs
// from the highest thing in it to stand on, which is a little over 4 m,
// except the tunnel, which is low on purpose.
void add_hollows(Builder& build) {
    // The way in: a trench in the field, open to the sky, with a ramp down.
    build.open({{-12.0F, 4.0F, 8.0F}, {0.0F, kField, 12.0F}});
    // The start room.
    build.space({{{0.0F, 4.0F, 4.0F}, {10.0F, 9.0F, 16.0F}}});
    // A corridor east, then a ramp down.
    build.space({
        {{10.0F, 4.0F, 8.0F}, {16.0F, 8.5F, 12.0F}},
        {{16.0F, 2.0F, 8.0F}, {20.0F, 8.5F, 12.0F}},
    });
    // The pit room: a bank on each side of a pit 10 m wide and 4 m deep.
    build.space({
        {{20.0F, 2.0F, 2.0F}, {23.0F, 8.0F, 18.0F}},
        {{23.0F, -2.0F, 2.0F}, {33.0F, 8.0F, 18.0F}},
        {{33.0F, 2.0F, 2.0F}, {40.0F, 8.0F, 18.0F}},
    });
    // A shaft from the field through the roof of the pit room, over its west
    // bank.
    build.open({{21.0F, 8.0F, 5.0F}, {23.0F, kField, 7.0F}});
    // Three ways down to the lower room, side by side with rock between them.
    // On the north side, big steps of 2 m each.
    build.space({
        {{40.0F, 0.0F, 4.0F}, {44.0F, 6.5F, 8.0F}},
        {{44.0F, -2.0F, 4.0F}, {48.0F, 4.5F, 8.0F}},
        {{48.0F, -4.0F, 4.0F}, {52.0F, 2.5F, 8.0F}},
    });
    // In the middle, a long ramp.
    build.space({
        {{40.0F, -4.0F, 10.0F}, {44.0F, 6.5F, 14.0F}},
        {{44.0F, -4.0F, 10.0F}, {48.0F, 4.5F, 14.0F}},
        {{48.0F, -4.0F, 10.0F}, {52.0F, 2.5F, 14.0F}},
    });
    // On the south side, a tunnel 3 m high from the floor of the pit. It runs
    // under the pit room's east bank, with a metre of rock between.
    build.space({
        {{33.0F, -2.0F, 15.0F}, {44.0F, 1.0F, 18.0F}},
        {{44.0F, -4.0F, 15.0F}, {48.0F, 1.0F, 18.0F}},
        {{48.0F, -4.0F, 15.0F}, {52.0F, -1.0F, 18.0F}},
    });
    // The lower room.
    build.space({{{52.0F, -4.0F, 0.0F}, {66.0F, 3.5F, 20.0F}}});
}

// What stands in the spaces.
void add_pieces(Builder& build) {
    // The ramp in the trench.
    build.ramp({{-12.0F, 4.0F, 8.0F}, {0.0F, kField, 12.0F}}, Side::West);
    // A hurdle to hop over in the corridor, and the ramp at its end.
    build.box({{13.0F, 4.0F, 8.0F}, {13.5F, 5.0F, 12.0F}});
    build.ramp({{16.0F, 2.0F, 8.0F}, {20.0F, 4.0F, 12.0F}}, Side::West);

    // Two stepping stones across the pit, the second a metre higher, and a
    // ramp along each wall to climb out by, so that falling in costs a walk,
    // not the run.
    build.box({{25.0F, -2.0F, 9.0F}, {27.0F, 2.0F, 11.0F}});
    build.box({{29.0F, -2.0F, 8.0F}, {31.0F, 3.0F, 10.0F}});
    build.ramp({{23.0F, -2.0F, 16.0F}, {31.0F, 2.0F, 18.0F}}, Side::West);
    build.ramp({{25.0F, -2.0F, 2.0F}, {33.0F, 2.0F, 4.0F}}, Side::East);
    // Two posts half a metre apart: too close together to walk between.
    build.box({{36.0F, 2.0F, 13.5F}, {37.0F, 4.0F, 14.5F}});
    build.box({{36.0F, 2.0F, 15.0F}, {37.0F, 4.0F, 16.0F}});

    // A kerb round the top of the shaft, a metre high: getting in takes a
    // jump, so nobody falls in by walking.
    build.box({{20.5F, kField, 4.5F}, {23.5F, kField + 1.0F, 5.0F}});
    build.box({{20.5F, kField, 7.0F}, {23.5F, kField + 1.0F, 7.5F}});
    build.box({{20.5F, kField, 5.0F}, {21.0F, kField + 1.0F, 7.0F}});
    build.box({{23.0F, kField, 5.0F}, {23.5F, kField + 1.0F, 7.0F}});

    // The ramps in the long passage and in the tunnel.
    build.ramp({{40.0F, -4.0F, 10.0F}, {52.0F, 2.0F, 14.0F}}, Side::West);
    build.ramp({{44.0F, -4.0F, 15.0F}, {48.0F, -2.0F, 18.0F}}, Side::West);

    // Three pillars in the lower room, each a metre higher than the last, the
    // last capped with gold.
    build.box({{55.0F, -4.0F, 9.0F}, {57.0F, -3.0F, 11.0F}});
    build.box({{58.0F, -4.0F, 6.0F}, {60.0F, -2.0F, 8.0F}});
    build.box({{61.0F, -4.0F, 9.0F}, {63.0F, -1.5F, 11.0F}});
    build.box({{61.0F, -1.5F, 9.0F}, {63.0F, -1.0F, 11.0F}}, Surface::Gold);
}

// The way a test walks.
void add_circuit(Builder& build) {
    // Out: across the field and down the trench, along the corridor, over
    // the stones, down the long ramp and up the pillars.
    build.visit({-13.5F, kField, 10.0F});
    build.visit({1.5F, 4.0F, 10.0F});
    build.visit({11.0F, 4.0F, 10.0F});
    build.visit({15.0F, 4.0F, 10.0F});
    build.visit({21.5F, 2.0F, 10.0F});
    build.visit({26.0F, 2.0F, 10.0F});
    build.visit({30.0F, 3.0F, 9.0F});
    build.visit({34.5F, 2.0F, 9.0F});
    build.visit({38.5F, 2.0F, 12.0F});
    build.visit({53.5F, -4.0F, 12.0F});
    build.visit({56.0F, -3.0F, 10.0F});
    build.visit({59.0F, -2.0F, 7.0F});
    build.visit({62.0F, -1.0F, 10.0F});
    build.dungeon().places_to_gold = build.dungeon().circuit.size();

    // Back: off the pillar, through the tunnel to the floor of the pit, up
    // the pit's south ramp, and out the way it came in.
    build.visit({62.0F, -4.0F, 14.0F});
    build.visit({54.0F, -4.0F, 16.5F});
    build.visit({34.5F, -2.0F, 16.5F});
    build.visit({32.0F, -2.0F, 17.0F});
    build.visit({22.0F, 2.0F, 17.0F});
    build.visit({21.5F, 2.0F, 10.0F});
    build.visit({15.0F, 4.0F, 10.0F});
    build.visit({11.0F, 4.0F, 10.0F});
    build.visit({1.5F, 4.0F, 10.0F});
    build.visit({-13.5F, kField, 10.0F});
    build.visit({-18.0F, kField, 10.0F});
}

} // namespace

Dungeon first_dungeon(Cell base) {
    Builder build(base);
    add_hollows(build);
    // Rock all round, far enough that a camera circling a player who is
    // anywhere inside stays over the field.
    build.rock({{-48.0F, kBottom, -28.0F}, {96.0F, kField, 48.0F}});
    add_pieces(build);
    build.dungeon().start = build.place({-18.0F, kField, 10.0F});
    add_circuit(build);
    return std::move(build.dungeon());
}

Position through(const Portal& portal, const Position& place) {
    return moved(portal.to, quarter_turned(from_to(portal.at, place), portal.turn));
}

Position back_through(const Portal& portal, const Position& place) {
    return moved(portal.at, quarter_turned(from_to(portal.to, place),
                                           static_cast<std::uint8_t>(4U - (portal.turn % 4U))));
}

bool goes_through(const Portal& portal, const Position& from, const Position& to) {
    const Vec3 a = from_to(portal.at, from);
    const Vec3 b = from_to(portal.at, to);
    const float half = kPortalWide * 0.5F;
    const auto point = [&](float share) {
        return Vec3{a.x + ((b.x - a.x) * share), a.y + ((b.y - a.y) * share),
                    a.z + ((b.z - a.z) * share)};
    };
    // Across the doorway from one side to the other, within it.
    const bool faces_east = portal.facing % 2U == 0;
    const float a_off = faces_east ? a.x : a.z;
    const float b_off = faces_east ? b.x : b.z;
    if ((a_off < 0.0F) == (b_off < 0.0F)) {
        return false;
    }
    const Vec3 in = point(a_off / (a_off - b_off));
    const float aside = faces_east ? in.z : in.x;
    return std::abs(aside) <= half && in.y >= 0.0F && in.y <= kPortalHigh;
}

Box portal_reach(const Portal& portal) {
    const Cell middle = cell_of(portal.at);
    return {.low = middle + Cell(-3, 0, -3), .size = {6, 7, 6}};
}

} // namespace world
