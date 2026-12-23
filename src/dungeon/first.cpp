#include "dungeon/first.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <utility>

namespace dungeon {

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
    explicit Builder(world::Cell base) : base_(base) {}

    // A box-shaped piece.
    void box(Span span, world::Surface surface = world::Surface::Stone) {
        add(world::Shape::Box, world::Side::East, span, surface);
    }

    // A ramp filling a box, highest on the side given.
    void ramp(Span span, world::Side highest) {
        add(world::Shape::Ramp, highest, span, world::Surface::Stone);
    }

    // A roofed space made of these boxes of air.
    void space(std::initializer_list<Span> hollows) {
        world::Space space;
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
        dungeon_.open_space_count = open_.size();
        dungeon_.sky.boxes.push_back(get_air_above(box_of(span)));
        std::vector<world::Box> solid = {box_of(span)};
        for (const world::Box& hollow : hollows_) {
            std::vector<world::Box> left;
            for (const world::Box& part : solid) {
                add_parts_outside(left, part, hollow);
            }
            solid = std::move(left);
        }
        const std::int32_t top = base_.y + cells(span.high).y;
        for (const world::Box& part : solid) {
            dungeon_.pieces.push_back(make_grid_piece(
                world::Shape::Box, part,
                part.low.y + part.size.y == top ? world::Surface::Grass : world::Surface::Stone));
        }
    }

    // A place to stand: feet at this point.
    [[nodiscard]] world::Position place(At at) const {
        return add_offset(make_position(base_), {at.x, at.y, at.z});
    }

    void visit(At at) {
        dungeon_.circuit.push_back(place(at));
    }

    world::Level& dungeon() {
        return dungeon_;
    }

private:
    static world::Cell cells(At at) {
        const auto count = [](float metres) {
            return static_cast<std::int32_t>(std::lround(metres * world::kCellsPerMetre));
        };
        return {count(at.x), count(at.y), count(at.z)};
    }

    [[nodiscard]] world::Box box_of(Span span) const {
        return {.low = base_ + cells(span.low), .size = cells(span.high) - cells(span.low)};
    }

    void add(world::Shape shape, world::Side highest, Span span, world::Surface surface) {
        dungeon_.pieces.push_back(make_grid_piece(shape, box_of(span), surface, highest));
    }

    world::Cell base_;
    world::Level dungeon_;
    // Every hollow, roofed or not: where there is to be no rock.
    std::vector<world::Box> hollows_;
    // The hollows that are open to the sky, as spaces.
    std::vector<world::Space> open_;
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
    build.ramp({{-12.0F, 4.0F, 8.0F}, {0.0F, kField, 12.0F}}, world::Side::West);
    // A hurdle to hop over in the corridor, and the ramp at its end.
    build.box({{13.0F, 4.0F, 8.0F}, {13.5F, 5.0F, 12.0F}});
    build.ramp({{16.0F, 2.0F, 8.0F}, {20.0F, 4.0F, 12.0F}}, world::Side::West);

    // Two stepping stones across the pit, the second a metre higher, and a
    // ramp along each wall to climb out by, so that falling in costs a walk,
    // not the run.
    build.box({{25.0F, -2.0F, 9.0F}, {27.0F, 2.0F, 11.0F}});
    build.box({{29.0F, -2.0F, 8.0F}, {31.0F, 3.0F, 10.0F}});
    build.ramp({{23.0F, -2.0F, 16.0F}, {31.0F, 2.0F, 18.0F}}, world::Side::West);
    build.ramp({{25.0F, -2.0F, 2.0F}, {33.0F, 2.0F, 4.0F}}, world::Side::East);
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
    build.ramp({{40.0F, -4.0F, 10.0F}, {52.0F, 2.0F, 14.0F}}, world::Side::West);
    build.ramp({{44.0F, -4.0F, 15.0F}, {48.0F, -2.0F, 18.0F}}, world::Side::West);

    // Three pillars in the lower room, each a metre higher than the last, the
    // last capped with gold.
    build.box({{55.0F, -4.0F, 9.0F}, {57.0F, -3.0F, 11.0F}});
    build.box({{58.0F, -4.0F, 6.0F}, {60.0F, -2.0F, 8.0F}});
    build.box({{61.0F, -4.0F, 9.0F}, {63.0F, -1.5F, 11.0F}});
    build.box({{61.0F, -1.5F, 9.0F}, {63.0F, -1.0F, 11.0F}}, world::Surface::Gold);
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
    build.dungeon().positions_to_gold = build.dungeon().circuit.size();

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

world::Level first_dungeon(world::Cell base) {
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

} // namespace dungeon
