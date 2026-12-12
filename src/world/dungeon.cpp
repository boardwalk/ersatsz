#include "world/dungeon.h"

#include <cmath>
#include <cstdint>

namespace world {

namespace {

// The ground stands on rock that goes down to here, in metres.
constexpr float kBottom = -10.0F;

// A corner, in metres from the dungeon's base: east, up, south. Halves of a
// metre are the finest the grid allows.
struct At {
    float x;
    float y;
    float z;

    constexpr At(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};

class Builder {
public:
    explicit Builder(Cell base) : base_(base) {}

    // A box from one corner to the opposite one.
    void box(At low, At high, Surface surface = Surface::Stone) {
        add(Shape::Box, Side::East, low, high, surface);
    }

    // A ramp filling the space between two corners, highest on the side given.
    void ramp(At low, At high, Side highest) {
        add(Shape::Ramp, highest, low, high, Surface::Stone);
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

    void add(Shape shape, Side highest, At low, At high, Surface surface) {
        dungeon_.pieces.push_back({
            .shape = shape,
            .surface = surface,
            .high = highest,
            .low = base_ + cells(low),
            .size = cells(high) - cells(low),
        });
    }

    Cell base_;
    Dungeon dungeon_;
};

} // namespace

Dungeon first_dungeon(Cell base) {
    Builder build(base);

    // The start room, with a low wall half a metre thick on three sides.
    build.box({0.0F, kBottom, 4.0F}, {10.0F, 4.0F, 16.0F});
    build.box({0.0F, 4.0F, 4.0F}, {0.5F, 5.0F, 16.0F});
    build.box({0.5F, 4.0F, 4.0F}, {10.0F, 5.0F, 4.5F});
    build.box({0.5F, 4.0F, 15.5F}, {10.0F, 5.0F, 16.0F});

    // A corridor east, with a hurdle to hop over, then a ramp down.
    build.box({10.0F, kBottom, 8.0F}, {16.0F, 4.0F, 12.0F});
    build.box({13.0F, 4.0F, 8.0F}, {13.5F, 5.0F, 12.0F});
    build.box({16.0F, kBottom, 8.0F}, {20.0F, 2.0F, 12.0F});
    build.ramp({16.0F, 2.0F, 8.0F}, {20.0F, 4.0F, 12.0F}, Side::West);

    // A room split by a pit 10 m wide and 4 m deep. Two stepping stones cross
    // it, the second a metre higher. A ramp along each wall leads out of the
    // pit, so falling in costs a walk, not the run.
    build.box({20.0F, kBottom, 2.0F}, {23.0F, 2.0F, 18.0F});
    build.box({23.0F, kBottom, 2.0F}, {33.0F, -2.0F, 18.0F});
    build.box({33.0F, kBottom, 2.0F}, {40.0F, 2.0F, 18.0F});
    build.box({25.0F, -2.0F, 9.0F}, {27.0F, 2.0F, 11.0F});
    build.box({29.0F, -2.0F, 8.0F}, {31.0F, 3.0F, 10.0F});
    build.ramp({23.0F, -2.0F, 16.0F}, {31.0F, 2.0F, 18.0F}, Side::West);
    build.ramp({25.0F, -2.0F, 2.0F}, {33.0F, 2.0F, 4.0F}, Side::East);

    // Two posts half a metre apart: too close together to walk between.
    build.box({36.0F, 2.0F, 13.5F}, {37.0F, 4.0F, 14.5F});
    build.box({36.0F, 2.0F, 15.0F}, {37.0F, 4.0F, 16.0F});

    // The descent. On the north side two big steps, 2 m each: quick on the
    // way down. On the south side a long ramp, for the way back up.
    build.box({40.0F, kBottom, 6.0F}, {44.0F, 0.0F, 10.0F});
    build.box({44.0F, kBottom, 6.0F}, {48.0F, -2.0F, 10.0F});
    build.box({48.0F, kBottom, 6.0F}, {52.0F, -4.0F, 10.0F});
    build.box({40.0F, kBottom, 10.0F}, {52.0F, -4.0F, 14.0F});
    build.ramp({40.0F, -4.0F, 10.0F}, {52.0F, 2.0F, 14.0F}, Side::West);

    // The lower room: three pillars, each a metre higher than the last, the
    // last capped with gold, and a wall at the far end.
    build.box({52.0F, kBottom, 0.0F}, {66.0F, -4.0F, 20.0F});
    build.box({55.0F, -4.0F, 9.0F}, {57.0F, -3.0F, 11.0F});
    build.box({58.0F, -4.0F, 6.0F}, {60.0F, -2.0F, 8.0F});
    build.box({61.0F, -4.0F, 9.0F}, {63.0F, -1.5F, 11.0F});
    build.box({61.0F, -1.5F, 9.0F}, {63.0F, -1.0F, 11.0F}, Surface::Gold);
    build.box({66.0F, kBottom, 0.0F}, {67.0F, -1.0F, 20.0F});

    build.dungeon().start = build.place({5.0F, 4.0F, 10.0F});

    // Out: along the corridor, over the stones, down the big steps, up the
    // pillars.
    build.visit({11.0F, 4.0F, 10.0F});
    build.visit({15.0F, 4.0F, 10.0F});
    build.visit({21.5F, 2.0F, 10.0F});
    build.visit({26.0F, 2.0F, 10.0F});
    build.visit({30.0F, 3.0F, 9.0F});
    build.visit({34.5F, 2.0F, 9.0F});
    build.visit({38.0F, 2.0F, 8.0F});
    build.visit({42.0F, 0.0F, 8.0F});
    build.visit({46.0F, -2.0F, 8.0F});
    build.visit({50.0F, -4.0F, 8.0F});
    build.visit({53.5F, -4.0F, 10.0F});
    build.visit({56.0F, -3.0F, 10.0F});
    build.visit({59.0F, -2.0F, 7.0F});
    build.visit({62.0F, -1.0F, 10.0F});
    build.dungeon().places_to_gold = build.dungeon().circuit.size();

    // Back: off the pillar, up the long ramp, then through the pit by its two
    // ramps, passing between the stones.
    build.visit({62.0F, -4.0F, 13.5F});
    build.visit({53.0F, -4.0F, 12.0F});
    build.visit({39.0F, 2.0F, 12.0F});
    build.visit({34.0F, 2.0F, 3.0F});
    build.visit({24.0F, -2.0F, 3.0F});
    build.visit({28.0F, -2.0F, 6.0F});
    build.visit({28.0F, -2.0F, 13.0F});
    build.visit({32.0F, -2.0F, 17.0F});
    build.visit({22.0F, 2.0F, 17.0F});
    build.visit({21.5F, 2.0F, 10.0F});
    build.visit({15.0F, 4.0F, 10.0F});
    build.visit({11.0F, 4.0F, 10.0F});
    build.visit({5.0F, 4.0F, 10.0F});

    return std::move(build.dungeon());
}

} // namespace world
